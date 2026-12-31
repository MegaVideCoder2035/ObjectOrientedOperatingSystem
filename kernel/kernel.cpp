#include "ooos/boot_info.h"
#include "ooos/boot_image_protocol.h"
#include "ooos/compat_fs.h"
#include "ooos/cpu.h"
#include "ooos/discovery_protocol.h"
#include "ooos/elf_loader.h"
#include "ooos/erofs.h"
#include "ooos/erofs_boot_image.h"
#include "ooos/filesystem.h"
#include "ooos/file_service.h"
#include "ooos/folder_protocol.h"
#include "core/runtime.h"
#include "ooos/folder_service.h"
#include "ooos/kernel_allocator.h"
#include "ooos/handle.h"
#include "ooos/iommu.h"
#include "ooos/memory.h"
#include "ooos/message.h"
#include "ooos/module_memory_target.h"
#include "ooos/module_abi.h"
#include "ooos/native_messages.h"
#include "ooos/object.h"
#include "ooos/pci.h"
#include "ooos/process.h"
#include "ooos/process_launch.h"
#include "ooos/permissions.h"
#include "ooos/kernel_event_dispatcher.h"
#include "ooos/serialization.h"
#include "ooos/user_database.h"
#include "ooos/service.h"
#include "ooos/service_manager.h"
#include "ooos/serial.h"
#include "ooos/sleep_queue.h"
#include "ooos/syscall.h"
#include "ooos/syscall_handler.h"
#include "ooos/timer.h"
#include "ooos/virtio_queue.h"
#include "ooos/vfs.h"
#include "ooos/vga_text_protocol.h"
#include "ooos/wire.h"

#include <stdint.h>

namespace ooos {

constexpr uint32_t kPs2DeviceCapabilityId = 2;

ProcessTable g_processes;
PermissionPolicy g_boot_permission_policy;
ValueDocument g_boot_permission_document{};
UserDatabaseSummary g_boot_user_database_summary{};
Scheduler g_scheduler;
NativeMessages g_messages;
ProcessLauncher g_launcher;
SyscallHandler g_syscalls;
ProcessSleepQueue g_sleep_queue;
ProcessId g_current_process = 0;
ServiceProcessManager g_boot_lifecycle;
BootServiceManager g_boot_services;
KernelEventDispatcher g_kernel_events;
ModuleMemoryTarget g_module_memory_target;
ProcessId g_module_smoke_process = 0;
ProcessId g_libc_smoke_process = 0;
ProcessId g_disk_demo_child_process = 0;
ProcessId g_module_echo_client = 0;
ProcessId g_vfs_process = 0;
EndpointId g_vfs_lifecycle_endpoint = 0;
ProcessId g_erofs_process = 0;
ProcessId g_ram_block_process = 0;
ProcessId g_virtio_block_process = 0;
ProcessId g_oofs_process = 0;
ProcessId g_vga_text_process = 0;
ProcessId g_virtual_terminal_process = 0;
ProcessId g_keyboard_process = 0;
ProcessId g_ps2_keyboard_process = 0;
volatile bool g_ps2_irq_event_queued = false;
EndpointId g_vga_text_kernel_endpoint = 0;
uint64_t g_next_filesystem_binding_id = 1;
uint64_t g_next_block_service_binding_id = 1;
struct BlockServiceBindingState {
  ProcessId owner;
  EndpointId endpoint;
  uint32_t device_identity;
  uint64_t binding_id;
  bool occupied;
};
BlockServiceBindingState g_block_service_bindings[16]{};
EndpointId g_boot_image_endpoint = 0;
uint8_t g_boot_image_request_buffer[kMaximumMessageSize]{};
uint8_t g_vga_text_request_buffer[
    ooos::module::kVgaTextMaximumRequestBytes]{};

bool UserRangeMapped(ProcessId process_id, uint64_t address, uint64_t length);
bool UserRangeWritable(ProcessId process_id, uint64_t address,
                       uint64_t length);
bool KernelExpandUserHeap(void* context, ObjectId process, uint64_t size,
                          uint64_t* out_base);
void ApplyMessageWakes(const WakeList& wakes);
extern "C" int SaveKernelContext(KernelContext* context);
extern "C" [[noreturn]] void RestoreKernelContext(
    const KernelContext* context);
extern "C" [[noreturn]] void EnterUserFromKernel(
    const ProcessInfo::UserContext* context, uint64_t address_space_root);

bool PublishProcessExitEvent(void*, ObjectId process, uint32_t exit_status) {
  if (process == 0) return false;
  for (BlockServiceBindingState& binding : g_block_service_bindings) {
    if (binding.occupied && binding.owner == process)
      binding = BlockServiceBindingState{};
  }
  g_kernel_events.UnsubscribeOwner(process);
  uint8_t payload[12]{};
  if (!ooos::core::EncodeProcessExitedPayload(process, exit_status, payload,
                                               sizeof(payload)) ||
      !g_kernel_events.Publish(ooos::core::KernelEventKind::kProcessExited,
                               payload, sizeof(payload))) {
    WriteSerialLine("OOOS: kernel event queue full or invalid");
    return false;
  }
  WakeList wakes;
  (void)g_kernel_events.Pump(&g_messages.Endpoints(),
                             g_processes.RootProcess(), &wakes);
  ApplyMessageWakes(wakes);
  return true;
}

bool PublishProcessCredentials(const ProcessCredentialSnapshot& snapshot) {
  ooos::core::ProcessCredentialsAvailableEvent event{};
  event.process_id = snapshot.process_id;
  event.user_id = snapshot.user_id;
  event.user_token_count = snapshot.user_tokens.count;
  event.process_token_count = snapshot.process_tokens.count;
  for (uint32_t index = 0; index < event.user_token_count; ++index)
    event.user_tokens[index] = snapshot.user_tokens.tokens[index];
  for (uint32_t index = 0; index < event.process_token_count; ++index)
    event.process_tokens[index] = snapshot.process_tokens.tokens[index];

  uint8_t payload[ooos::core::kKernelEventMaximumPayloadBytes]{};
  uint32_t payload_bytes = 0;
  if (!ooos::core::EncodeProcessCredentialsPayload(
          event, payload, sizeof(payload), &payload_bytes) ||
      !g_kernel_events.Publish(
          ooos::core::KernelEventKind::kProcessCredentialsAvailable, payload,
          payload_bytes)) {
    return false;
  }
  WakeList wakes;
  (void)g_kernel_events.Pump(&g_messages.Endpoints(),
                             g_processes.RootProcess(), &wakes);
  ApplyMessageWakes(wakes);
  return true;
}

bool PublishProcessCredentials(ProcessId process_id) {
  ProcessCredentialSnapshot snapshot{};
  return g_processes.GetCredentialSnapshot(process_id, &snapshot) &&
         PublishProcessCredentials(snapshot);
}

bool PublishLiveProcessCredentials() {
  for (uint32_t index = 0; index < ProcessTable::kMaximumProcesses; ++index) {
    ProcessCredentialSnapshot snapshot{};
    if (!g_processes.GetLiveCredentialSnapshotAt(index, &snapshot)) continue;
    if (!PublishProcessCredentials(snapshot)) return false;
  }
  return true;
}

extern "C" void KeyboardInterruptDispatch() {
  const ooos::core::DeviceInterruptEvent event{
      kPs2DeviceCapabilityId, 1, {0, 0, 0}};
  uint8_t payload[8]{};
  if (!ooos::core::EncodeDeviceInterruptPayload(event, payload,
                                                sizeof(payload)))
    return;
  if (g_kernel_events.Publish(ooos::core::KernelEventKind::kDeviceInterrupt,
                              payload, sizeof(payload)))
    g_ps2_irq_event_queued = true;
}

MessageStatus RegisterFilesystemService(ProcessId process,
                                        EndpointId endpoint) {
  ProcessInfo info{};
  ObjectId endpoint_owner = 0;
  bool public_endpoint = false;
  if (!g_processes.Get(process, &info) ||
      info.trusted_filesystem_protocol_version == 0) {
    return MessageStatus::kPermissionDenied;
  }
  if (g_messages.Endpoints().Owner(endpoint, &endpoint_owner) !=
          MessageStatus::kOk ||
      endpoint_owner != process ||
      g_messages.Endpoints().Access(endpoint, &public_endpoint) !=
          MessageStatus::kOk ||
      !public_endpoint) {
    return MessageStatus::kPermissionDenied;
  }
  if (info.trusted_filesystem_endpoint != 0) {
    return info.trusted_filesystem_endpoint == endpoint
               ? MessageStatus::kOk
               : MessageStatus::kPermissionDenied;
  }
  if (g_next_filesystem_binding_id == 0)
    return MessageStatus::kOutOfMemory;

  const ooos::core::FilesystemBindingAvailableEvent binding{
      endpoint, process, info.trusted_filesystem_protocol_version, 0,
      g_next_filesystem_binding_id};
  uint8_t payload[24]{};
  if (!ooos::core::EncodeFilesystemBindingPayload(binding, payload,
                                                   sizeof(payload)) ||
      !g_kernel_events.Publish(
          ooos::core::KernelEventKind::kFilesystemBindingAvailable, payload,
          sizeof(payload))) {
    return MessageStatus::kQueueFull;
  }
  if (g_processes.SetTrustedFilesystemBinding(
          process, endpoint, g_next_filesystem_binding_id) !=
      ProcessStatus::kOk) {
    return MessageStatus::kPermissionDenied;
  }
  ++g_next_filesystem_binding_id;
  WakeList wakes;
  (void)g_kernel_events.Pump(&g_messages.Endpoints(),
                             g_processes.RootProcess(), &wakes);
  ApplyMessageWakes(wakes);
  return MessageStatus::kOk;
}

MessageStatus RegisterBlockService(ProcessId process, EndpointId endpoint,
                                   Handle device_handle) {
  HandleTable* handles = g_messages.Handles().Find(process);
  uint32_t device_identity = 0;
  ObjectId endpoint_owner = 0;
  bool public_endpoint = false;
  if (handles == nullptr ||
      handles->ResolveDevice(device_handle, &device_identity) !=
          MessageStatus::kOk ||
      device_identity == 0 ||
      g_messages.Endpoints().Owner(endpoint, &endpoint_owner) !=
          MessageStatus::kOk ||
      endpoint_owner != process ||
      g_messages.Endpoints().Access(endpoint, &public_endpoint) !=
          MessageStatus::kOk ||
      !public_endpoint) {
    return MessageStatus::kPermissionDenied;
  }
  for (const BlockServiceBindingState& binding : g_block_service_bindings) {
    if (!binding.occupied) continue;
    if (binding.owner == process) {
      return binding.endpoint == endpoint &&
                     binding.device_identity == device_identity
                 ? MessageStatus::kOk
                 : MessageStatus::kPermissionDenied;
    }
    if (binding.device_identity == device_identity)
      return MessageStatus::kPermissionDenied;
  }
  BlockServiceBindingState* free_binding = nullptr;
  for (BlockServiceBindingState& binding : g_block_service_bindings) {
    if (!binding.occupied) {
      free_binding = &binding;
      break;
    }
  }
  if (free_binding == nullptr || g_next_block_service_binding_id == 0)
    return MessageStatus::kOutOfMemory;

  const ooos::core::BlockServiceBindingAvailableEvent event{
      endpoint, process, 1, 0, device_identity,
      g_next_block_service_binding_id};
  uint8_t payload[32]{};
  if (!ooos::core::EncodeBlockServiceBindingPayload(event, payload,
                                                     sizeof(payload)) ||
      !g_kernel_events.Publish(
          ooos::core::KernelEventKind::kBlockServiceBindingAvailable, payload,
          sizeof(payload))) {
    return MessageStatus::kQueueFull;
  }
  *free_binding = BlockServiceBindingState{
      process, endpoint, device_identity, g_next_block_service_binding_id,
      true};
  ++g_next_block_service_binding_id;
  WakeList wakes;
  (void)g_kernel_events.Pump(&g_messages.Endpoints(),
                             g_processes.RootProcess(), &wakes);
  ApplyMessageWakes(wakes);
  return MessageStatus::kOk;
}

uint32_t PumpKernelEvents() {
  WakeList wakes;
  const uint32_t delivered = g_kernel_events.Pump(
      &g_messages.Endpoints(), g_processes.RootProcess(), &wakes);
  ApplyMessageWakes(wakes);
  if (g_ps2_irq_event_queued && delivered != 0) {
    g_ps2_irq_event_queued = false;
    WriteSerialLine("OOOS: PS/2 IRQ1 event delivered to ring-3 driver");
  }
  return delivered;
}

namespace {

void WriteSerialHex(uint64_t value);

constexpr uint32_t kVgaWidth = 80;
constexpr uint32_t kVgaHeight = 25;
constexpr uintptr_t kVgaMemory = 0xB8000;
constexpr uint64_t kPhysicalReadLimit = 1ULL << 30;
constexpr uint32_t kDmarScratchBytes = 64U * 1024U;
constexpr uint32_t kVtdCommandWaitSpins = 1000000;
constexpr uint32_t kMaximumPciDevices = 128;

uint8_t g_dmar_scratch[kDmarScratchBytes]{};
DmarInfo g_dmar_info{};
VtdCapabilities g_vtd_capabilities[kMaximumDmarUnits]{};
uint64_t g_vtd_root_tables[kMaximumDmarUnits]{};
bool g_dmar_available = false;
PciDeviceInfo g_pci_devices[kMaximumPciDevices]{};
uint32_t g_pci_device_count = 0;
PciDeviceInfo g_virtio_block_device{};
bool g_virtio_block_found = false;
PciMemoryBar g_virtio_memory_bars[6]{};
bool g_virtio_bars_ready = false;
VirtioPciRegion g_virtio_regions[4]{};
uint32_t g_virtio_region_count = 0;
bool g_virtio_regions_ready = false;
bool g_virtio_device_ready = false;
uint64_t g_virtio_dma_page = 0;
uint64_t g_virtio_dma_iova = 0;
uint16_t g_virtio_domain_id = 0;
uint64_t g_virtio_second_level_root = 0;
uint32_t g_virtio_vtd_unit = kMaximumDmarUnits;
uint64_t g_next_virtio_iova = 0x200000;
bool g_virtio_queue_ready = false;
ProcessId g_virtio_queue_owner = 0;
uint32_t g_virtio_queue_capability_id = 0;
bool g_virtio_bus_master_enabled = false;
ProcessId g_virtio_bus_master_owner = 0;
uint32_t g_virtio_bus_master_capability_id = 0;

constexpr uint32_t kVirtioDeviceCapabilityId = 1;
constexpr uint32_t kMaximumDeviceDmaPages = 16;
struct DeviceDmaPage {
  ProcessId process;
  uint32_t capability_id;
  uint64_t user_virtual_address;
  uint64_t iova;
  uint64_t physical_page;
  bool occupied;
  bool user_mapped;
  bool iova_leaf_present;
  bool invalidation_pending;
};
DeviceDmaPage g_device_dma_pages[kMaximumDeviceDmaPages]{};

volatile uint16_t* const kVga =
    reinterpret_cast<volatile uint16_t*>(kVgaMemory);

bool ReadPhysical(void* context, uint64_t address, uint8_t* output,
                  uint32_t length) {
  (void)context;
  if (output == nullptr || address >= kPhysicalReadLimit ||
      length > kPhysicalReadLimit - address) {
    return false;
  }
  memcpy(output, reinterpret_cast<const void*>(address), length);
  return true;
}

bool ReadPciConfig(void* context, uint8_t bus, uint8_t device,
                   uint8_t function, uint8_t offset, uint32_t* value) {
  (void)context;
  if (value == nullptr || device >= 32 || function >= 8 || offset > 252 ||
      (offset & 3) != 0) {
    return false;
  }
  const uint32_t config_address = 0x80000000u |
                                  (static_cast<uint32_t>(bus) << 16) |
                                  (static_cast<uint32_t>(device) << 11) |
                                  (static_cast<uint32_t>(function) << 8) |
                                  offset;
  __asm__ volatile("outl %0, %w1" : : "a"(config_address), "Nd"(0xCF8));
  __asm__ volatile("inl %w1, %0" : "=a"(*value) : "Nd"(0xCFC));
  return true;
}

bool WritePciConfig(uint8_t bus, uint8_t device, uint8_t function,
                    uint8_t offset, uint32_t value) {
  if (device >= 32 || function >= 8 || offset > 252 || (offset & 3) != 0) {
    return false;
  }
  const uint32_t config_address = 0x80000000u |
                                  (static_cast<uint32_t>(bus) << 16) |
                                  (static_cast<uint32_t>(device) << 11) |
                                  (static_cast<uint32_t>(function) << 8) |
                                  offset;
  __asm__ volatile("outl %0, %w1" : : "a"(config_address), "Nd"(0xCF8));
  __asm__ volatile("outl %0, %w1" : : "a"(value), "Nd"(0xCFC));
  return true;
}

bool WritePciConfigWord(uint8_t bus, uint8_t device, uint8_t function,
                        uint8_t offset, uint16_t value) {
  if (device >= 32 || function >= 8 || offset > 254 || (offset & 1) != 0) {
    return false;
  }
  const uint8_t dword_offset = offset & ~3u;
  const uint32_t config_address = 0x80000000u |
                                  (static_cast<uint32_t>(bus) << 16) |
                                  (static_cast<uint32_t>(device) << 11) |
                                  (static_cast<uint32_t>(function) << 8) |
                                  dword_offset;
  const uint16_t port = static_cast<uint16_t>(0xCFC + (offset & 2));
  __asm__ volatile("outl %0, %w1" : : "a"(config_address), "Nd"(0xCF8));
  __asm__ volatile("outw %0, %w1" : : "a"(value), "Nd"(port));
  return true;
}

bool ProbeVirtioPciBars() {
  if (!g_virtio_block_found) return false;
  const PciDeviceInfo& device = g_virtio_block_device;
  uint32_t command_status = 0;
  if (!ReadPciConfig(nullptr, device.bus, device.device, device.function, 4,
                     &command_status)) {
    return false;
  }
  const uint16_t original_command = static_cast<uint16_t>(command_status);
  const uint16_t probe_command = original_command & ~0x7u;
  if (!WritePciConfig(device.bus, device.device, device.function, 4,
                      probe_command)) {
    return false;
  }

  bool valid = true;
  for (uint8_t index = 0; index < 6; ++index) {
    const uint8_t offset = static_cast<uint8_t>(0x10 + index * 4);
    uint32_t original_low = 0;
    if (!ReadPciConfig(nullptr, device.bus, device.device, device.function,
                       offset, &original_low)) {
      valid = false;
      break;
    }
    if ((original_low & 1u) != 0) continue;
    const uint32_t type = (original_low >> 1) & 3u;
    if (type != 0 && type != 2) continue;
    const bool is_64_bit = type == 2;
    if (is_64_bit && index == 5) {
      valid = false;
      break;
    }
    uint32_t original_high = 0;
    const uint8_t high_offset = static_cast<uint8_t>(offset + 4);
    if (is_64_bit &&
        !ReadPciConfig(nullptr, device.bus, device.device, device.function,
                       high_offset, &original_high)) {
      valid = false;
      break;
    }

    bool probe_ok = true;
    if (is_64_bit) {
      probe_ok = WritePciConfig(device.bus, device.device, device.function,
                                high_offset, 0xFFFFFFFFu);
    }
    probe_ok = probe_ok &&
               WritePciConfig(device.bus, device.device, device.function,
                              offset, 0xFFFFFFFFu);
    uint32_t mask_low = 0;
    uint32_t mask_high = 0;
    probe_ok = probe_ok &&
               ReadPciConfig(nullptr, device.bus, device.device,
                             device.function, offset, &mask_low);
    if (is_64_bit) {
      probe_ok = probe_ok &&
                 ReadPciConfig(nullptr, device.bus, device.device,
                               device.function, high_offset, &mask_high);
    }

    const bool restored_low = WritePciConfig(
        device.bus, device.device, device.function, offset, original_low);
    const bool restored_high =
        !is_64_bit || WritePciConfig(device.bus, device.device,
                                    device.function, high_offset, original_high);
    if (!probe_ok || !restored_low || !restored_high) {
      valid = false;
      break;
    }
    uint32_t restored_low_value = 0;
    uint32_t restored_high_value = 0;
    if (!ReadPciConfig(nullptr, device.bus, device.device, device.function,
                       offset, &restored_low_value) ||
        restored_low_value != original_low ||
        (is_64_bit &&
         (!ReadPciConfig(nullptr, device.bus, device.device, device.function,
                         high_offset, &restored_high_value) ||
          restored_high_value != original_high))) {
      valid = false;
      break;
    }
    PciMemoryBar bar{};
    if (DecodePciMemoryBar(original_low, original_high, mask_low, mask_high,
                           &bar)) {
      if (bar.base >= (1ULL << 52) ||
          bar.size > (1ULL << 52) - bar.base) {
        valid = false;
        break;
      }
      g_virtio_memory_bars[index] = bar;
    }
    if (is_64_bit) ++index;
  }
  const bool command_restored = WritePciConfig(
      device.bus, device.device, device.function, 4,
      static_cast<uint16_t>(original_command & ~0x4u));
  if (!command_restored) return false;
  uint32_t restored_command_status = 0;
  if (!ReadPciConfig(nullptr, device.bus, device.device, device.function, 4,
                     &restored_command_status) ||
      static_cast<uint16_t>(restored_command_status) !=
          static_cast<uint16_t>(original_command & ~0x4u)) {
    return false;
  }
  bool found_memory_bar = false;
  for (const PciMemoryBar& bar : g_virtio_memory_bars) {
    found_memory_bar = found_memory_bar || bar.size != 0;
  }
  g_virtio_bars_ready = valid && found_memory_bar;
  return g_virtio_bars_ready;
}

bool DiscoverPciDevices() {
  const PciScanStatus status = ScanPciDevices(
      ReadPciConfig, nullptr, g_pci_devices, kMaximumPciDevices,
      &g_pci_device_count);
  if (status != PciScanStatus::kOk) return false;
  for (uint32_t index = 0; index < g_pci_device_count; ++index) {
    const PciDeviceInfo& device = g_pci_devices[index];
    if (device.vendor_id == 0x1AF4 &&
        (device.device_id == 0x1001 || device.device_id == 0x1042)) {
      g_virtio_block_device = device;
      g_virtio_block_found = true;
      WriteSerialLine("OOOS: PCI virtio block device discovered");
      WriteSerialHex((static_cast<uint64_t>(device.bus) << 16) |
                     (static_cast<uint64_t>(device.device) << 8) |
                     device.function);
      break;
    }
  }
  if (!g_virtio_block_found) {
    WriteSerialLine("OOOS: PCI virtio block device not present");
  }
  return true;
}

uint64_t* VtdPageEntries(void* context, uint64_t physical_address) {
  (void)context;
  if ((physical_address & (kPageSize - 1)) != 0 ||
      physical_address >= kPhysicalReadLimit) {
    return nullptr;
  }
  return reinterpret_cast<uint64_t*>(physical_address);
}

uint64_t AllocateVtdPage(void* context) {
  (void)context;
  return AllocatePageTable();
}

bool MapVtdRegisterPage(uint64_t physical_address) {
  const uint64_t page = physical_address & ~(kPageSize - 1);
  const MemoryStatus map = MapDevicePage(page, page, kPageWritable);
  return map == MemoryStatus::kOk || map == MemoryStatus::kAlreadyMapped;
}

bool InvalidateVtdCaches(uint32_t unit_index) {
  if (unit_index >= g_dmar_info.unit_count ||
      g_vtd_capabilities[unit_index].version_major >= 6) {
    return false;
  }
  const uint64_t base = g_dmar_info.units[unit_index].register_base;
  const uint64_t iotlb_offset =
      static_cast<uint64_t>(
          g_vtd_capabilities[unit_index].iotlb_register_offset_units) *
      16;
  if (iotlb_offset < 0x20 || iotlb_offset > 0x10000 - 16 ||
      base > (1ULL << 52) - iotlb_offset - 16) {
    WriteSerialLine("OOOS: VT-d IOTLB register offset is unsupported");
    WriteSerialHex(iotlb_offset);
    return false;
  }
  const uint64_t iotlb_page = (base + iotlb_offset) & ~(kPageSize - 1);
  if (!MapVtdRegisterPage(iotlb_page)) {
    WriteSerialLine("OOOS: VT-d IOTLB register mapping failed");
    return false;
  }

  // Publish context, page-table, and unmap stores before requesting hardware
  // cache invalidation. The same path is used for both map and teardown.
  __asm__ volatile("mfence" : : : "memory");
  volatile uint64_t* context_command =
      reinterpret_cast<volatile uint64_t*>(base + 0x28);
  *context_command = (1ULL << 63) | (1ULL << 61);
  bool context_done = false;
  for (uint32_t spin = 0; spin < kVtdCommandWaitSpins; ++spin) {
    const uint64_t command = *context_command;
    if ((command & (1ULL << 63)) == 0) {
      context_done = ((command >> 59) & 0x3) != 0;
      break;
    }
  }
  if (!context_done) {
    WriteSerialLine("OOOS: VT-d context-cache invalidation did not complete");
    return false;
  }

  volatile uint64_t* iotlb_command =
      reinterpret_cast<volatile uint64_t*>(base + iotlb_offset + 8);
  *iotlb_command = (1ULL << 63) | (1ULL << 60);
  for (uint32_t spin = 0; spin < kVtdCommandWaitSpins; ++spin) {
    const uint64_t command = *iotlb_command;
    if ((command & (1ULL << 63)) == 0) {
      const bool completed = ((command >> 57) & 0x3) != 0;
      if (!completed) {
        WriteSerialLine("OOOS: VT-d IOTLB invalidation was rejected");
      }
      return completed;
    }
  }
  WriteSerialLine("OOOS: VT-d IOTLB invalidation did not complete");
  return false;
}

bool InstallVirtioDmaContext() {
  if (!g_virtio_block_found) return false;
  uint32_t unit_index = g_dmar_info.unit_count;
  for (uint32_t index = 0; index < g_dmar_info.unit_count; ++index) {
    const DmarUnit& unit = g_dmar_info.units[index];
    bool covers_device = unit.include_all_devices;
    for (uint32_t scope_index = unit.first_scope;
         !covers_device && scope_index < unit.first_scope + unit.scope_count;
         ++scope_index) {
      const DmarDeviceScope& scope = g_dmar_info.scopes[scope_index];
      covers_device = scope.type == 1 && scope.path_length == 1 &&
                      scope.start_bus == g_virtio_block_device.bus &&
                      scope.device == g_virtio_block_device.device &&
                      scope.function == g_virtio_block_device.function;
    }
    if (unit.segment == 0 && covers_device) {
      if (unit_index != g_dmar_info.unit_count) return false;
      unit_index = index;
    }
  }
  if (unit_index == g_dmar_info.unit_count) {
    WriteSerialLine("OOOS: virtio DMA context has no matching DMAR scope");
    return false;
  }
  if (g_vtd_capabilities[unit_index].version_major >= 6) {
    WriteSerialLine("OOOS: virtio DMA context needs unsupported invalidation");
    return false;
  }

  const uint64_t context_table = AllocatePageTable();
  const uint64_t second_level_root = AllocatePageTable();
  const uint64_t dma_page = AllocatePage();
  if (context_table == 0 || second_level_root == 0 || dma_page == 0) {
    WriteSerialLine("OOOS: virtio DMA page allocation failed");
    return false;
  }
  VtdPageMemory page_memory{nullptr, AllocateVtdPage, VtdPageEntries};
  constexpr uint64_t kDmaIova = 0x100000;
  if (MapVtdSecondLevelPage(page_memory, second_level_root, kDmaIova,
                            dma_page, kVtdDmaReadWrite) != VtdMapStatus::kOk) {
    WriteSerialLine("OOOS: virtio DMA page-table mapping failed");
    return false;
  }

  uint64_t* root = VtdPageEntries(nullptr, g_vtd_root_tables[unit_index]);
  uint64_t* context = VtdPageEntries(nullptr, context_table);
  if (root == nullptr || context == nullptr) {
    WriteSerialLine("OOOS: virtio DMA table access failed");
    return false;
  }
  const uint32_t device_function =
      (static_cast<uint32_t>(g_virtio_block_device.device) << 3) |
      g_virtio_block_device.function;
  const uint32_t context_index = device_function * 2;
  uint64_t context_low = 0;
  uint64_t context_high = 0;
  uint64_t root_low = 0;
  uint64_t root_high = 0;
  constexpr uint16_t kVirtioDomainId = kVirtioDeviceCapabilityId;
  if (!BuildVtdContextEntry(second_level_root, kVirtioDomainId, 1,
                            &context_low, &context_high) ||
      !BuildVtdRootEntry(context_table, &root_low, &root_high)) {
    WriteSerialLine("OOOS: virtio DMA entry construction failed");
    return false;
  }
  context[context_index] = context_low & ~1ULL;
  context[context_index + 1] = context_high;
  __asm__ volatile("mfence" : : : "memory");
  context[context_index] = context_low;

  const uint32_t bus_root_index =
      static_cast<uint32_t>(g_virtio_block_device.bus) * 2;
  root[bus_root_index] = root_low & ~1ULL;
  root[bus_root_index + 1] = root_high;
  __asm__ volatile("mfence" : : : "memory");
  root[bus_root_index] = root_low;
  if (!InvalidateVtdCaches(unit_index)) {
    WriteSerialLine("OOOS: virtio DMA cache invalidation failed");
    return false;
  }

  g_virtio_dma_page = dma_page;
  g_virtio_dma_iova = kDmaIova;
  g_virtio_domain_id = kVirtioDomainId;
  g_virtio_second_level_root = second_level_root;
  g_virtio_vtd_unit = unit_index;
  return true;
}

MessageStatus ReleaseDeviceDmaPage(DeviceDmaPage* allocation) {
  if (allocation == nullptr || !allocation->occupied) {
    return MessageStatus::kInvalidHandle;
  }
  if (g_virtio_bus_master_enabled &&
      allocation->process == g_virtio_bus_master_owner &&
      allocation->capability_id == g_virtio_bus_master_capability_id) {
    return MessageStatus::kPermissionDenied;
  }
  if (g_virtio_queue_ready && allocation->process == g_virtio_queue_owner &&
      allocation->capability_id == g_virtio_queue_capability_id) {
    g_virtio_queue_ready = false;
    g_virtio_queue_owner = 0;
    g_virtio_queue_capability_id = 0;
  }
  ProcessInfo process{};
  if (allocation->user_mapped) {
    if (!g_processes.Get(allocation->process, &process)) {
      return MessageStatus::kInvalidHandle;
    }
    const MemoryStatus unmap_user = UnmapPageInAddressSpace(
        process.address_space_root, allocation->user_virtual_address);
    if (unmap_user != MemoryStatus::kOk &&
        unmap_user != MemoryStatus::kNotMapped) {
      return MessageStatus::kInvalidMessage;
    }
  }
  allocation->user_mapped = false;

  if (allocation->iova_leaf_present) {
    VtdPageMemory page_memory{nullptr, AllocateVtdPage, VtdPageEntries};
    const VtdMapStatus unmap = UnmapVtdSecondLevelPage(
        page_memory, g_virtio_second_level_root, allocation->iova);
    if (unmap != VtdMapStatus::kOk && unmap != VtdMapStatus::kNotMapped) {
      return MessageStatus::kInvalidMessage;
    }
    allocation->iova_leaf_present = false;
    allocation->invalidation_pending = true;
  }
  if (allocation->invalidation_pending) {
    if (!InvalidateVtdCaches(g_virtio_vtd_unit)) {
      return MessageStatus::kPermissionDenied;
    }
    allocation->invalidation_pending = false;
  }
  if (FreePage(allocation->physical_page) != MemoryStatus::kOk) {
    return MessageStatus::kInvalidMessage;
  }
  *allocation = DeviceDmaPage{};
  return MessageStatus::kOk;
}

MessageStatus AllocateVirtioDmaPage(void* context, ObjectId process_id,
                                    uint32_t capability_id,
                                    uint64_t user_virtual_address,
                                    uint64_t* out_iova) {
  (void)context;
  if (capability_id != kVirtioDeviceCapabilityId ||
      !g_virtio_device_ready || out_iova == nullptr) {
    return MessageStatus::kPermissionDenied;
  }
  if ((user_virtual_address & (kPageSize - 1)) != 0 ||
      user_virtual_address < kModuleMinimumAddress ||
      user_virtual_address >= kModuleMaximumAddress) {
    return MessageStatus::kInvalidMessage;
  }
  ProcessInfo process{};
  if (!g_processes.Get(process_id, &process) ||
      process.privilege != Privilege::kUser) {
    return MessageStatus::kPermissionDenied;
  }
  DeviceDmaPage* allocation = nullptr;
  for (DeviceDmaPage& candidate : g_device_dma_pages) {
    if (candidate.occupied && candidate.process == process_id &&
        candidate.user_virtual_address == user_virtual_address) {
      return MessageStatus::kInvalidMessage;
    }
    if (!candidate.occupied && allocation == nullptr) allocation = &candidate;
  }
  if (allocation == nullptr || g_next_virtio_iova >= (1ULL << 39)) {
    return MessageStatus::kOutOfMemory;
  }
  const uint64_t physical_page = AllocatePage();
  if (physical_page == 0) return MessageStatus::kOutOfMemory;
  const uint64_t iova = g_next_virtio_iova;
  g_next_virtio_iova += kPageSize;
  *allocation = DeviceDmaPage{process_id, capability_id, user_virtual_address,
                              iova, physical_page, true, false, false, false};

  VtdPageMemory page_memory{nullptr, AllocateVtdPage, VtdPageEntries};
  const VtdMapStatus map = MapVtdSecondLevelPage(
      page_memory, g_virtio_second_level_root, iova, physical_page,
      kVtdDmaReadWrite);
  if (map != VtdMapStatus::kOk) {
    *allocation = DeviceDmaPage{};
    (void)FreePage(physical_page);
    return map == VtdMapStatus::kOutOfMemory ? MessageStatus::kOutOfMemory
                                             : MessageStatus::kInvalidMessage;
  }
  allocation->iova_leaf_present = true;
  allocation->invalidation_pending = true;
  if (!InvalidateVtdCaches(g_virtio_vtd_unit)) {
    return MessageStatus::kPermissionDenied;
  }
  allocation->invalidation_pending = false;

  const MemoryStatus user_map = MapPageInAddressSpace(
      process.address_space_root, user_virtual_address, physical_page,
      kPageWritable | kPageUser);
  if (user_map != MemoryStatus::kOk) {
    (void)ReleaseDeviceDmaPage(allocation);
    return user_map == MemoryStatus::kOutOfMemory ? MessageStatus::kOutOfMemory
                                                  : MessageStatus::kInvalidMessage;
  }
  allocation->user_mapped = true;
  *out_iova = iova;
  WriteSerialLine("OOOS: ring-3 device DMA page allocated");
  return MessageStatus::kOk;
}

MessageStatus FreeVirtioDmaPage(void* context, ObjectId process_id,
                                uint32_t capability_id,
                                uint64_t user_virtual_address) {
  (void)context;
  if (capability_id != kVirtioDeviceCapabilityId) {
    return MessageStatus::kPermissionDenied;
  }
  for (DeviceDmaPage& allocation : g_device_dma_pages) {
    if (allocation.occupied && allocation.process == process_id &&
        allocation.capability_id == capability_id &&
        allocation.user_virtual_address == user_virtual_address) {
      const MessageStatus status = ReleaseDeviceDmaPage(&allocation);
      if (status == MessageStatus::kOk) {
        WriteSerialLine("OOOS: ring-3 device DMA page released");
      }
      return status;
    }
  }
  return MessageStatus::kInvalidHandle;
}

MessageStatus ReadVirtioPciConfig(void* context, uint32_t capability_id,
                                  uint16_t offset, uint8_t width,
                                  uint32_t* out_value) {
  (void)context;
  if (capability_id != kVirtioDeviceCapabilityId ||
      !g_virtio_device_ready || out_value == nullptr) {
    return MessageStatus::kPermissionDenied;
  }
  if ((width != 1 && width != 2 && width != 4) || offset >= 256 ||
      width > 256 - offset || (offset % width) != 0) {
    return MessageStatus::kInvalidMessage;
  }
  const uint8_t dword_offset = static_cast<uint8_t>(offset & ~3u);
  uint32_t dword = 0;
  if (!ReadPciConfig(nullptr, g_virtio_block_device.bus,
                     g_virtio_block_device.device,
                     g_virtio_block_device.function, dword_offset, &dword)) {
    return MessageStatus::kInvalidMessage;
  }
  const uint32_t shift = static_cast<uint32_t>(offset & 3u) * 8;
  const uint32_t mask = width == 4 ? 0xFFFFFFFFu
                                   : (1u << (static_cast<uint32_t>(width) * 8)) -
                                         1u;
  *out_value = (dword >> shift) & mask;
  if (offset == 0 && width == 4) {
    WriteSerialLine("OOOS: ring-3 PCI config read passed");
  }
  return MessageStatus::kOk;
}

MessageStatus SetVirtioBusMaster(void* context, ObjectId process_id,
                                 uint32_t capability_id, bool enabled) {
  (void)context;
  if (capability_id != kVirtioDeviceCapabilityId ||
      !g_virtio_device_ready) {
    return MessageStatus::kPermissionDenied;
  }
  if (enabled) {
    if (!g_virtio_queue_ready || g_virtio_queue_owner != process_id ||
        g_virtio_queue_capability_id != capability_id) {
      WriteSerialLine("OOOS: bus mastering denied before queue validation");
      return MessageStatus::kPermissionDenied;
    }
    if (g_virtio_bus_master_enabled) {
      return g_virtio_bus_master_owner == process_id &&
                     g_virtio_bus_master_capability_id == capability_id
                 ? MessageStatus::kOk
                 : MessageStatus::kPermissionDenied;
    }
  } else {
    if (!g_virtio_bus_master_enabled) return MessageStatus::kOk;
    if (g_virtio_bus_master_owner != process_id ||
        g_virtio_bus_master_capability_id != capability_id ||
        g_virtio_queue_ready) {
      return MessageStatus::kPermissionDenied;
    }
  }

  uint32_t command_status = 0;
  if (!ReadPciConfig(nullptr, g_virtio_block_device.bus,
                     g_virtio_block_device.device,
                     g_virtio_block_device.function, 4, &command_status)) {
    return MessageStatus::kInvalidMessage;
  }
  uint16_t command = static_cast<uint16_t>(command_status);
  if (enabled) command |= 1u << 2;
  else command &= static_cast<uint16_t>(~(1u << 2));
  if (!WritePciConfigWord(g_virtio_block_device.bus,
                          g_virtio_block_device.device,
                          g_virtio_block_device.function, 4, command) ||
      !ReadPciConfig(nullptr, g_virtio_block_device.bus,
                     g_virtio_block_device.device,
                     g_virtio_block_device.function, 4, &command_status) ||
      ((command_status & (1u << 2)) != 0) != enabled) {
    return MessageStatus::kInvalidMessage;
  }
  g_virtio_bus_master_enabled = enabled;
  if (enabled) {
    g_virtio_bus_master_owner = process_id;
    g_virtio_bus_master_capability_id = capability_id;
    WriteSerialLine("OOOS: virtio bus mastering enabled after queue validation");
  } else {
    g_virtio_bus_master_owner = 0;
    g_virtio_bus_master_capability_id = 0;
    WriteSerialLine("OOOS: virtio bus mastering disabled");
  }
  return MessageStatus::kOk;
}

bool VirtioDmaRangeOwned(void* context, ObjectId process_id,
                         uint32_t capability_id, uint64_t iova,
                         uint64_t length) {
  (void)context;
  if (length == 0 || iova > UINT64_MAX - length) return false;
  uint64_t cursor = iova;
  uint64_t remaining = length;
  while (remaining != 0) {
    const DeviceDmaPage* matching = nullptr;
    uint64_t page_offset = 0;
    for (const DeviceDmaPage& allocation : g_device_dma_pages) {
      if (!allocation.occupied || !allocation.user_mapped ||
          !allocation.iova_leaf_present ||
          allocation.invalidation_pending || allocation.process != process_id ||
          allocation.capability_id != capability_id || cursor < allocation.iova) {
        continue;
      }
      const uint64_t offset = cursor - allocation.iova;
      if (offset < kPageSize) {
        matching = &allocation;
        page_offset = offset;
        break;
      }
    }
    if (matching == nullptr) return false;
    const uint64_t bytes_in_page = kPageSize - page_offset;
    const uint64_t covered = remaining < bytes_in_page ? remaining
                                                       : bytes_in_page;
    cursor += covered;
    remaining -= covered;
  }
  return true;
}

bool VirtioMmioPhysicalAddress(uint32_t capability_id, uint8_t config_type,
                               uint32_t offset, uint8_t width,
                               uint64_t* physical_address) {
  if (capability_id != kVirtioDeviceCapabilityId ||
      !g_virtio_device_ready || physical_address == nullptr ||
      config_type < 1 || config_type > 4 ||
      (width != 1 && width != 2 && width != 4)) {
    return false;
  }
  const VirtioPciRegion* region = nullptr;
  for (uint32_t index = 0; index < g_virtio_region_count; ++index) {
    if (g_virtio_regions[index].config_type == config_type) {
      region = &g_virtio_regions[index];
      break;
    }
  }
  if (region == nullptr || region->bar_index >= 6 ||
      offset > region->length || width > region->length - offset) {
    return false;
  }
  const PciMemoryBar& bar = g_virtio_memory_bars[region->bar_index];
  const uint64_t relative = static_cast<uint64_t>(region->offset) + offset;
  if (relative > bar.size || width > bar.size - relative ||
      bar.base > (1ULL << 52) - relative - width) {
    return false;
  }
  const uint64_t address = bar.base + relative;
  if ((address & (width - 1u)) != 0) return false;
  *physical_address = address;
  return true;
}

MessageStatus ReadVirtioMmio(void* context, ObjectId process_id,
                             uint32_t capability_id,
                             uint8_t config_type, uint32_t offset,
                             uint8_t width, uint32_t* out_value) {
  (void)context;
  (void)process_id;
  uint64_t address = 0;
  if (out_value == nullptr ||
      !VirtioMmioPhysicalAddress(capability_id, config_type, offset, width,
                                 &address)) {
    return MessageStatus::kPermissionDenied;
  }
  const uint64_t page = address & ~(kPageSize - 1);
  const MemoryStatus mapping = MapDevicePage(page, page, kPageWritable);
  if (mapping != MemoryStatus::kOk &&
      mapping != MemoryStatus::kAlreadyMapped) {
    return MessageStatus::kInvalidMessage;
  }
  if (width == 1) {
    *out_value = *reinterpret_cast<volatile const uint8_t*>(address);
  } else if (width == 2) {
    *out_value = *reinterpret_cast<volatile const uint16_t*>(address);
  } else {
    *out_value = *reinterpret_cast<volatile const uint32_t*>(address);
  }
  if (config_type == 1 && offset == 0 && width == 4) {
    WriteSerialLine("OOOS: ring-3 virtio MMIO read passed");
  }
  return MessageStatus::kOk;
}

bool ReadVirtioCommon16(ObjectId process_id, uint32_t capability_id,
                       uint32_t offset, uint16_t* value) {
  uint32_t result = 0;
  if (value == nullptr ||
      ReadVirtioMmio(nullptr, process_id, capability_id, 1, offset, 2,
                     &result) != MessageStatus::kOk) {
    return false;
  }
  *value = static_cast<uint16_t>(result);
  return true;
}

bool ReadVirtioCommon64(ObjectId process_id, uint32_t capability_id,
                       uint32_t offset, uint64_t* value) {
  uint32_t low = 0;
  uint32_t high = 0;
  if (value == nullptr ||
      ReadVirtioMmio(nullptr, process_id, capability_id, 1, offset, 4, &low) !=
          MessageStatus::kOk ||
      ReadVirtioMmio(nullptr, process_id, capability_id, 1, offset + 4, 4,
                     &high) != MessageStatus::kOk) {
    return false;
  }
  *value = (static_cast<uint64_t>(high) << 32) | low;
  return true;
}

MessageStatus ValidateVirtioQueueEnable(ObjectId process_id,
                                        uint32_t capability_id) {
  uint16_t queue_count = 0;
  uint16_t queue_index = 0;
  uint16_t queue_size = 0;
  uint16_t queue_enable = 0;
  uint64_t descriptors = 0;
  uint64_t available = 0;
  uint64_t used = 0;
  if (!ReadVirtioCommon16(process_id, capability_id, 18, &queue_count) ||
      !ReadVirtioCommon16(process_id, capability_id, 22, &queue_index) ||
      !ReadVirtioCommon16(process_id, capability_id, 24, &queue_size) ||
      !ReadVirtioCommon16(process_id, capability_id, 28, &queue_enable) ||
      !ReadVirtioCommon64(process_id, capability_id, 32, &descriptors) ||
      !ReadVirtioCommon64(process_id, capability_id, 40, &available) ||
      !ReadVirtioCommon64(process_id, capability_id, 48, &used)) {
    return MessageStatus::kInvalidMessage;
  }
  if (queue_enable != 0) {
    return MessageStatus::kInvalidMessage;
  }
  const VirtioQueueAddresses addresses{descriptors, available, used};
  const VirtioQueueStatus validation = ValidateVirtioQueue(
      process_id, capability_id, queue_index, queue_count, queue_size,
      queue_size, addresses, VirtioDmaRangeOwned, nullptr);
  if (validation != VirtioQueueStatus::kOk) {
    if (validation == VirtioQueueStatus::kDmaRangeDenied) {
      WriteSerialLine("OOOS: virtio queue DMA range rejected");
    } else {
      WriteSerialLine("OOOS: virtio queue configuration rejected");
    }
    return MessageStatus::kPermissionDenied;
  }
  return MessageStatus::kOk;
}

MessageStatus WriteVirtioMmio(void* context, ObjectId process_id,
                              uint32_t capability_id,
                              uint8_t config_type, uint32_t offset,
                              uint8_t width, uint32_t value) {
  (void)context;
  uint64_t address = 0;
  if (!VirtioMmioPhysicalAddress(capability_id, config_type, offset, width,
                                 &address)) {
    return MessageStatus::kPermissionDenied;
  }
  if (config_type == 1 && offset == 28) {
    if (width != 2 || value > 1) return MessageStatus::kInvalidMessage;
    if (value == 1) {
      const MessageStatus queue_status =
          ValidateVirtioQueueEnable(process_id, capability_id);
      if (queue_status != MessageStatus::kOk) return queue_status;
    }
  }
  const bool queue_register_write =
      config_type == 1 &&
      (offset == 22 || offset == 24 || offset == 28 ||
       (offset >= 32 && offset < 56) ||
       (offset == 20 && width == 1 && value == 0));
  if (g_virtio_bus_master_enabled && queue_register_write &&
      !(offset == 28 && width == 2 && value == 0 &&
        g_virtio_bus_master_owner == process_id &&
        g_virtio_bus_master_capability_id == capability_id)) {
    return MessageStatus::kPermissionDenied;
  }
  if (config_type == 1 &&
      (offset == 22 || offset == 24 || offset == 28 ||
       (offset >= 32 && offset < 56) ||
       (offset == 20 && width == 1 && value == 0))) {
    if ((offset == 22 || offset == 24 || offset == 28) && width != 2) {
      return MessageStatus::kInvalidMessage;
    }
    if (offset >= 32 && (width != 4 || ((offset - 32) % 4) != 0)) {
      return MessageStatus::kInvalidMessage;
    }
    if (offset == 22) {
      uint16_t queue_count = 0;
      if (!ReadVirtioCommon16(process_id, capability_id, 18, &queue_count) ||
          value >= queue_count) {
        return MessageStatus::kInvalidMessage;
      }
    }
    if (offset == 24) {
      uint16_t maximum = 0;
      const uint16_t requested = static_cast<uint16_t>(value);
      if (value > UINT16_MAX ||
          !ReadVirtioCommon16(process_id, capability_id, 24, &maximum) ||
          requested == 0 || (requested & (requested - 1)) != 0 ||
          requested > maximum || requested > 256) {
        return MessageStatus::kInvalidMessage;
      }
    }
  }
  const uint64_t page = address & ~(kPageSize - 1);
  const MemoryStatus mapping = MapDevicePage(page, page, kPageWritable);
  if (mapping != MemoryStatus::kOk &&
      mapping != MemoryStatus::kAlreadyMapped) {
    return MessageStatus::kInvalidMessage;
  }
  if (width == 1) {
    *reinterpret_cast<volatile uint8_t*>(address) =
        static_cast<uint8_t>(value);
  } else if (width == 2) {
    *reinterpret_cast<volatile uint16_t*>(address) =
        static_cast<uint16_t>(value);
  } else {
    *reinterpret_cast<volatile uint32_t*>(address) = value;
  }
  __asm__ volatile("mfence" : : : "memory");
  if (queue_register_write) {
    g_virtio_queue_ready = false;
    g_virtio_queue_owner = 0;
    g_virtio_queue_capability_id = 0;
  }
  if (config_type == 1 && offset == 0 && width == 4) {
    WriteSerialLine("OOOS: ring-3 virtio MMIO write passed");
  }
  if (config_type == 1 && offset == 28 && width == 2 && value == 1) {
    g_virtio_queue_ready = true;
    g_virtio_queue_owner = process_id;
    g_virtio_queue_capability_id = capability_id;
    WriteSerialLine("OOOS: virtio queue DMA ranges validated");
  }
  return MessageStatus::kOk;
}

bool IsPs2ControllerPort(uint16_t port) {
  return port == 0x60 || port == 0x64;
}

MessageStatus ReadPs2Port(void* context, ObjectId process_id,
                          uint32_t capability_id, uint16_t port,
                          uint8_t width, uint32_t* out_value) {
  (void)context;
  ProcessInfo process{};
  if (capability_id != kPs2DeviceCapabilityId ||
      !IsPs2ControllerPort(port) || width != 1 || out_value == nullptr ||
      !g_processes.Get(process_id, &process) ||
      process.privilege != Privilege::kUser) {
    return MessageStatus::kPermissionDenied;
  }
  uint8_t value = 0;
  __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
  *out_value = value;
  return MessageStatus::kOk;
}

MessageStatus WritePs2Port(void* context, ObjectId process_id,
                           uint32_t capability_id, uint16_t port,
                           uint8_t width, uint32_t value) {
  (void)context;
  ProcessInfo process{};
  if (capability_id != kPs2DeviceCapabilityId ||
      !IsPs2ControllerPort(port) || width != 1 || value > UINT8_MAX ||
      !g_processes.Get(process_id, &process) ||
      process.privilege != Privilege::kUser) {
    return MessageStatus::kPermissionDenied;
  }
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(value)),
                   "Nd"(port));
  return MessageStatus::kOk;
}

bool ReleaseProcessDmaPages(ProcessId process_id) {
  bool address_space_safe_to_destroy = true;
  if (g_virtio_bus_master_enabled &&
      g_virtio_bus_master_owner == process_id && !g_virtio_queue_ready) {
    if (SetVirtioBusMaster(nullptr, process_id,
                           g_virtio_bus_master_capability_id, false) !=
        MessageStatus::kOk) {
      WriteSerialLine("OOOS: bus mastering teardown deferred after process exit");
    }
  }
  for (DeviceDmaPage& allocation : g_device_dma_pages) {
    if (!allocation.occupied || allocation.process != process_id) continue;
    if (ReleaseDeviceDmaPage(&allocation) == MessageStatus::kOk) continue;
    if (allocation.user_mapped) {
      ProcessInfo process{};
      if (!g_processes.Get(process_id, &process)) {
        address_space_safe_to_destroy = false;
      } else {
        const MemoryStatus unmap = UnmapPageInAddressSpace(
            process.address_space_root, allocation.user_virtual_address);
        if (unmap == MemoryStatus::kOk || unmap == MemoryStatus::kNotMapped) {
          // Keep the physical page allocated while any IOMMU mapping remains.
          allocation.user_mapped = false;
        } else {
          address_space_safe_to_destroy = false;
        }
      }
    }
    if (allocation.occupied) {
      WriteSerialLine("OOOS: DMA page teardown deferred after process exit");
    }
  }
  return address_space_safe_to_destroy;
}

bool InitializeVtdUnits() {
  if (!g_dmar_available || g_dmar_info.unit_count == 0) return false;
  for (uint32_t index = 0; index < g_dmar_info.unit_count; ++index) {
    const uint64_t base = g_dmar_info.units[index].register_base;
    const MemoryStatus map = MapDevicePage(base, base, kPageWritable);
    if (map != MemoryStatus::kOk && map != MemoryStatus::kAlreadyMapped) {
      return false;
    }
    volatile const uint32_t* registers =
        reinterpret_cast<volatile const uint32_t*>(base);
    const uint32_t version = registers[0];
    const uint64_t capability =
        *reinterpret_cast<volatile const uint64_t*>(base + 0x08);
    const uint64_t extended_capability =
        *reinterpret_cast<volatile const uint64_t*>(base + 0x10);
    if (!DecodeVtdCapabilities(version, capability, extended_capability,
                               &g_vtd_capabilities[index]) ||
        g_vtd_capabilities[index].max_guest_address_width < 38) {
      return false;
    }
    const uint64_t root_table = AllocatePageTable();
    if (root_table == 0) return false;
    g_vtd_root_tables[index] = root_table;
    *reinterpret_cast<volatile uint64_t*>(base + 0x20) = root_table;
    *reinterpret_cast<volatile uint32_t*>(base + 0x18) = 1u << 30;
    bool root_accepted = false;
    for (uint32_t spin = 0; spin < kVtdCommandWaitSpins; ++spin) {
      if ((registers[7] & (1u << 30)) != 0) {
        root_accepted = true;
        break;
      }
    }
    if (!root_accepted) return false;
    *reinterpret_cast<volatile uint32_t*>(base + 0x18) = 1u << 31;
    bool translation_enabled = false;
    for (uint32_t spin = 0; spin < kVtdCommandWaitSpins; ++spin) {
      if ((registers[7] & (1u << 31)) != 0) {
        translation_enabled = true;
        break;
      }
    }
    if (!translation_enabled) return false;
  }
  return true;
}

void* AllocateKernelMemory(void* context, uint64_t size) {
  (void)context;
  return KernelAllocate(size);
}

void FreeKernelMemory(void* context, void* memory, uint64_t size) {
  (void)context;
  KernelFree(memory, size);
}

MessageMemory KernelMessageMemory() {
  return MessageMemory{nullptr, AllocateKernelMemory, FreeKernelMemory};
}

HandleMemory KernelHandleMemory() {
  return HandleMemory{nullptr, AllocateKernelMemory, FreeKernelMemory};
}

uint64_t ReadCr3() {
  uint64_t value = 0;
  __asm__ volatile("mov %%cr3, %0" : "=r"(value));
  return value;
}

bool KernelWriteUserBytes(void* context, ObjectId process, uint64_t address,
                          const uint8_t* bytes, uint32_t length) {
  (void)context;
  ProcessInfo info{};
  if (!g_processes.Get(process, &info)) {
    (void)g_scheduler.Exit(process);
    (void)g_processes.Destroy(process);
    return false;
  }
  if (!UserRangeWritable(process, address, length)) return false;
  const uint64_t previous = ReadCr3();
  ActivateAddressSpace(info.address_space_root);
  uint8_t* destination = reinterpret_cast<uint8_t*>(address);
  for (uint32_t index = 0; index < length; ++index) {
    destination[index] = bytes[index];
  }
  ActivateAddressSpace(previous);
  return true;
}

bool KernelWriteUserU32(void* context, ObjectId process, uint64_t address,
                        uint32_t value) {
  (void)context;
  ProcessInfo info{};
  if (!g_processes.Get(process, &info)) return false;
  if (!UserRangeWritable(process, address, sizeof(uint32_t))) return false;
  const uint64_t previous = ReadCr3();
  ActivateAddressSpace(info.address_space_root);
  *reinterpret_cast<uint32_t*>(address) = value;
  ActivateAddressSpace(previous);
  return true;
}

MessageUserCopy KernelMessageUserCopy() {
  return MessageUserCopy{nullptr, KernelWriteUserBytes, KernelWriteUserU32};
}

bool KernelUserRangeMapped(void* context, ObjectId process, uint64_t address,
                           uint64_t length) {
  (void)context;
  return UserRangeMapped(process, address, length);
}

bool KernelUserRangeWritable(void* context, ObjectId process, uint64_t address,
                             uint64_t length) {
  (void)context;
  return UserRangeWritable(process, address, length);
}

ProcessMemoryWriter KernelProcessMemoryWriter() {
  return ProcessMemoryWriter{nullptr, KernelWriteUserBytes};
}

[[noreturn]] void Halt() {
  for (;;) {
    __asm__ volatile("cli; hlt");
  }
}

[[noreturn]] void Panic(const char* reason) {
  WriteSerialLine("OOOS: PANIC");
  WriteSerialLine(reason);
  Halt();
}

BootInfo ValidateBootInfo(uint32_t multiboot_magic,
                          uint32_t multiboot_info_address) {
  const MultibootInfo* info = multiboot_info_address == 0
                                  ? nullptr
                                  : reinterpret_cast<const MultibootInfo*>(
                                        static_cast<uintptr_t>(
                                            multiboot_info_address));
  const BootValidationStatus status =
      ValidateBootInfoData(multiboot_magic, info);
  if (status != BootValidationStatus::kOk) {
    Panic(BootValidationFailureReason(status));
  }

  return BootInfo{multiboot_magic, info};
}

ooos::module::VgaTextStatus WriteVgaTextCells(
    uint16_t row, uint16_t column, uint16_t count, const uint8_t* cell_bytes) {
  if (cell_bytes == nullptr || row >= kVgaHeight || column >= kVgaWidth ||
      count == 0 || count > kVgaWidth - column)
    return ooos::module::VgaTextStatus::kInvalidRequest;
  const uint32_t offset = row * kVgaWidth + column;
  for (uint16_t index = 0; index < count; ++index)
    kVga[offset + index] =
        ooos::wire::Read16(cell_bytes + index * sizeof(uint16_t));
  return ooos::module::VgaTextStatus::kOk;
}

void WritePort8(uint16_t port, uint8_t value) {
  __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

uint8_t ReadPort8(uint16_t port) {
  uint8_t value = 0;
  __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
  return value;
}

void InitializeVgaTextMode() {
  static constexpr uint8_t kSequencerRegisters[] = {
      0x00, 0x03, 0x00, 0x07,
  };
  static constexpr uint8_t kCrtcRegisters[] = {
      0x5F, 0x4F, 0x50, 0x82, 0x55, 0x81, 0xBF, 0x1F, 0x00,
      0x4F, 0x0D, 0x0E, 0x00, 0x00, 0x00, 0x00, 0x9C, 0x8E,
      0x8F, 0x28, 0x1F, 0x96, 0xB9, 0xA3, 0xFF,
  };
  static constexpr uint8_t kGraphicsRegisters[] = {
      0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x0E, 0x0F, 0xFF,
  };
  static constexpr uint8_t kAttributeRegisters[] = {
      0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07, 0x38, 0x39, 0x3A,
      0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x0C, 0x00, 0x0F, 0x08, 0x00,
  };

  WritePort8(0x3C2, 0x67);
  WritePort8(0x3C4, 0x00);
  WritePort8(0x3C5, 0x01);
  for (uint8_t index = 0; index < sizeof(kSequencerRegisters); ++index) {
    WritePort8(0x3C4, index + 1);
    WritePort8(0x3C5, kSequencerRegisters[index]);
  }

  WritePort8(0x3D4, 0x11);
  WritePort8(0x3D5, ReadPort8(0x3D5) & 0x7F);
  for (uint8_t index = 0; index < sizeof(kCrtcRegisters); ++index) {
    WritePort8(0x3D4, index);
    WritePort8(0x3D5, kCrtcRegisters[index]);
  }
  for (uint8_t index = 0; index < sizeof(kGraphicsRegisters); ++index) {
    WritePort8(0x3CE, index);
    WritePort8(0x3CF, kGraphicsRegisters[index]);
  }

  (void)ReadPort8(0x3DA);
  for (uint8_t index = 0; index < sizeof(kAttributeRegisters); ++index) {
    WritePort8(0x3C0, index);
    WritePort8(0x3C0, kAttributeRegisters[index]);
  }
  WritePort8(0x3C0, 0x20);

  static constexpr uint8_t kDacPalette[] = {
      0x00, 0x00, 0x00, 0x00, 0x00, 0x2A, 0x00, 0x2A, 0x00, 0x00, 0x2A, 0x2A,
      0x2A, 0x00, 0x00, 0x2A, 0x00, 0x2A, 0x2A, 0x15, 0x00, 0x2A, 0x2A, 0x2A,
      0x15, 0x15, 0x15, 0x15, 0x15, 0x3F, 0x15, 0x3F, 0x15, 0x15, 0x3F, 0x3F,
      0x3F, 0x15, 0x15, 0x3F, 0x15, 0x3F, 0x3F, 0x3F, 0x15, 0x3F, 0x3F, 0x3F,
  };
  WritePort8(0x3C8, 0);
  for (uint8_t index = 0; index < sizeof(kDacPalette); ++index)
    WritePort8(0x3C9, kDacPalette[index]);

  WritePort8(0x3C4, 0x00);
  WritePort8(0x3C5, 0x03);

  for (uint32_t index = 0; index < kVgaWidth * kVgaHeight; ++index)
    kVga[index] = 0x0720;
}

ooos::module::VgaTextStatus SetVgaTextCursor(uint16_t row, uint16_t column,
                                             bool visible) {
  if (row >= kVgaHeight || column >= kVgaWidth)
    return ooos::module::VgaTextStatus::kInvalidRequest;
  if (!visible) {
    __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x0A)),
                     "Nd"(static_cast<uint16_t>(0x3D4)));
    __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x20)),
                     "Nd"(static_cast<uint16_t>(0x3D5)));
    return ooos::module::VgaTextStatus::kOk;
  }
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x0A)),
                   "Nd"(static_cast<uint16_t>(0x3D4)));
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x0D)),
                   "Nd"(static_cast<uint16_t>(0x3D5)));
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x0B)),
                   "Nd"(static_cast<uint16_t>(0x3D4)));
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x0F)),
                   "Nd"(static_cast<uint16_t>(0x3D5)));
  const uint16_t position = row * kVgaWidth + column;
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x0F)),
                   "Nd"(static_cast<uint16_t>(0x3D4)));
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(position)),
                   "Nd"(static_cast<uint16_t>(0x3D5)));
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x0E)),
                   "Nd"(static_cast<uint16_t>(0x3D4)));
  __asm__ volatile("outb %0, %1"
                   :
                   : "a"(static_cast<uint8_t>(position >> 8)),
                     "Nd"(static_cast<uint16_t>(0x3D5)));
  return ooos::module::VgaTextStatus::kOk;
}

void WriteSerialHex(uint64_t value) {
  static constexpr char kHex[] = "0123456789abcdef";
  char buffer[19] = "0x0000000000000000";
  for (uint32_t index = 0; index < 16; ++index) {
    buffer[2 + index] = kHex[(value >> (60 - index * 4)) & 0xF];
  }
  WriteSerialLine(buffer);
}

bool RunMemorySmokeTest() {
  constexpr uint64_t kTestVirtualAddress = 0x100000000ULL;
  const uint64_t page = AllocatePage();
  if (page == 0) {
    WriteSerialLine("OOOS: smoke failure: page allocation");
    return false;
  }
  if (MapPage(kTestVirtualAddress, page, kPageWritable) !=
      MemoryStatus::kOk) {
    WriteSerialLine("OOOS: smoke failure: map");
    return false;
  }
  uint64_t translated = 0;
  const bool translated_ok =
      TranslatePage(kTestVirtualAddress + 17, &translated) &&
      translated == page + 17;
  if (!translated_ok) WriteSerialLine("OOOS: smoke failure: translate");
  const bool unmapped = UnmapPage(kTestVirtualAddress) == MemoryStatus::kOk;
  if (!unmapped) WriteSerialLine("OOOS: smoke failure: unmap");
  const bool freed = FreePage(page) == MemoryStatus::kOk;
  if (!freed) {
    WriteSerialLine("OOOS: smoke failure: free");
    WriteSerialHex(page);
  }
  return translated_ok && unmapped && freed;
}

bool RunAddressSpaceSmokeTest() {
  constexpr uint64_t kTestAddress = 0x8000000000ULL;
  const uint64_t before = AvailablePageCount();
  const uint64_t root = AllocateAddressSpace();
  if (root == 0) return false;
  const uint64_t page = AllocatePage();
  const uint64_t supervisor_page = AllocatePage();
  if (page == 0 || supervisor_page == 0) return false;
  // Create the shared intermediate tables with a supervisor mapping first,
  // then map a user page in the same table and check effective permissions.
  if (MapPageInAddressSpace(root, kTestAddress + kPageSize, supervisor_page,
                            kPageWritable) != MemoryStatus::kOk) {
    return false;
  }
  if (MapPageInAddressSpace(root, kTestAddress, page,
                            kPageWritable | kPageUser) != MemoryStatus::kOk) {
    return false;
  }
  uint64_t effective_address = 0;
  uint64_t effective_flags = 0;
  if (!TranslatePageInAddressSpace(root, kTestAddress + 17,
                                   &effective_address, &effective_flags) ||
      effective_address != page + 17 ||
      (effective_flags & kPageUser) == 0 ||
      (effective_flags & (kPageWriteThrough | kPageCacheDisable)) != 0) {
    return false;
  }
  constexpr uint64_t kDevicePhysicalAddress = 0x100000000ULL;
  constexpr uint64_t kDeviceVirtualAddress = kTestAddress + 2 * kPageSize;
  if (MapPageInAddressSpace(root, kDeviceVirtualAddress,
                            kDevicePhysicalAddress,
                            kPageWritable | kPageUser) !=
      MemoryStatus::kInvalidAddress) {
    return false;
  }
  if (MapDevicePageInAddressSpace(root, kDeviceVirtualAddress,
                                  kDevicePhysicalAddress,
                                  kPageWritable | kPageUser) !=
      MemoryStatus::kOk ||
      !TranslatePageInAddressSpace(root, kDeviceVirtualAddress + 23,
                                   &effective_address, &effective_flags) ||
      effective_address != kDevicePhysicalAddress + 23 ||
      (effective_flags & kPageUser) == 0 ||
      (effective_flags & (kPageWriteThrough | kPageCacheDisable)) !=
          (kPageWriteThrough | kPageCacheDisable)) {
    return false;
  }
  if (FreePage(page) != MemoryStatus::kPageInUse) return false;
  // Non-canonical and invalid-root mappings must be rejected.
  if (MapPageInAddressSpace(root, 0x0000800000000000ULL, page,
                            kPageWritable | kPageUser) !=
          MemoryStatus::kInvalidAddress ||
      MapPageInAddressSpace(0x1000, kTestAddress, page, kPageWritable) !=
          MemoryStatus::kInvalidAddress ||
      MapPageInAddressSpace(root, 0x100000000ULL, page, kPageWritable) !=
          MemoryStatus::kInvalidAddress) {
    return false;
  }
  if (UnmapPageInAddressSpace(root, kTestAddress) != MemoryStatus::kOk ||
      UnmapPageInAddressSpace(root, kTestAddress + kPageSize) !=
          MemoryStatus::kOk ||
      FreePage(page) != MemoryStatus::kOk ||
      FreePage(supervisor_page) != MemoryStatus::kOk) {
    return false;
  }
  if (DestroyAddressSpace(root) != MemoryStatus::kOk ||
      DestroyAddressSpace(root) != MemoryStatus::kInvalidAddress ||
      AvailablePageCount() != before) {
    return false;
  }
  return true;
}

bool RunCoreRuntimeSmokeTest() {
  const char source[] = "ab\0cd";
  char buffer[16];
  for (uint32_t index = 0; index < sizeof(buffer); ++index) buffer[index] = 'x';
  if (memcpy(buffer, source, sizeof(source)) != buffer ||
      buffer[0] != 'a' || buffer[2] != '\0' || buffer[4] != 'd') {
    return false;
  }
  if (memset(buffer, 'z', 4) != buffer || buffer[3] != 'z' ||
      buffer[4] != 'd') {
    return false;
  }
  char overlap[8] = "abcdefg";
  if (memmove(overlap + 2, overlap, 5) != overlap + 2 ||
      memcmp(overlap, "ababcde", 8) != 0) {
    return false;
  }
  if (memcmp("abc", "abd", 3) >= 0 || memchr("hello", 'l', 5) == nullptr ||
      memchr("hello", 'x', 5) != nullptr) {
    return false;
  }
  if (strlen("hello") != 5 || strnlen("hello", 3) != 3 ||
      strcmp("abc", "abd") >= 0 || strncmp("abc", "abd", 2) != 0) {
    return false;
  }
  char text[16];
  if (strcpy(text, "hi") != text || strcmp(text, "hi") != 0) return false;
  if (strncpy(text, "abc", 4) != text || text[3] != '\0') return false;
  if (strcat(text, "de") != text || strcmp(text, "abcde") != 0) return false;
  if (strncat(text, "fg", 1) != text || strcmp(text, "abcdef") != 0)
    return false;
  if (strchr(text, 'c') != text + 2 || strrchr(text, 'z') != nullptr ||
      strstr(text, "cd") != text + 2 || strstr(text, "zz") != nullptr) {
    return false;
  }
  return true;
}

bool RunKernelAllocatorSmokeTest() {
  core::Allocator& allocator = KernelAllocator();
  const uint64_t initial_free = allocator.FreeBytes();
  if (initial_free == 0) return false;

  // Medium requests use KiB chunks and restore free space when freed.
  void* medium = KernelAllocate(10 * core::kKiB);
  if (medium == nullptr || allocator.FreeBytes() != initial_free - 10 * core::kKiB)
    return false;
  static_cast<uint8_t*>(medium)[10 * core::kKiB - 1] = 0x5A;
  if (KernelFree(medium, 10 * core::kKiB) != core::AllocatorStatus::kOk ||
      allocator.FreeBytes() != initial_free) {
    return false;
  }
  void* boundary = KernelAllocate(core::kKiBAllocationLimit - 1);
  if (boundary == nullptr ||
      KernelFree(boundary, core::kKiBAllocationLimit - 1) !=
          core::AllocatorStatus::kOk ||
      allocator.FreeBytes() != initial_free) {
    return false;
  }

  // Large requests use MiB chunks.
  void* large = KernelAllocate(core::kMiB);
  if (large == nullptr ||
      allocator.FreeBytes() != initial_free - core::kMiB) {
    return false;
  }
  static_cast<uint8_t*>(large)[core::kMiB - 1] = 0xA5;
  if (KernelFree(large, core::kMiB) != core::AllocatorStatus::kOk ||
      allocator.FreeBytes() != initial_free ||
      KernelAllocate(100 * core::kMiB) != nullptr) {
    return false;
  }

  // Small requests use the ledger without rounding to chunk sizes.
  void* small = KernelAllocate(100);
  void* second = KernelAllocate(200);
  if (small == nullptr || second == nullptr) return false;
  memset(small, 0x11, 100);
  memset(second, 0x22, 200);
  if (KernelFree(small, 100) != core::AllocatorStatus::kOk ||
      KernelFree(small, 100) != core::AllocatorStatus::kInvalidPointer ||
      KernelFree(second, 200) != core::AllocatorStatus::kOk) {
    return false;
  }
  void* blocks[8];
  for (uint32_t index = 0; index < 8; ++index) {
    blocks[index] = KernelAllocate(800);
    if (blocks[index] == nullptr) return false;
  }
  if (allocator.DefragmentationCount() == 0) return false;
  for (uint32_t index = 0; index < 8; ++index) {
    if (KernelFree(blocks[index], 800) != core::AllocatorStatus::kOk)
      return false;
  }
  return true;
}

bool RunMessageSmokeTest() {
  EndpointTable endpoints;
  endpoints.Initialize(KernelMessageMemory());
  EndpointId endpoint = 0;
  if (endpoints.Create(1, true, &endpoint) != MessageStatus::kOk) return false;
  const uint8_t payload[] = {0x10, 0x20, 0x30};
  if (endpoints.Send(endpoint, 2, payload, sizeof(payload)) !=
      MessageStatus::kOk) {
    return false;
  }
  bool ready = false;
  if (endpoints.Poll(endpoint, &ready) != MessageStatus::kOk || !ready)
    return false;
  uint8_t buffer[8]{};
  uint32_t length = 0;
  ObjectId sender = 0;
  if (endpoints.Receive(endpoint, 2, buffer, sizeof(buffer), &length,
                        &sender) != MessageStatus::kPermissionDenied ||
      endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                        &sender) != MessageStatus::kOk ||
      length != sizeof(payload) || sender != 2 ||
      buffer[1] != payload[1]) {
    return false;
  }
  if (endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                        &sender) != MessageStatus::kQueueEmpty) {
    return false;
  }
  if (endpoints.Wait(endpoint, 1, &ready) != MessageStatus::kOk || ready)
    return false;
  WakeList wakes;
  if (endpoints.Send(endpoint, 2, payload, sizeof(payload), &wakes) !=
          MessageStatus::kOk ||
      wakes.Count() != 1 || wakes.At(0).process != 1 ||
      wakes.At(0).status != MessageStatus::kOk) {
    return false;
  }
  endpoints.Shutdown();
  return true;
}

void* AllocateSerializationMemory(void*, uint64_t size, uint64_t alignment) {
  void* memory = KernelAllocate(size);
  if (memory == nullptr) return nullptr;
  if (reinterpret_cast<uintptr_t>(memory) % alignment == 0) return memory;
  (void)KernelFree(memory, size);
  return nullptr;
}

void ReleaseSerializationMemory(void*, void* memory, uint64_t size,
                                uint64_t) {
  (void)KernelFree(memory, size);
}

bool RunSerializationSmokeTest() {
  constexpr uint32_t kLargeBytes = 8192;
  const ValueAllocator allocator{nullptr, AllocateSerializationMemory,
                                 ReleaseSerializationMemory};
  auto* source = static_cast<uint8_t*>(KernelAllocate(kLargeBytes));
  if (source == nullptr) return false;
  for (uint32_t index = 0; index < kLargeBytes; ++index)
    source[index] = static_cast<uint8_t>(index * 19);

  Value children[2]{};
  children[0].type = ValueType::kInteger;
  children[0].integer = -123456789;
  children[1].type = ValueType::kBytes;
  children[1].length = kLargeBytes;
  children[1].bytes = source;
  Value list{};
  list.type = ValueType::kList;
  list.elements = children;
  list.element_count = 2;

  SerializedValue encoded{};
  if (SerializeValue(list, allocator, &encoded) != SerializationStatus::kOk ||
      encoded.length <= kLargeBytes) {
    (void)KernelFree(source, kLargeBytes);
    ReleaseSerializedValue(allocator, &encoded);
    return false;
  }
  ValueDocument decoded{};
  const bool valid =
      DeserializeValue(encoded.data, encoded.length, allocator, &decoded) ==
          SerializationStatus::kOk &&
      decoded.root.type == ValueType::kList &&
      decoded.root.element_count == 2 &&
      decoded.root.elements[0].integer == children[0].integer &&
      decoded.root.elements[1].type == ValueType::kBytes &&
      decoded.root.elements[1].length == kLargeBytes &&
      decoded.root.elements[1].bytes[kLargeBytes - 1] ==
          source[kLargeBytes - 1];
  ValueDocument malformed_output{};
  const bool malformed =
      DeserializeValue(encoded.data, encoded.length - 1, allocator,
                       &malformed_output) == SerializationStatus::kMalformed;
  ReleaseSerializedValue(allocator, &encoded);
  (void)KernelFree(source, kLargeBytes);
  const bool owned = valid && decoded.root.elements[1].bytes[0] == 0;
  ReleaseValueDocument(allocator, &decoded);
  return malformed && owned;
}

bool RunServiceSmokeTest() {
  ServiceRegistry services;
  services.Initialize();
  ServiceId service = 0;
  if (services.Register("folder", 2, 3, &service) != ServiceStatus::kOk ||
      services.Register("folder", 4, 5, &service) !=
          ServiceStatus::kAlreadyRegistered) {
    return false;
  }
  ServiceId looked_up = 0;
  ObjectId owner = 0;
  EndpointId endpoint = 0;
  if (services.Lookup("folder", &looked_up) != ServiceStatus::kOk ||
      looked_up != service ||
      services.Get(service, 4, &owner, &endpoint) !=
          ServiceStatus::kPermissionDenied ||
      services.Get(service, 2, &owner, &endpoint) != ServiceStatus::kOk ||
      owner != 2 || endpoint != 3 ||
      services.Unregister(service, 4) != ServiceStatus::kPermissionDenied ||
      services.Unregister(service, 2) != ServiceStatus::kOk ||
      services.Lookup("folder", &looked_up) != ServiceStatus::kNotFound) {
    return false;
  }

  FolderTree folders;
  folders.Initialize();
  FolderId system = 0;
  FolderId child = 0;
  if (folders.Create(folders.Root(), "system", &system) != ServiceStatus::kOk ||
      folders.Create(system, "services", &child) != ServiceStatus::kOk ||
      folders.Lookup(folders.Root(), "system", &looked_up) !=
          ServiceStatus::kOk ||
      looked_up != system ||
      folders.Create(folders.Root(), "system", &child) !=
          ServiceStatus::kAlreadyRegistered ||
      folders.Lookup(system, "missing", &child) != ServiceStatus::kNotFound) {
    return false;
  }
  MountTable mounts;
  mounts.Initialize();
  ServiceId mounted = 0;
  if (mounts.Mount(system, service, nullptr, 0, nullptr,
                   kFilesystemProtocolVersion1) != ServiceStatus::kOk ||
      mounts.Mount(system, service, nullptr, 0, nullptr,
                   kFilesystemProtocolVersion1) !=
          ServiceStatus::kAlreadyMounted ||
      mounts.GetMount(system, &mounted) != ServiceStatus::kOk ||
      mounted != service || mounts.Unmount(system) != ServiceStatus::kOk ||
      mounts.GetMount(system, &mounted) != ServiceStatus::kNotFound ||
      mounts.Mount(99, service, nullptr, 0, nullptr,
                   kFilesystemProtocolVersion1) !=
          ServiceStatus::kInvalidMount) {
    return false;
  }
  uint8_t wire[kMaximumFolderMessageSize]{};
  uint32_t wire_length = 0;
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request_id = 1;
  request.request = FolderRequest::kCreate;
  request.folder = folders.Root();
  request.name_length = 6;
  request.reply_endpoint = 0;
  const char protocol_name[] = "config";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = protocol_name[index];
  if (EncodeFolderRequest(request, wire, sizeof(wire), &wire_length) !=
          FolderProtocolStatus::kOk ||
      DecodeFolderRequest(wire, wire_length, &request) !=
          FolderProtocolStatus::kOk ||
      folders.Create(folders.Root(), request.name, &child) !=
          ServiceStatus::kOk) {
    return false;
  }
  FolderReplyMessage reply{};
  reply.version = kFolderProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = ServiceStatus::kOk;
  reply.folder = child;
  FolderReplyMessage decoded_reply{};
  if (EncodeFolderReply(reply, wire, sizeof(wire), &wire_length) !=
          FolderProtocolStatus::kOk ||
      DecodeFolderReply(wire, wire_length, &decoded_reply) !=
          FolderProtocolStatus::kOk ||
      decoded_reply.version != kFolderProtocolVersion ||
      decoded_reply.request_id != request.request_id ||
      decoded_reply.status != ServiceStatus::kOk ||
      decoded_reply.folder != child ||
      DecodeFolderRequest(wire, 2, &request) !=
          FolderProtocolStatus::kMalformed) {
    return false;
  }
  return true;
}

bool RunFolderServiceSmokeTest() {
  VirtualFileSystem filesystem;
  filesystem.Initialize();
  FolderService service;
  service.Initialize(&filesystem);
  uint8_t request_wire[kMaximumFolderMessageSize]{};
  uint8_t reply_wire[kMaximumFolderMessageSize]{};
  uint32_t request_length = 0;
  uint32_t reply_length = 0;
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request_id = 11;
  request.request = FolderRequest::kCreate;
  request.folder = filesystem.Root();
  request.reply_endpoint = 0;
  request.name_length = 6;
  const char name[] = "system";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = name[index];
  if (EncodeFolderRequest(request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      service.Handle(request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FolderProtocolStatus::kOk) {
    return false;
  }
  FolderReplyMessage reply{};
  if (DecodeFolderReply(reply_wire, reply_length, &reply) !=
          FolderProtocolStatus::kOk ||
      reply.version != kFolderProtocolVersion ||
      reply.request_id != request.request_id ||
      reply.status != ServiceStatus::kOk) {
    return false;
  }
  const FolderId created = reply.folder;
  request.request = FolderRequest::kLookup;
  request.folder = filesystem.Root();
  if (EncodeFolderRequest(request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      service.Handle(request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FolderProtocolStatus::kOk ||
      DecodeFolderReply(reply_wire, reply_length, &reply) !=
          FolderProtocolStatus::kOk ||
      reply.status != ServiceStatus::kOk || reply.folder != created) {
    return false;
  }
  request.request = FolderRequest::kMount;
  request.folder = reply.folder;
  request.service = 4;
  request.name_length = 0;
  if (EncodeFolderRequest(request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      service.Handle(request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FolderProtocolStatus::kOk ||
      filesystem.MountedService("/system", &request.service) !=
          ServiceStatus::kOk ||
      request.service != 4) {
    return false;
  }

  // Endpoint-dispatch path: request is queued and service sends a reply.
  EndpointTable endpoints;
  endpoints.Initialize(KernelMessageMemory());
  EndpointId service_endpoint = 0;
  EndpointId reply_endpoint = 0;
  if (endpoints.Create(1, true, &service_endpoint) != MessageStatus::kOk ||
      endpoints.Create(7, true, &reply_endpoint) != MessageStatus::kOk) {
    return false;
  }
  FolderRequestMessage dispatch_request{};
  dispatch_request.version = kFolderProtocolVersion;
  dispatch_request.request_id = 22;
  dispatch_request.request = FolderRequest::kLookup;
  dispatch_request.folder = filesystem.Root();
  dispatch_request.reply_endpoint = reply_endpoint;
  dispatch_request.name_length = 6;
  for (uint32_t index = 0; index < dispatch_request.name_length; ++index)
    dispatch_request.name[index] = name[index];
  if (EncodeFolderRequest(dispatch_request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      endpoints.Send(service_endpoint, 7, request_wire, request_length) !=
          MessageStatus::kOk ||
      service.Dispatch(&endpoints, service_endpoint, 1) !=
          FolderProtocolStatus::kOk) {
    return false;
  }
  uint8_t dispatch_reply[kMaximumFolderMessageSize]{};
  uint32_t dispatch_reply_length = 0;
  FolderReplyMessage decoded_dispatch_reply{};
  if (endpoints.Receive(reply_endpoint, 7, dispatch_reply,
                        sizeof(dispatch_reply), &dispatch_reply_length,
                        nullptr) != MessageStatus::kOk ||
      DecodeFolderReply(dispatch_reply, dispatch_reply_length,
                        &decoded_dispatch_reply) != FolderProtocolStatus::kOk ||
      decoded_dispatch_reply.request_id != dispatch_request.request_id ||
      decoded_dispatch_reply.status != ServiceStatus::kOk ||
      decoded_dispatch_reply.folder != created) {
    return false;
  }
  return true;
}

bool RunFileServiceSmokeTest() {
  VirtualFileSystem filesystem;
  filesystem.Initialize();
  FolderId erofs = 0;
  if (filesystem.CreateFolder(filesystem.Root(), "erofs", &erofs) !=
          ServiceStatus::kOk ||
      filesystem.MountErofs(erofs, BootErofsImageData(),
                            BootErofsImageSize(), 5) != ServiceStatus::kOk) {
    return false;
  }
  FolderId etc = 0;
  if (filesystem.LookupFolder("/erofs/etc", &etc) != ServiceStatus::kOk)
    return false;
  FileService service;
  service.Initialize(&filesystem, 5);
  uint8_t request_wire[kMaximumFileMessageSize]{};
  uint8_t reply_wire[kMaximumFileMessageSize]{};
  uint32_t request_length = 0;
  uint32_t reply_length = 0;
  FileRequestMessage request{};
  request.version = kFileProtocolVersion;
  request.request_id = 31;
  request.request = FileRequest::kCreate;
  request.object = etc;
  const char create_name[] = "new.txt";
  request.payload_length = 7;
  for (uint32_t index = 0; index < request.payload_length; ++index)
    request.payload[index] = static_cast<uint8_t>(create_name[index]);
  if (EncodeFileRequest(request, request_wire, sizeof(request_wire),
                        &request_length) != FileProtocolStatus::kOk ||
      service.Handle(31, request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FileProtocolStatus::kOk) {
    return false;
  }
  FileReplyMessage reply{};
  if (DecodeFileReply(reply_wire, reply_length, &reply) !=
          FileProtocolStatus::kOk ||
      reply.version != kFileProtocolVersion ||
      reply.request_id != request.request_id ||
      reply.status != FileStatus::kReadOnly) {
    return false;
  }

  request = FileRequestMessage{};
  request.version = kFileProtocolVersion;
  request.request_id = 32;
  request.request = FileRequest::kLookup;
  request.object = etc;
  const char name[] = "boot.conf";
  request.payload_length = 9;
  for (uint32_t index = 0; index < request.payload_length; ++index)
    request.payload[index] = static_cast<uint8_t>(name[index]);
  if (EncodeFileRequest(request, request_wire, sizeof(request_wire),
                        &request_length) != FileProtocolStatus::kOk ||
      service.Handle(31, request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FileProtocolStatus::kOk ||
      DecodeFileReply(reply_wire, reply_length, &reply) !=
          FileProtocolStatus::kOk ||
      reply.request_id != request.request_id ||
      reply.status != FileStatus::kOk || reply.file == 0 ||
      reply.total_length != 10) {
    return false;
  }
  const FileId file = reply.file;

  request = FileRequestMessage{};
  request.version = kFileProtocolVersion;
  request.request_id = 33;
  request.request = FileRequest::kWrite;
  request.object = file;
  request.payload_length = 1;
  request.payload[0] = 'x';
  if (EncodeFileRequest(request, request_wire, sizeof(request_wire),
                        &request_length) != FileProtocolStatus::kOk ||
      service.Handle(31, request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FileProtocolStatus::kOk ||
      DecodeFileReply(reply_wire, reply_length, &reply) !=
          FileProtocolStatus::kOk ||
      reply.request_id != request.request_id ||
      reply.status != FileStatus::kReadOnly || reply.offset != 0) {
    return false;
  }

  request = FileRequestMessage{};
  request.version = kFileProtocolVersion;
  request.request_id = 34;
  request.request = FileRequest::kRead;
  request.object = file;
  if (EncodeFileRequest(request, request_wire, sizeof(request_wire),
                        &request_length) != FileProtocolStatus::kOk ||
      service.Handle(32, request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FileProtocolStatus::kOk ||
      DecodeFileReply(reply_wire, reply_length, &reply) !=
          FileProtocolStatus::kOk ||
      reply.request_id != request.request_id ||
      reply.status != FileStatus::kOk || reply.offset != 0 ||
      reply.total_length != 10 || reply.content_length != 10 ||
      reply.content[0] != 'v' || reply.content[9] != '\n' ||
      DecodeFileRequest(request_wire, 2, &request) !=
          FileProtocolStatus::kMalformed) {
    return false;
  }
  // A chunk read at offset 2 returns the rest of the content.
  request = FileRequestMessage{};
  request.version = kFileProtocolVersion;
  request.request_id = 35;
  request.request = FileRequest::kRead;
  request.object = file;
  request.offset = 2;
  if (EncodeFileRequest(request, request_wire, sizeof(request_wire),
                        &request_length) != FileProtocolStatus::kOk ||
      service.Handle(32, request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FileProtocolStatus::kOk ||
      DecodeFileReply(reply_wire, reply_length, &reply) !=
          FileProtocolStatus::kOk ||
      reply.status != FileStatus::kOk || reply.offset != 2 ||
      reply.total_length != 10 || reply.content_length != 8 ||
      reply.content[0] != 'r' || reply.content[7] != '\n') {
    return false;
  }
  return true;
}

bool RunCompatibilityFileSystemSmokeTest() {
  ByteStringFileSystem filesystem;
  filesystem.Initialize();
  CompatibilityFileId file = 0;
  if (filesystem.Attach("legacy.bin", 11, &file) != CompatibilityStatus::kOk ||
      filesystem.Attach("legacy.bin", 11, &file) !=
          CompatibilityStatus::kAlreadyExists ||
      filesystem.Lookup("legacy.bin", &file) != CompatibilityStatus::kOk) {
    return false;
  }
  const uint8_t content[] = {0x00, 0xFF, 0x42};
  if (filesystem.Write(file, 12, content, sizeof(content)) !=
          CompatibilityStatus::kPermissionDenied ||
      filesystem.Write(file, 11, content, sizeof(content)) !=
          CompatibilityStatus::kOk) {
    return false;
  }
  uint8_t output[sizeof(content)]{};
  uint32_t length = 0;
  return filesystem.Size(file, &length) == CompatibilityStatus::kOk &&
         length == sizeof(content) &&
         filesystem.Read(file, 12, output, sizeof(output), &length) ==
             CompatibilityStatus::kOk &&
         length == sizeof(content) && output[1] == 0xFF &&
         filesystem.Read(file, 12, output, 2, &length) ==
             CompatibilityStatus::kBufferTooSmall;
}

bool RunVfsSmokeTest() {
  VirtualFileSystem vfs;
  vfs.Initialize();
  FolderId system = 0;
  FolderId services = 0;
  FolderId erofs = 0;
  if (vfs.CreateFolder(vfs.Root(), "system", &system) != ServiceStatus::kOk ||
      vfs.CreateFolder(system, "services", &services) != ServiceStatus::kOk ||
      vfs.CreateFolder(vfs.Root(), "erofs", &erofs) != ServiceStatus::kOk ||
      vfs.MountErofs(erofs, BootErofsImageData(), BootErofsImageSize(), 2) !=
          ServiceStatus::kOk ||
      vfs.Mount("/system", 1) != ServiceStatus::kOk) {
    return false;
  }
  FolderId resolved = 0;
  ServiceId mounted = 0;
  if (vfs.ResolvePath(vfs.Root(), "/erofs/./etc/", &resolved, &mounted) !=
          ServiceStatus::kOk ||
      mounted != 2 ||
      vfs.ResolvePath(resolved, "../", &resolved, &mounted) !=
          ServiceStatus::kOk ||
      resolved != erofs || mounted != 2 ||
      vfs.ResolvePath(vfs.Root(), "/system//services", &resolved, &mounted) !=
          ServiceStatus::kOk ||
      resolved != services || mounted != 1) {
    return false;
  }
  FileId file = 0;
  if (vfs.LookupFile("/erofs/etc", "boot.conf", &file) !=
      FileStatus::kOk) {
    return false;
  }
  const uint8_t content[] = {'x'};
  uint8_t output[16]{};
  uint32_t length = 0;
  if (vfs.ReadFile(file, 21, 0, output, sizeof(output), &length) !=
          FileStatus::kOk ||
      length != 10 || output[0] != 'v' || output[9] != '\n') {
    return false;
  }
  return vfs.CreateFile("/erofs/etc", "new.txt", 21, &file) ==
             FileStatus::kReadOnly &&
         vfs.WriteFile(file, 21, 0, content, sizeof(content)) ==
             FileStatus::kReadOnly &&
         vfs.LookupFile("/erofs/etc", "missing", &file) ==
             FileStatus::kNotFound;
}

bool LoadBootErofsFile(const char* path, uint8_t** bytes,
                       uint32_t* byte_count) {
  if (path == nullptr || bytes == nullptr || byte_count == nullptr)
    return false;
  *bytes = nullptr;
  *byte_count = 0;
  ErofsImage image;
  if (image.Initialize(BootErofsImageData(), BootErofsImageSize()) !=
      ErofsStatus::kOk) {
    return false;
  }
  ErofsFile file{};
  if (image.Lookup(path, &file) != ErofsStatus::kOk || file.size == 0 ||
      file.size > UINT32_MAX) {
    return false;
  }
  auto* allocation = static_cast<uint8_t*>(KernelAllocate(file.size));
  if (allocation == nullptr) return false;
  uint32_t read_bytes = 0;
  if (image.Read(file, 0, allocation, static_cast<uint32_t>(file.size),
                 &read_bytes) != ErofsStatus::kOk ||
      read_bytes != file.size) {
    (void)KernelFree(allocation, file.size);
    return false;
  }
  *bytes = allocation;
  *byte_count = read_bytes;
  return true;
}

void FreeBootErofsFile(uint8_t* bytes, uint32_t byte_count) {
  if (bytes != nullptr && byte_count != 0)
    (void)KernelFree(bytes, byte_count);
}

bool RunErofsBootImageSmokeTest() {
  ErofsImage image;
  if (image.Initialize(BootErofsImageData(), BootErofsImageSize()) !=
      ErofsStatus::kOk) {
    return false;
  }
  ErofsFile file{};
  if (image.Lookup("etc/boot.conf", &file) != ErofsStatus::kOk)
    return false;
  const char expected[] = "version 1\n";
  const uint32_t expected_length = sizeof(expected) - 1;
  if (file.size != expected_length) return false;
  uint8_t output[sizeof(expected)]{};
  uint32_t length = 0;
  if (image.Read(file, 0, output, sizeof(output), &length) !=
          ErofsStatus::kOk ||
      length != expected_length) {
    return false;
  }
  for (uint32_t index = 0; index < expected_length; ++index) {
    if (output[index] != static_cast<uint8_t>(expected[index]))
      return false;
  }
  ErofsFile missing{};
  if (image.Lookup("missing", &missing) != ErofsStatus::kNotFound)
    return false;

  uint8_t* module_image = nullptr;
  uint32_t module_image_size = 0;
  if (!LoadBootErofsFile("boot/abi_smoke.elf", &module_image,
                         &module_image_size)) {
    return false;
  }

  const uint64_t address_space = AllocateAddressSpace();
  if (address_space == 0) {
    FreeBootErofsFile(module_image, module_image_size);
    return false;
  }
  g_module_memory_target.Initialize(
      address_space,
      ModuleMemoryOperations{
          nullptr,
          [](void*) { return AllocatePage(); },
          [](void*, uint64_t root, uint64_t virtual_address,
             uint64_t physical_address, uint64_t flags) {
            return MapPageInAddressSpace(root, virtual_address,
                                         physical_address, flags) ==
                   MemoryStatus::kOk;
          },
          [](void*, uint64_t root, uint64_t virtual_address) {
            return UnmapPageInAddressSpace(root, virtual_address) ==
                   MemoryStatus::kOk;
          },
          [](void*, uint64_t physical_address) {
            return FreePage(physical_address) == MemoryStatus::kOk;
          },
          [](void*, uint64_t physical_address) {
            return reinterpret_cast<uint8_t*>(physical_address);
          }});
  LoadedElf loaded{};
  const ElfLoadStatus load_status = LoadElf64Module(
      module_image, module_image_size,
      g_module_memory_target.Target(), &loaded);
  FreeBootErofsFile(module_image, module_image_size);
  uint64_t physical_address = 0;
  uint64_t page_flags = 0;
  const bool mapped =
      load_status == ElfLoadStatus::kOk &&
      TranslatePageInAddressSpace(address_space, loaded.entry_point,
                                  &physical_address, &page_flags) &&
      (page_flags & kPageUser) != 0 && (page_flags & kPageWritable) == 0;
  const bool destroyed =
      DestroyAddressSpace(address_space) == MemoryStatus::kOk;
  if (mapped && destroyed)
    WriteSerialLine("OOOS: EROFS module ELF load smoke test passed");
  if (!destroyed || !mapped) return false;

  uint8_t* discovery_image = nullptr;
  uint32_t discovery_image_size = 0;
  if (!LoadBootErofsFile("boot/discovery.elf", &discovery_image,
                         &discovery_image_size)) {
    return false;
  }

  const uint64_t discovery_address_space = AllocateAddressSpace();
  if (discovery_address_space == 0) {
    FreeBootErofsFile(discovery_image, discovery_image_size);
    return false;
  }
  g_module_memory_target.Initialize(
      discovery_address_space,
      ModuleMemoryOperations{
          nullptr,
          [](void*) { return AllocatePage(); },
          [](void*, uint64_t root, uint64_t virtual_address,
             uint64_t physical_address, uint64_t flags) {
            return MapPageInAddressSpace(root, virtual_address,
                                         physical_address, flags) ==
                   MemoryStatus::kOk;
          },
          [](void*, uint64_t root, uint64_t virtual_address) {
            return UnmapPageInAddressSpace(root, virtual_address) ==
                   MemoryStatus::kOk;
          },
          [](void*, uint64_t physical_address) {
            return FreePage(physical_address) == MemoryStatus::kOk;
          },
          [](void*, uint64_t physical_address) {
            return reinterpret_cast<uint8_t*>(physical_address);
          }});
  LoadedElf discovery_loaded{};
  const ElfLoadStatus discovery_status = LoadElf64Module(
      discovery_image, discovery_image_size,
      g_module_memory_target.Target(), &discovery_loaded);
  FreeBootErofsFile(discovery_image, discovery_image_size);
  uint64_t code_physical = 0;
  uint64_t code_flags = 0;
  uint64_t data_physical = 0;
  uint64_t data_flags = 0;
  const uint64_t discovery_writable_address =
      discovery_loaded.maximum_address - 1;
  const bool discovery_mapped =
      discovery_status == ElfLoadStatus::kOk &&
      TranslatePageInAddressSpace(discovery_address_space,
                                  discovery_loaded.entry_point,
                                  &code_physical, &code_flags) &&
      (code_flags & kPageUser) != 0 && (code_flags & kPageWritable) == 0 &&
      TranslatePageInAddressSpace(discovery_address_space,
                                  discovery_writable_address, &data_physical,
                                  &data_flags) &&
      (data_flags & kPageUser) != 0 && (data_flags & kPageWritable) != 0;
  const bool discovery_destroyed =
      DestroyAddressSpace(discovery_address_space) == MemoryStatus::kOk;
  if (discovery_mapped && discovery_destroyed)
    WriteSerialLine("OOOS: EROFS discovery module ELF load smoke test passed");
  return discovery_mapped && discovery_destroyed;
}

bool RunBootInfoSmokeTest() {
  MultibootInfo valid_info{};
  valid_info.flags = kMultibootFlagMemoryInfo;
  valid_info.memory_upper_kib = 64 * 1024;

  if (ValidateBootInfoData(0, &valid_info) !=
      BootValidationStatus::kInvalidMagic) {
    return false;
  }
  if (ValidateBootInfoData(kMultibootBootloaderMagic, nullptr) !=
      BootValidationStatus::kMissingInfo) {
    return false;
  }

  MultibootInfo missing_memory_flag = valid_info;
  missing_memory_flag.flags = 0;
  if (ValidateBootInfoData(kMultibootBootloaderMagic, &missing_memory_flag) !=
      BootValidationStatus::kMissingMemoryInfo) {
    return false;
  }

  MultibootInfo malformed_memory = valid_info;
  malformed_memory.memory_upper_kib = 0;
  if (ValidateBootInfoData(kMultibootBootloaderMagic, &malformed_memory) !=
      BootValidationStatus::kMissingMemoryInfo) {
    return false;
  }

  return ValidateBootInfoData(kMultibootBootloaderMagic, &valid_info) ==
         BootValidationStatus::kOk;
}

bool RunBootServiceSmokeTest() {
  BootServiceManager manager;
  manager.Initialize();
  manager.SetErofsImage(BootErofsImageData(), BootErofsImageSize());
  if (manager.Start(0, 10, 11) != ServiceStatus::kPermissionDenied ||
      manager.Start(1, 10, 11) != ServiceStatus::kOk) {
    return false;
  }
  ServiceId folder_service = 0;
  ServiceId filesystem_service = 0;
  ServiceId mounted = 0;
  FolderId resolved = 0;
  return manager.LookupService("folder", &folder_service) == ServiceStatus::kOk &&
         manager.LookupService("file", &filesystem_service) ==
             ServiceStatus::kOk &&
         manager.LookupMount("/system", &mounted) == ServiceStatus::kOk &&
         mounted == folder_service &&
         manager.LookupMount("/erofs", &mounted) == ServiceStatus::kOk &&
         mounted == filesystem_service &&
         manager.ResolvePath(manager.FileSystem().Root(),
                             "/erofs/./etc/", &resolved, &mounted) ==
             ServiceStatus::kOk &&
         mounted == filesystem_service &&
         manager.LookupMount("/missing", &mounted) == ServiceStatus::kNotFound;
}

uint64_t ReadServiceClock(void* context) {
  (void)context;
  return TimerMilliseconds();
}

uint32_t g_service_log_count = 0;
char g_service_log_line[64]{};

void CaptureServiceLog(void* context, const char* line) {
  (void)context;
  if (line == nullptr) return;
  ++g_service_log_count;
  uint32_t index = 0;
  for (; index < 63 && line[index] != '\0'; ++index)
    g_service_log_line[index] = line[index];
  g_service_log_line[index] = '\0';
}

bool RunServiceProcessSmokeTest() {
  ProcessTable processes;
  processes.Initialize();
  EndpointTable endpoints;
  endpoints.Initialize(KernelMessageMemory());
  ServiceProcessManager lifecycle;
  lifecycle.Initialize(ServiceClock{nullptr, ReadServiceClock});
  BootServiceManager manager;
  manager.Initialize();
  manager.SetErofsImage(BootErofsImageData(), BootErofsImageSize());
  g_service_log_count = 0;
  g_service_log_line[0] = '\0';
  manager.SetLogSink(ServiceLogSink{nullptr, CaptureServiceLog});

  ProcessId folder_process = 0;
  ProcessId filesystem_process = 0;
  if (manager.StartProcesses(&processes, &endpoints, &lifecycle,
                             &folder_process, &filesystem_process) !=
      ServiceStatus::kOk) {
    return false;
  }
  ProcessInfo folder_info{};
  ProcessInfo filesystem_info{};
  if (!processes.Get(folder_process, &folder_info) ||
      !processes.Get(filesystem_process, &filesystem_info) ||
      folder_info.privilege != Privilege::kKernel ||
      filesystem_info.privilege != Privilege::kKernel) {
    return false;
  }

  ServiceProcessInfo folder_lifecycle{};
  ServiceProcessInfo filesystem_lifecycle{};
  if (!lifecycle.Get(manager.FolderServiceProcess(), &folder_lifecycle) ||
      !lifecycle.Get(manager.FilesystemServiceProcess(),
                     &filesystem_lifecycle) ||
      folder_lifecycle.state != ServiceProcessState::kRunning ||
      filesystem_lifecycle.state != ServiceProcessState::kRunning ||
      !folder_lifecycle.ensure_alive || !filesystem_lifecycle.ensure_alive) {
    return false;
  }

  // Each service process owns a public listening endpoint.
  EndpointId folder_endpoint = 0;
  EndpointId filesystem_endpoint = 0;
  bool folder_public = false;
  bool filesystem_public = false;
  if (manager.ServiceEndpoint("folder", &folder_endpoint) !=
          ServiceStatus::kOk ||
      manager.ServiceEndpoint("file", &filesystem_endpoint) !=
          ServiceStatus::kOk ||
      endpoints.Access(folder_endpoint, &folder_public) !=
          MessageStatus::kOk ||
      endpoints.Access(filesystem_endpoint, &filesystem_public) !=
          MessageStatus::kOk ||
      !folder_public || !filesystem_public) {
    return false;
  }

  // A request travels through the message endpoint and is handled by one
  // service process step.
  const ObjectId client = 42;
  EndpointId reply_endpoint = 0;
  if (endpoints.Create(client, true, &reply_endpoint) != MessageStatus::kOk)
    return false;
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request_id = 5;
  request.request = FolderRequest::kLookup;
  request.folder = manager.FileSystem().Root();
  request.reply_endpoint = reply_endpoint;
  request.name_length = 6;
  const char name[] = "system";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = name[index];
  uint8_t request_wire[kMaximumFolderMessageSize]{};
  uint32_t request_length = 0;
  if (EncodeFolderRequest(request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      endpoints.Send(folder_endpoint, client, request_wire, request_length) !=
          MessageStatus::kOk ||
      lifecycle.Step(manager.FolderServiceProcess()) !=
          ServiceProcessStatus::kOk) {
    return false;
  }
  uint8_t reply_wire[kMaximumFolderMessageSize]{};
  uint32_t reply_length = 0;
  FolderReplyMessage reply{};
  if (endpoints.Receive(reply_endpoint, client, reply_wire,
                        sizeof(reply_wire), &reply_length, nullptr) !=
          MessageStatus::kOk ||
      DecodeFolderReply(reply_wire, reply_length, &reply) !=
          FolderProtocolStatus::kOk ||
      reply.request_id != request.request_id ||
      reply.status != ServiceStatus::kOk) {
    return false;
  }

  // A failed ensure_alive service tears down its endpoint, registry name, and
  // mounts, logs one bounded line, and restarts after the backoff delay.
  const uint64_t clock_before_failure = TimerMilliseconds();
  ServiceId failed_service = 0;
  EndpointId failed_endpoint = 0;
  if (lifecycle.ReportFailure(manager.FolderServiceProcess()) !=
          ServiceProcessStatus::kOk ||
      !lifecycle.Get(manager.FolderServiceProcess(), &folder_lifecycle) ||
      folder_lifecycle.state != ServiceProcessState::kFailed ||
      manager.ServiceEndpoint("folder", &failed_endpoint) !=
          ServiceStatus::kNotFound ||
      manager.LookupService("folder", &failed_service) !=
          ServiceStatus::kNotFound ||
      manager.LookupMount("/system", &failed_service) !=
          ServiceStatus::kInvalidMount ||
      g_service_log_count != 1 ||
      strcmp(g_service_log_line, "service folder failed") != 0 ||
      lifecycle.Poll() != 0) {
    return false;
  }
  for (uint32_t tick = 0; tick < kInitialRestartDelayMs / kTimerTickMilliseconds;
       ++tick) {
    TimerTick();
  }
  if (TimerMilliseconds() - clock_before_failure != kInitialRestartDelayMs ||
      lifecycle.Poll() != 1 ||
      !lifecycle.Get(manager.FolderServiceProcess(), &folder_lifecycle) ||
      folder_lifecycle.state != ServiceProcessState::kRunning ||
      manager.LookupService("folder", &failed_service) !=
          ServiceStatus::kOk ||
      manager.LookupMount("/system", &failed_service) !=
          ServiceStatus::kOk ||
      manager.ServiceEndpoint("folder", &failed_endpoint) !=
          ServiceStatus::kOk ||
      endpoints.Access(failed_endpoint, &folder_public) !=
          MessageStatus::kOk ||
      !folder_public) {
    return false;
  }

  endpoints.Shutdown();
  return true;
}

bool RunProcessSmokeTest() {
  ProcessTable processes;
  processes.Initialize();
  Scheduler scheduler;
  scheduler.Initialize(&processes);

  ProcessId kernel_process = 0;
  ProcessId first_user = 0;
  ProcessId second_user = 0;
  if (processes.Create(processes.RootProcess(), Privilege::kKernel,
                       &kernel_process) != ProcessStatus::kOk ||
      processes.Create(processes.RootProcess(), Privilege::kUser, &first_user) !=
          ProcessStatus::kOk ||
      processes.Create(processes.RootProcess(), Privilege::kUser,
                       &second_user) != ProcessStatus::kOk) {
    return false;
  }
  ProcessId invalid_kernel_process = 0;
  if (processes.Create(first_user, Privilege::kKernel,
                       &invalid_kernel_process) !=
      ProcessStatus::kPrivilegeViolation) {
    return false;
  }

  const ObjectRecord object{first_user, processes.RootProcess(), Privilege::kUser};
  const FieldPolicy public_field{FieldVisibility::kPublic, false};
  const FieldPolicy private_field{FieldVisibility::kPrivate, false};
  const FieldPolicy immutable_field{FieldVisibility::kPublic, true};
  if (!CanReadField(object, second_user, Privilege::kUser, public_field) ||
      CanReadField(object, second_user, Privilege::kUser, private_field) ||
      !CanReadField(object, processes.RootProcess(), Privilege::kKernel,
                    private_field) ||
      CanWriteField(object, second_user, false, private_field) ||
      !CanWriteField(object, first_user, false, private_field) ||
      CanWriteField(object, processes.RootProcess(), true, immutable_field)) {
    return false;
  }

  if (scheduler.Enqueue(first_user) != ProcessStatus::kOk ||
      scheduler.Enqueue(second_user) != ProcessStatus::kOk) {
    return false;
  }
  const ProcessId scheduled_first = scheduler.ScheduleNext();
  if (scheduled_first == 0 ||
      processes.SetState(scheduled_first, ProcessState::kRunnable) !=
          ProcessStatus::kOk) {
    return false;
  }
  const ProcessId scheduled_second = scheduler.ScheduleNext();
  if (scheduled_second == 0 || scheduled_second == scheduled_first)
    return false;

  // Exited process teardown releases the address space, mappings, and slot.
  const uint64_t pages_before = AvailablePageCount();
  ProcessId temporary = 0;
  ProcessInfo temporary_info{};
  if (processes.Create(processes.RootProcess(), Privilege::kUser,
                       &temporary) != ProcessStatus::kOk ||
      !processes.Get(temporary, &temporary_info)) {
    return false;
  }
  const uint64_t page = AllocatePage();
  if (page == 0 ||
      MapPageInAddressSpace(temporary_info.address_space_root,
                            0x8000000000ULL, page,
                            kPageWritable | kPageUser) != MemoryStatus::kOk ||
      processes.SetState(temporary, ProcessState::kBlocked) !=
          ProcessStatus::kOk ||
      processes.SetState(temporary, ProcessState::kRunning) !=
          ProcessStatus::kInvalidState ||
      processes.SetState(temporary, ProcessState::kRunnable) !=
          ProcessStatus::kOk ||
      scheduler.Exit(temporary) != ProcessStatus::kOk ||
      processes.SetState(temporary, ProcessState::kRunnable) !=
          ProcessStatus::kInvalidState ||
      processes.Destroy(temporary) != ProcessStatus::kOk ||
      processes.Get(temporary, &temporary_info) ||
      processes.Destroy(processes.RootProcess()) !=
          ProcessStatus::kPrivilegeViolation ||
      AvailablePageCount() != pages_before) {
    return false;
  }
  return true;
}

constexpr uint64_t kKernelThreadRflags = 0x202;

[[noreturn]] void KernelThreadReturned() {
  Panic("kernel service thread returned");
}

KernelContext InitialKernelContext(const ProcessInfo& info, uint64_t stack_top,
                                   void (*entry)(void*), void* argument) {
  KernelContext context{};
  context.rsp = stack_top - 8;
  context.rip = reinterpret_cast<uint64_t>(entry);
  context.rflags = kKernelThreadRflags;
  context.rdi = reinterpret_cast<uint64_t>(argument);
  context.cr3 = info.address_space_root;
  context.valid = true;
  context.stack_top = stack_top;
  return context;
}

constexpr uint32_t kMaximumPendingKernelStacks = 64;
uint64_t g_pending_kernel_stacks[kMaximumPendingKernelStacks]{};
uint32_t g_pending_kernel_stack_count = 0;

// Kernel service stacks are freed after a context switch away from them, so
// the exiting thread never frees the page it is still running on.
void FreePendingKernelStacks() {
  for (uint32_t index = 0; index < g_pending_kernel_stack_count; ++index) {
    (void)FreePage(g_pending_kernel_stacks[index]);
  }
  g_pending_kernel_stack_count = 0;
}

void QueueKernelStackFree(uint64_t stack_physical) {
  if (g_pending_kernel_stack_count == kMaximumPendingKernelStacks)
    Panic("kernel stack free queue overflow");
  g_pending_kernel_stacks[g_pending_kernel_stack_count++] = stack_physical;
}

[[noreturn]] void ExitKernelThreadCurrent() {
  const ProcessId current = g_current_process;
  ProcessInfo info{};
  KernelContext context{};
  if (current == 0 || !g_processes.Get(current, &info) ||
      info.privilege != Privilege::kKernel ||
      !g_processes.GetKernelContext(current, &context)) {
    Panic("kernel service exit missing process");
  }
  (void)g_boot_services.ProcessExited(current);
  __asm__ volatile("cli");
  const uint64_t stack_physical =
      context.stack_top >= kPageSize ? context.stack_top - kPageSize : 0;
  if (g_scheduler.Exit(current) != ProcessStatus::kOk)
    Panic("unable to exit kernel service process");
  const ProcessId next = g_scheduler.ScheduleNext();
  ProcessInfo next_info{};
  if (next == 0 || !g_processes.Get(next, &next_info))
    Panic("no runnable process after kernel service exit");
  // Switch away from the exiting address space before destroying it.
  ActivateAddressSpace(next_info.address_space_root);
  if (g_processes.Destroy(current) != ProcessStatus::kOk)
    Panic("unable to destroy kernel service process");
  if (stack_physical != 0) QueueKernelStackFree(stack_physical);
  g_current_process = next;
  if (next_info.privilege == Privilege::kKernel) {
    KernelContext next_context{};
    if (!g_processes.GetKernelContext(next, &next_context))
      Panic("kernel service process has no context");
    RestoreKernelContext(&next_context);
  }
  ProcessInfo::UserContext user_context{};
  if (!g_processes.GetUserContext(next, &user_context))
    Panic("user process has no context");
  EnterUserFromKernel(&user_context, next_info.address_space_root);
}

bool DestroyKernelServiceProcess(ProcessId process) {
  ProcessInfo info{};
  if (!g_processes.Get(process, &info) ||
      info.privilege != Privilege::kKernel) {
    return false;
  }
  KernelContext context{};
  const bool has_context = g_processes.GetKernelContext(process, &context);
  const uint64_t stack_physical =
      has_context && context.stack_top >= kPageSize
          ? context.stack_top - kPageSize
          : 0;
  if (g_scheduler.Exit(process) != ProcessStatus::kOk) return false;
  if (g_processes.Destroy(process) != ProcessStatus::kOk) return false;
  if (stack_physical != 0 &&
      FreePage(stack_physical) != MemoryStatus::kOk) {
    Panic("unable to free kernel service stack");
  }
  return true;
}

void KernelThreadRelease(void* context, ProcessId process) {
  (void)context;
  FreePendingKernelStacks();
  if (process == 0) return;
  ProcessInfo info{};
  if (!g_processes.Get(process, &info) ||
      info.privilege != Privilege::kKernel) {
    return;
  }
  if (process == g_current_process) ExitKernelThreadCurrent();
  if (!DestroyKernelServiceProcess(process))
    Panic("unable to release kernel service process");
}

bool EnsureKernelServiceThread(ProcessId process, void (*entry)(void*),
                               void* argument) {
  FreePendingKernelStacks();
  ProcessInfo info{};
  if (!g_processes.Get(process, &info) ||
      info.privilege != Privilege::kKernel) {
    return false;
  }
  const bool first_launch =
      info.state == ProcessState::kRunnable && !info.kernel_context.valid;
  if (!first_launch && info.state != ProcessState::kBlocked) return false;
  uint64_t stack_top = 0;
  if (first_launch) {
    // Use the physical page's shared kernel identity address so the stack is
    // mapped in every address space and CR3 switches stay safe.
    const uint64_t physical = AllocatePage();
    if (physical == 0) return false;
    stack_top = physical + kPageSize;
  } else {
    stack_top = info.kernel_context.stack_top;
    if (stack_top == 0) return false;
  }
  *reinterpret_cast<uint64_t*>(stack_top - 8) =
      reinterpret_cast<uint64_t>(&KernelThreadReturned);
  const KernelContext context =
      InitialKernelContext(info, stack_top, entry, argument);
  if (g_processes.SetKernelContext(process, context) != ProcessStatus::kOk) {
    if (first_launch) (void)FreePage(stack_top - kPageSize);
    return false;
  }
  const ProcessStatus status = first_launch ? g_scheduler.Enqueue(process)
                                            : g_scheduler.Wake(process);
  if (status != ProcessStatus::kOk && first_launch) {
    (void)g_processes.SetKernelContext(process, KernelContext{});
    (void)FreePage(stack_top - kPageSize);
  }
  return status == ProcessStatus::kOk;
}

bool LaunchUserImageProcess(const uint8_t* image, uint32_t image_size,
                             uint32_t discovery_endpoint,
                             ProcessId* out_process,
                             ProcessId existing_process = 0,
                             EndpointId boot_image_endpoint = 0,
                             uint32_t device_capability_id = 0,
                             EndpointId* out_lifecycle_endpoint = nullptr,
                             uint16_t trusted_filesystem_protocol = 0,
                             ProcessId trusted_peer_process = 0,
                             const ProcessLaunchArguments* startup_arguments =
                                 nullptr,
                             EndpointId private_kernel_endpoint = 0,
                             ProcessId parent_process = 0,
                             bool* out_invalid_image = nullptr) {
  if (out_invalid_image != nullptr) *out_invalid_image = false;
  if (image == nullptr || image_size == 0 || out_process == nullptr)
    return false;
  ProcessId process = existing_process;
  if (process == 0) {
    if (g_processes.Create(parent_process == 0 ? g_processes.RootProcess()
                                               : parent_process,
                           Privilege::kUser,
                           &process) != ProcessStatus::kOk) {
      return false;
    }
  }
  ProcessInfo info{};
  if (!g_processes.Get(process, &info) ||
      info.privilege != Privilege::kUser ||
      info.state != ProcessState::kRunnable) {
    if (g_scheduler.Exit(process) != ProcessStatus::kOk ||
        g_processes.Destroy(process) != ProcessStatus::kOk) {
      Panic("unable to roll back missing module process");
    }
    return false;
  }
  if (trusted_filesystem_protocol != 0 &&
      g_processes.SetTrustedFilesystemProtocolVersion(
          process, trusted_filesystem_protocol) != ProcessStatus::kOk) {
    (void)g_scheduler.Exit(process);
    (void)g_processes.Destroy(process);
    return false;
  }

  g_module_memory_target.Initialize(
      info.address_space_root,
      ModuleMemoryOperations{
          nullptr,
          [](void*) { return AllocatePage(); },
          [](void*, uint64_t root, uint64_t virtual_address,
             uint64_t physical_address, uint64_t flags) {
            return MapPageInAddressSpace(root, virtual_address,
                                         physical_address, flags) ==
                   MemoryStatus::kOk;
          },
          [](void*, uint64_t root, uint64_t virtual_address) {
            return UnmapPageInAddressSpace(root, virtual_address) ==
                   MemoryStatus::kOk;
          },
          [](void*, uint64_t physical_address) {
            return FreePage(physical_address) == MemoryStatus::kOk;
          },
          [](void*, uint64_t physical_address) {
            return reinterpret_cast<uint8_t*>(physical_address);
          }});
  LoadedElf loaded{};
  const ElfLoadStatus load_status =
      LoadElf64Module(image, image_size, g_module_memory_target.Target(),
                      &loaded);
  if (load_status != ElfLoadStatus::kOk) {
    if (out_invalid_image != nullptr)
      *out_invalid_image = load_status != ElfLoadStatus::kTargetFailure;
    (void)g_scheduler.Exit(process);
    (void)g_processes.Destroy(process);
    return false;
  }

  constexpr uint64_t kUserHeapLimit =
      kModuleMaximumAddress -
      ooos::kModuleTopReservedPages * kModulePageSize;
  const uint64_t heap_start =
      (loaded.maximum_address + kModulePageSize - 1) &
      ~(kModulePageSize - 1);
  if (heap_start < kUserHeapLimit &&
      g_processes.SetUserHeap(process, heap_start, kUserHeapLimit) !=
          ProcessStatus::kOk) {
    (void)g_scheduler.Exit(process);
    (void)g_processes.Destroy(process);
    return false;
  }

  constexpr uint64_t kModuleStartupAddress =
      kModuleMaximumAddress - kModulePageSize;
  constexpr uint64_t kModuleStackAddress =
      kModuleMaximumAddress -
      (ooos::kModuleUserStackPages + ooos::kModuleStackStartupGapPages +
       ooos::kModuleStartupPages) *
          kModulePageSize;
  const uint64_t startup_page = AllocatePage();
  if (startup_page == 0 ||
      MapPageInAddressSpace(info.address_space_root, kModuleStartupAddress,
                            startup_page, kPageWritable | kPageUser) !=
          MemoryStatus::kOk) {
    if (startup_page != 0) (void)FreePage(startup_page);
    (void)g_scheduler.Exit(process);
    (void)g_processes.Destroy(process);
    return false;
  }
  uint64_t user_stack_pages[ooos::kModuleUserStackPages]{};
  uint32_t mapped_stack_pages = 0;
  for (; mapped_stack_pages < ooos::kModuleUserStackPages;
       ++mapped_stack_pages) {
    uint64_t& physical_page = user_stack_pages[mapped_stack_pages];
    physical_page = AllocatePage();
    const uint64_t virtual_address =
        kModuleStackAddress + mapped_stack_pages * kModulePageSize;
    if (physical_page == 0 ||
        MapPageInAddressSpace(info.address_space_root, virtual_address,
                              physical_page,
                              kPageWritable | kPageUser) != MemoryStatus::kOk) {
      if (physical_page != 0) (void)FreePage(physical_page);
      for (uint32_t index = 0; index < mapped_stack_pages; ++index) {
        const uint64_t prior_address =
            kModuleStackAddress + index * kModulePageSize;
        (void)UnmapPageInAddressSpace(info.address_space_root, prior_address);
        (void)FreePage(user_stack_pages[index]);
      }
      (void)g_scheduler.Exit(process);
      (void)g_processes.Destroy(process);
      return false;
    }
  }
  if (mapped_stack_pages != ooos::kModuleUserStackPages) {
    (void)g_scheduler.Exit(process);
    (void)g_processes.Destroy(process);
    return false;
  }
  const uint64_t stack_top =
      kModuleStackAddress + ooos::kModuleUserStackPages * kModulePageSize;
  if (boot_image_endpoint != 0) {
    Handle capability_handle = kInvalidHandle;
    if (g_messages.OpenSendHandle(process, Privilege::kKernel,
                                  boot_image_endpoint,
                                  &capability_handle) != MessageStatus::kOk) {
      (void)g_scheduler.Exit(process);
      (void)g_processes.Destroy(process);
      return false;
    }
  }
  if (private_kernel_endpoint != 0) {
    Handle capability_handle = kInvalidHandle;
    if (g_messages.OpenSendHandle(process, Privilege::kKernel,
                                  private_kernel_endpoint,
                                  &capability_handle) != MessageStatus::kOk) {
      WakeList wakes;
      g_messages.DestroyProcess(process, &wakes);
      ApplyMessageWakes(wakes);
      (void)g_scheduler.Exit(process);
      (void)g_processes.Destroy(process);
      return false;
    }
  }
  if (device_capability_id != 0) {
    HandleTable* handles = g_messages.Handles().GetOrCreate(process);
    Handle device_handle = kInvalidHandle;
    if (handles == nullptr ||
        handles->AddDevice(device_capability_id, &device_handle) !=
            MessageStatus::kOk) {
      WakeList wakes;
      g_messages.DestroyProcess(process, &wakes);
      ApplyMessageWakes(wakes);
      (void)g_scheduler.Exit(process);
      (void)g_processes.Destroy(process);
      return false;
    }
  }
  EndpointId lifecycle_endpoint = 0;
  if (out_lifecycle_endpoint != nullptr) {
    Handle receive_handle = kInvalidHandle;
    if (g_messages.CreateEndpoint(process, false, &receive_handle,
                                  &lifecycle_endpoint) != MessageStatus::kOk) {
      WakeList wakes;
      g_messages.DestroyProcess(process, &wakes);
      ApplyMessageWakes(wakes);
      (void)g_scheduler.Exit(process);
      (void)g_processes.Destroy(process);
      return false;
    }
  }
  if (g_launcher.Launch(process, loaded.entry_point, stack_top - 8,
                        kModuleStartupAddress, KernelProcessMemoryWriter(),
                        discovery_endpoint, trusted_peer_process,
                        startup_arguments) !=
      ProcessStatus::kOk) {
    WakeList wakes;
    g_messages.DestroyProcess(process, &wakes);
    ApplyMessageWakes(wakes);
    (void)g_scheduler.Exit(process);
    (void)g_processes.Destroy(process);
    return false;
  }
  if (g_vfs_lifecycle_endpoint != 0 &&
      !PublishProcessCredentials(process)) {
    WakeList wakes;
    g_messages.DestroyProcess(process, &wakes);
    ApplyMessageWakes(wakes);
    if (g_scheduler.Exit(process) != ProcessStatus::kOk ||
        g_processes.Destroy(process) != ProcessStatus::kOk) {
      Panic("unable to roll back process without VFS credentials");
    }
    return false;
  }
  *out_process = process;
  if (out_lifecycle_endpoint != nullptr)
    *out_lifecycle_endpoint = lifecycle_endpoint;
  return true;
}

MessageStatus CreateUserProcessFromSyscall(
    void*, ObjectId caller, const ooos::module::ProcessCreateRequest& request,
    ObjectId* out_process) {
  if (out_process == nullptr) return MessageStatus::kInvalidMessage;
  ProcessInfo parent{};
  if (!g_processes.Get(caller, &parent) ||
      parent.privilege != Privilege::kUser ||
      parent.state == ProcessState::kExited) {
    return MessageStatus::kPermissionDenied;
  }

  char copied_strings[ooos::StartupInfoLayout::kMaximumArgumentBytes]{};
  const char* arguments[ooos::StartupInfoLayout::kMaximumArguments]{};
  const char* environment[ooos::StartupInfoLayout::kMaximumArguments]{};
  uint32_t string_bytes = 0;
  auto copy_vector = [&](uint64_t vector_address, uint32_t count,
                         const char** destination) {
    for (uint32_t index = 0; index < count; ++index) {
      const uint64_t pointer_address =
          vector_address + static_cast<uint64_t>(index) * sizeof(uint64_t);
      if (pointer_address < vector_address ||
          !KernelUserRangeMapped(nullptr, caller, pointer_address,
                                 sizeof(uint64_t))) {
        return false;
      }
      const uint64_t string_address =
          ooos::wire::Read64(reinterpret_cast<const uint8_t*>(pointer_address));
      if (string_address == 0 ||
          string_bytes >= ooos::StartupInfoLayout::kMaximumArgumentBytes) {
        return false;
      }
      const uint32_t string_offset = string_bytes;
      destination[index] = copied_strings + string_offset;
      bool terminated = false;
      while (string_bytes < ooos::StartupInfoLayout::kMaximumArgumentBytes) {
        const uint64_t character_address =
            string_address + (string_bytes - string_offset);
        if (character_address < string_address ||
            !KernelUserRangeMapped(nullptr, caller, character_address, 1)) {
          return false;
        }
        const char character =
            *reinterpret_cast<const char*>(character_address);
        copied_strings[string_bytes++] = character;
        if (character == '\0') {
          terminated = true;
          break;
        }
      }
      if (!terminated) return false;
    }
    return true;
  };
  if (!copy_vector(request.arguments_address, request.argument_count,
                   arguments) ||
      !copy_vector(request.environment_address, request.environment_count,
                   environment)) {
    return MessageStatus::kInvalidMessage;
  }

  auto* image = static_cast<uint8_t*>(KernelAllocate(request.image_bytes));
  if (image == nullptr) return MessageStatus::kOutOfMemory;
  const auto* user_image =
      reinterpret_cast<const uint8_t*>(request.image_address);
  for (uint32_t index = 0; index < request.image_bytes; ++index)
    image[index] = user_image[index];
  ProcessId child = 0;
  const ProcessLaunchArguments launch_arguments{
      request.argument_count, arguments, request.environment_count,
      environment};
  bool invalid_image = false;
  const bool launched = LaunchUserImageProcess(
      image, request.image_bytes, parent.discovery_endpoint, &child, 0, 0, 0,
      nullptr, 0, 0, &launch_arguments, 0, caller, &invalid_image);
  (void)KernelFree(image, request.image_bytes);
  if (!launched)
    return invalid_image ? MessageStatus::kInvalidMessage
                         : MessageStatus::kOutOfMemory;
  if (caller == g_libc_smoke_process) g_disk_demo_child_process = child;
  *out_process = child;
  return MessageStatus::kOk;
}

bool LaunchBootErofsProcess(const char* path, uint32_t discovery_endpoint,
                            ProcessId* out_process,
                            ProcessId existing_process = 0,
                            EndpointId boot_image_endpoint = 0,
                            uint32_t device_capability_id = 0,
                            EndpointId* out_lifecycle_endpoint = nullptr,
                            uint16_t trusted_filesystem_protocol = 0,
                            ProcessId trusted_peer_process = 0,
                            const ProcessLaunchArguments* startup_arguments =
                                nullptr,
                            EndpointId private_kernel_endpoint = 0) {
  uint8_t* image = nullptr;
  uint32_t image_size = 0;
  if (!LoadBootErofsFile(path, &image, &image_size)) return false;
  const bool launched = LaunchUserImageProcess(
      image, image_size, discovery_endpoint, out_process, existing_process,
      boot_image_endpoint, device_capability_id, out_lifecycle_endpoint,
      trusted_filesystem_protocol, trusted_peer_process, startup_arguments,
      private_kernel_endpoint);
  FreeBootErofsFile(image, image_size);
  return launched;
}

bool LaunchKeyboardServices() {
  const uint32_t discovery_endpoint = g_boot_services.DiscoveryEndpoint();
  Handle interrupt_receive_handle = kInvalidHandle;
  EndpointId interrupt_endpoint = 0;
  if (discovery_endpoint == 0 ||
      g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &g_keyboard_process) != ProcessStatus::kOk ||
      g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &g_ps2_keyboard_process) != ProcessStatus::kOk ||
      g_messages.CreateEndpoint(g_ps2_keyboard_process, false,
                                &interrupt_receive_handle,
                                &interrupt_endpoint) != MessageStatus::kOk ||
      !LaunchBootErofsProcess("boot/keyboard.elf", discovery_endpoint,
                              &g_keyboard_process, g_keyboard_process, 0, 0,
                              nullptr, 0, g_ps2_keyboard_process) ||
      !LaunchBootErofsProcess("boot/ps2_keyboard.elf", discovery_endpoint,
                              &g_ps2_keyboard_process,
                              g_ps2_keyboard_process, 0,
                              kPs2DeviceCapabilityId, nullptr, 0,
                              g_keyboard_process)) {
    return false;
  }
  if (interrupt_receive_handle != 0 ||
      !g_kernel_events.Subscribe(
          &g_messages.Endpoints(), g_ps2_keyboard_process, interrupt_endpoint,
          ooos::core::KernelEventMask(
              ooos::core::KernelEventKind::kDeviceInterrupt))) {
    return false;
  }
  WriteSerialLine("OOOS: ring-3 keyboard and PS/2 modules launched");
  return true;
}

void LaunchLibcSmokeApplication() {
  if (g_libc_smoke_process != 0)
    Panic("userspace libc application was already launched");
  const char* arguments[] = {"libc-smoke", "accepted"};
  const char* environment[] = {"OOOS_TEST=ready"};
  const ProcessLaunchArguments launch_arguments{2, arguments, 1, environment};
  if (!LaunchBootErofsProcess("boot/libc_smoke.elf",
                              g_boot_services.DiscoveryEndpoint(),
                              &g_libc_smoke_process, 0, 0, 0, nullptr, 0, 0,
                              &launch_arguments)) {
    Panic("unable to launch userspace libc smoke application");
  }
  WriteSerialLine("OOOS: userspace libc ELF launched");
}

bool SendBootServiceRegistration(EndpointId discovery_endpoint,
                                 EndpointId service_endpoint,
                                 const char* name, uint32_t name_length,
                                 uint32_t request_id) {
  if (discovery_endpoint == 0 || service_endpoint == 0 || name == nullptr ||
      name_length == 0 || name_length > kMaximumServiceName) {
    return false;
  }
  DiscoveryRequestMessage request{};
  request.version = kDiscoveryProtocolVersion;
  request.request_id = request_id;
  request.request = DiscoveryRequest::kRegister;
  request.service_endpoint = service_endpoint;
  request.name_length = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    request.name[index] = name[index];
  uint8_t wire[kMaximumDiscoveryMessageSize]{};
  uint32_t length = 0;
  if (EncodeDiscoveryRequest(request, wire, sizeof(wire), &length) !=
      DiscoveryProtocolStatus::kOk) {
    return false;
  }
  WakeList wakes;
  const MessageStatus status = g_messages.Endpoints().Send(
      discovery_endpoint, g_processes.RootProcess(), wire, length, &wakes);
  ApplyMessageWakes(wakes);
  return status == MessageStatus::kOk;
}

void PumpBootImageCapability() {
  if (g_boot_image_endpoint == 0) return;
  const ObjectId kernel_owner = g_processes.RootProcess();
  uint32_t request_length = 0;
  ObjectId sender = 0;
  WakeList wakes;
  const MessageStatus receive = g_messages.Endpoints().Receive(
      g_boot_image_endpoint, kernel_owner, g_boot_image_request_buffer,
      sizeof(g_boot_image_request_buffer), &request_length, &sender, &wakes);
  ApplyMessageWakes(wakes);
  if (receive != MessageStatus::kOk) return;

  ooos::module::BootImageReadRequest request{};
  if (!ooos::module::DecodeBootImageReadRequest(g_boot_image_request_buffer,
                                                 request_length, &request)) {
    return;
  }
  ObjectId reply_owner = 0;
  if (g_messages.Endpoints().Owner(request.reply_endpoint, &reply_owner) !=
          MessageStatus::kOk ||
      reply_owner != sender) {
    return;
  }

  const uint8_t* image = BootErofsImageData();
  const uint32_t image_size = BootErofsImageSize();
  uint16_t bytes_to_read = 0;
  const uint8_t* data = image;
  if (request.offset < image_size) {
    const uint32_t available = image_size - request.offset;
    bytes_to_read = static_cast<uint16_t>(
        available < request.capacity ? available : request.capacity);
    data += request.offset;
  }
  uint8_t reply_wire[ooos::module::kBootImageMaximumReplyBytes]{};
  uint32_t reply_length = 0;
  if (!ooos::module::EncodeBootImageReadReply(
          request.request_id, ooos::module::BootImageStatus::kOk, image_size,
          data, bytes_to_read, reply_wire, sizeof(reply_wire), &reply_length)) {
    return;
  }
  wakes = WakeList{};
  const MessageStatus send = g_messages.Endpoints().Send(
      request.reply_endpoint, kernel_owner, reply_wire, reply_length, &wakes);
  ApplyMessageWakes(wakes);
  static bool smoke_logged = false;
  if (send == MessageStatus::kOk && !smoke_logged && request.offset == 0 &&
      bytes_to_read >= sizeof(kErofsMagic)) {
    bool magic_matches = true;
    for (uint32_t index = 0; index < sizeof(kErofsMagic); ++index) {
      if (data[index] != kErofsMagic[index]) magic_matches = false;
    }
    if (magic_matches) {
      smoke_logged = true;
      WriteSerialLine("OOOS: ring-3 boot image capability read passed");
    }
  }
}

void PumpVgaTextCapability() {
  if (g_vga_text_kernel_endpoint == 0 || g_vga_text_process == 0) return;
  const ObjectId kernel_owner = g_processes.RootProcess();
  uint32_t request_length = 0;
  ObjectId sender = 0;
  WakeList wakes;
  const MessageStatus received = g_messages.Endpoints().Receive(
      g_vga_text_kernel_endpoint, kernel_owner, g_vga_text_request_buffer,
      sizeof(g_vga_text_request_buffer), &request_length, &sender, &wakes);
  ApplyMessageWakes(wakes);
  if (received != MessageStatus::kOk || sender != g_vga_text_process) return;

  ooos::module::VgaTextRequest request{};
  if (!ooos::module::DecodeVgaTextRequest(g_vga_text_request_buffer,
                                          request_length, &request)) {
    return;
  }
  ObjectId reply_owner = 0;
  if (g_messages.Endpoints().Owner(request.reply_endpoint, &reply_owner) !=
          MessageStatus::kOk ||
      reply_owner != sender) {
    return;
  }

  ooos::module::VgaTextStatus status =
      ooos::module::VgaTextStatus::kInvalidRequest;
  if (request.operation == ooos::module::VgaTextOperation::kWriteCells) {
    status = WriteVgaTextCells(request.row, request.column,
                               request.cell_count, request.cell_bytes);
  } else if (request.operation ==
             ooos::module::VgaTextOperation::kSetCursor) {
    status = SetVgaTextCursor(request.row, request.column,
                              request.cursor_visible);
  } else if (request.operation == ooos::module::VgaTextOperation::kSetMode) {
    if (request.mode == ooos::module::kVgaTextMode80x25) {
      InitializeVgaTextMode();
      status = ooos::module::VgaTextStatus::kOk;
    }
  }
  uint8_t reply_wire[ooos::module::kVgaTextReplyBytes]{};
  uint32_t reply_length = 0;
  if (!ooos::module::EncodeVgaTextReply(
          ooos::module::VgaTextReply{request.request_id, status}, reply_wire,
          sizeof(reply_wire), &reply_length)) {
    return;
  }
  wakes = WakeList{};
  (void)g_messages.Endpoints().Send(request.reply_endpoint, kernel_owner,
                                    reply_wire, reply_length, &wakes);
  ApplyMessageWakes(wakes);
}

[[noreturn]] void SwitchToProcess(ProcessId next) {
  ProcessInfo info{};
  if (!g_processes.Get(next, &info)) Panic("switch to missing process");
  if (info.privilege == Privilege::kKernel) {
    KernelContext context{};
    if (!g_processes.GetKernelContext(next, &context))
      Panic("kernel service process has no context");
    g_current_process = next;
    static uint32_t service_switch_count = 0;
    if (service_switch_count < 2) {
      ++service_switch_count;
      WriteSerialLine("OOOS: kernel service process scheduled");
    }
    RestoreKernelContext(&context);
  }
  ProcessInfo::UserContext context{};
  if (!g_processes.GetUserContext(next, &context))
    Panic("user process has no context");
  g_current_process = next;
  static bool entered_user_mode = false;
  if (!entered_user_mode) {
    entered_user_mode = true;
    WriteSerialLine("OOOS: entering user-mode process");
  }
  EnterUserFromKernel(&context, info.address_space_root);
}

volatile bool g_service_poll_pending = false;

// Timer-triggered restarts wait for a safe point outside a service step.
void PollBootServicesIfPending() {
  if (!g_service_poll_pending) return;
  g_service_poll_pending = false;
  g_boot_lifecycle.Poll();
}

void KernelThreadYieldCurrent() {
  PollBootServicesIfPending();
  const ProcessId current = g_current_process;
  if (current == 0) Panic("kernel yield without current process");
  ProcessInfo info{};
  if (!g_processes.Get(current, &info)) Panic("kernel yield missing process");
  __asm__ volatile("cli");
  KernelContext saved{};
  const int resumed = SaveKernelContext(&saved);
  if (resumed == 0) {
    saved.cr3 = info.address_space_root;
    saved.valid = true;
    saved.stack_top = info.kernel_context.stack_top;
    if (g_processes.SetKernelContext(current, saved) != ProcessStatus::kOk)
      Panic("unable to save kernel service context");
    if (g_processes.SetState(current, ProcessState::kRunnable) !=
        ProcessStatus::kOk)
      Panic("unable to make kernel service runnable");
    const ProcessId next = g_scheduler.ScheduleNext();
    if (next == 0) Panic("kernel yield found no runnable process");
    if (next == current) {
      if (g_processes.SetState(current, ProcessState::kRunning) !=
          ProcessStatus::kOk)
        Panic("unable to resume kernel service");
      g_current_process = current;
      __asm__ volatile("sti");
      return;
    }
    SwitchToProcess(next);
  }
  FreePendingKernelStacks();
  return;
}

[[noreturn]] void BlockKernelThreadCurrent() {
  PollBootServicesIfPending();
  const ProcessId current = g_current_process;
  if (current == 0) Panic("kernel block without current process");
  FreePendingKernelStacks();
  __asm__ volatile("cli");
  if (g_scheduler.Block(current) != ProcessStatus::kOk)
    Panic("unable to block kernel service");
  const ProcessId next = g_scheduler.ScheduleNext();
  if (next == 0) Panic("no runnable process after kernel service block");
  SwitchToProcess(next);
}

bool KernelThreadEnsureRunning(void* context, ProcessId process,
                               void (*entry)(void*), void* argument) {
  (void)context;
  return EnsureKernelServiceThread(process, entry, argument);
}

void KernelThreadYield(void* context) {
  (void)context;
  KernelThreadYieldCurrent();
}

void KernelThreadBlock(void* context) {
  (void)context;
  BlockKernelThreadCurrent();
}

void KernelLogLine(void* context, const char* line) {
  (void)context;
  WriteSerialLine(line);
}

void KernelServiceApplyWakes(void* context, const WakeList& wakes) {
  (void)context;
  ApplyMessageWakes(wakes);
}

void* AllocatePermissionDocument(void*, uint64_t size, uint64_t alignment) {
  if (alignment > 16) return nullptr;
  return KernelAllocate(size);
}

void ReleasePermissionDocument(void*, void* memory, uint64_t size,
                               uint64_t) {
  if (memory != nullptr && KernelFree(memory, size) != core::AllocatorStatus::kOk)
    Panic("boot permission policy release failed");
}

bool LoadBootPermissionPolicy() {
  ErofsImage image;
  if (image.Initialize(BootErofsImageData(), BootErofsImageSize()) !=
      ErofsStatus::kOk) {
    return false;
  }
  ErofsFile file{};
  if (image.Lookup("configuration/permissions.oov", &file) !=
      ErofsStatus::kOk) {
    return false;
  }
  const ValueAllocator allocator{nullptr, AllocatePermissionDocument,
                                 ReleasePermissionDocument};
  if (DeserializeValue(BootErofsImageData() + file.offset, file.size,
                       allocator, &g_boot_permission_document) !=
      SerializationStatus::kOk) {
    return false;
  }
  if (!DecodePermissionPolicy(g_boot_permission_document.root,
                              &g_boot_permission_policy)) {
    ReleaseValueDocument(allocator, &g_boot_permission_document);
    return false;
  }
  return true;
}

bool LoadBootUserDatabase() {
  ErofsImage image;
  if (image.Initialize(BootErofsImageData(), BootErofsImageSize()) !=
      ErofsStatus::kOk) {
    return false;
  }
  ErofsFile file{};
  if (image.Lookup("configuration/users.oov", &file) != ErofsStatus::kOk ||
      file.size == 0 || file.size > 64 * 1024) {
    return false;
  }
  const ValueAllocator allocator{nullptr, AllocatePermissionDocument,
                                 ReleasePermissionDocument};
  ValueDocument document{};
  const SerializationLimits limits{8, 16384};
  if (DeserializeValue(BootErofsImageData() + file.offset, file.size,
                       allocator, &document, limits) !=
      SerializationStatus::kOk) {
    return false;
  }
  const bool valid = ValidateUserDatabase(
      document.root, g_boot_permission_policy.order,
      &g_boot_user_database_summary);
  ReleaseValueDocument(allocator, &document);
  return valid && g_boot_user_database_summary.account_count != 0;
}

[[noreturn]] void RunUserModeSmokeTest() {
  constexpr uint64_t kUserEntry = 0x8000000000ULL;
  constexpr uint64_t kFirstStackTop = 0x8000002000ULL;
  constexpr uint64_t kSecondStackTop = 0x8000004000ULL;
  constexpr uint64_t kThirdStackTop = 0x8000005000ULL;
  constexpr uint64_t kSendBuffer = 0x8000006000ULL;
  constexpr uint64_t kReceiveBuffer = 0x8000007000ULL;
  constexpr uint64_t kReceiveLength = 0x8000007800ULL;
  constexpr uint64_t kPollReady = 0x8000007900ULL;
  constexpr uint64_t kScratch = 0x8000008000ULL;
  constexpr uint64_t kStartupInfo = 0x8000009000ULL;
  constexpr uint64_t kFolderRequestBuffer = 0x800000A000ULL;
  constexpr uint64_t kFileRequestBuffer = 0x800000B000ULL;
  constexpr uint64_t kUnmappedBuffer = 0x1000ULL;
  constexpr uint64_t kScratchDiscoveryHandle = kScratch + 0;
  constexpr uint64_t kScratchReplyHandle = kScratch + 4;
  constexpr uint64_t kScratchReplyEndpoint = kScratch + 8;
  constexpr uint64_t kScratchFolderHandle = kScratch + 12;
  constexpr uint64_t kScratchReceiveLength = kScratch + 16;
  constexpr uint64_t kScratchFileHandle = kScratch + 20;
  constexpr uint64_t kScratchFolderId = kScratch + 24;
  constexpr uint64_t kScratchFileId = kScratch + 28;
  constexpr uint64_t kScratchModuleHandle = kScratch + 32;
  constexpr uint32_t kDiscoveryRequestId = 0x11223344u;
  constexpr uint32_t kModuleDiscoveryRequestId = 0x22334455u;
  constexpr uint32_t kFolderRequestId = 0x55667788u;
  constexpr uint32_t kFolderLookupPathLength = 10;
  constexpr uint32_t kFolderLookupRequestBytes =
      kFolderRequestHeaderBytes + kFolderLookupPathLength;
  constexpr uint32_t kFileCreateRequestId = 0x10101010u;
  constexpr uint32_t kFileWriteRequestId = 0x20202020u;
  constexpr uint32_t kFileLookupRequestId = 0x30303030u;
  constexpr uint32_t kFileReadRequestId = 0x40404040u;

  if (!LoadBootPermissionPolicy()) {
    Panic("boot permission policy missing or invalid");
  }
  WriteSerialLine("OOOS: boot permission policy validated");
  if (!LoadBootUserDatabase()) {
    Panic("boot user database missing or invalid");
  }
  WriteSerialLine("OOOS: boot user database validated");
  g_processes.Initialize(&g_boot_permission_policy);
  g_scheduler.Initialize(&g_processes);
  g_sleep_queue.Initialize();
  g_launcher.Initialize(&g_processes, &g_scheduler, &g_messages.Handles());
  g_boot_lifecycle.Initialize(ServiceClock{nullptr, ReadServiceClock});
  g_boot_services.Initialize();
  g_boot_services.SetErofsImage(BootErofsImageData(), BootErofsImageSize());
  g_boot_services.SetLogSink(ServiceLogSink{nullptr, KernelLogLine});
  g_boot_services.SetWakeSink(
      ServiceWakeSink{nullptr, KernelServiceApplyWakes});
  g_boot_services.SetEventSink(
      ServiceEventSink{nullptr, PublishProcessExitEvent});
  g_boot_services.SetThreadSink(ServiceThreadSink{
      nullptr, KernelThreadEnsureRunning, KernelThreadYield,
      KernelThreadBlock, KernelThreadRelease});
  ProcessId folder_process = 0;
  ProcessId filesystem_process = 0;
  if (g_boot_services.StartProcesses(&g_processes, &g_messages.Endpoints(),
                                     &g_boot_lifecycle, &folder_process,
                                     &filesystem_process) !=
      ServiceStatus::kOk) {
    Panic("boot service process startup failed");
  }
  const uint32_t process_exit_mask = ooos::core::KernelEventMask(
      ooos::core::KernelEventKind::kProcessExited);
  if (!g_kernel_events.Subscribe(&g_messages.Endpoints(), folder_process,
                                 g_boot_services.FolderEndpoint(),
                                 process_exit_mask) ||
      !g_kernel_events.Subscribe(&g_messages.Endpoints(), filesystem_process,
                                 g_boot_services.FilesystemEndpoint(),
                                 process_exit_mask)) {
    Panic("unable to subscribe bootstrap services to kernel events");
  }
  Handle boot_image_receive = kInvalidHandle;
  if (g_messages.CreateEndpoint(g_processes.RootProcess(), false,
                                &boot_image_receive,
                                &g_boot_image_endpoint) !=
      MessageStatus::kOk) {
    Panic("boot image capability endpoint creation failed");
  }
  ProcessId discovery_process = 0;
  if (g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &discovery_process) != ProcessStatus::kOk) {
    Panic("discovery process creation failed");
  }
  Handle discovery_receive_handle = kInvalidHandle;
  EndpointId discovery_endpoint = 0;
  if (g_messages.CreateEndpoint(discovery_process, true,
                                &discovery_receive_handle,
                                &discovery_endpoint) != MessageStatus::kOk ||
      discovery_receive_handle != 0) {
    Panic("discovery endpoint creation failed");
  }
  g_boot_services.SetDiscoveryEndpoint(discovery_endpoint);
  ProcessId launched_discovery_process = 0;
  if (!LaunchBootErofsProcess("boot/discovery.elf", 0,
                              &launched_discovery_process,
                              discovery_process)) {
    Panic("unable to launch ring-3 discovery service");
  }
  if (!g_kernel_events.Subscribe(&g_messages.Endpoints(),
                                 launched_discovery_process,
                                 discovery_endpoint, process_exit_mask)) {
    Panic("unable to subscribe discovery to kernel events");
  }
  if (!SendBootServiceRegistration(discovery_endpoint,
                                   g_boot_services.FolderEndpoint(), "folder",
                                   6, 0x44534301u) ||
      !SendBootServiceRegistration(discovery_endpoint,
                                   g_boot_services.FilesystemEndpoint(),
                                   "file", 4, 0x44534302u)) {
    Panic("unable to register boot services with discovery");
  }
  WriteSerialLine("OOOS: ring-3 discovery received boot registrations");
  Handle vga_text_kernel_receive_handle = kInvalidHandle;
  if (g_messages.CreateEndpoint(g_processes.RootProcess(), false,
                                &vga_text_kernel_receive_handle,
                                &g_vga_text_kernel_endpoint) !=
          MessageStatus::kOk ||
      g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &g_virtual_terminal_process) != ProcessStatus::kOk ||
      g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &g_vga_text_process) != ProcessStatus::kOk) {
    Panic("VGA text service capability setup failed");
  }
  if (!LaunchBootErofsProcess("boot/virtual_terminal.elf", discovery_endpoint,
                              &g_virtual_terminal_process,
                              g_virtual_terminal_process, 0, 0, nullptr, 0,
                              g_vga_text_process) ||
      !LaunchBootErofsProcess("boot/vga_text.elf", discovery_endpoint,
                              &g_vga_text_process, g_vga_text_process, 0, 0,
                              nullptr, 0, g_virtual_terminal_process, nullptr,
                              g_vga_text_kernel_endpoint)) {
    Panic("unable to launch ring-3 text display services");
  }
  WriteSerialLine("OOOS: ring-3 VGA text and virtual terminal launched");
  if (!LaunchBootErofsProcess("boot/vfs.elf", discovery_endpoint,
                              &g_vfs_process, 0, 0, 0,
                              &g_vfs_lifecycle_endpoint)) {
    Panic("unable to launch ring-3 VFS service");
  }
  if (!g_kernel_events.Subscribe(
          &g_messages.Endpoints(), g_vfs_process, g_vfs_lifecycle_endpoint,
          ooos::core::KernelEventMask(
              ooos::core::KernelEventKind::kProcessExited) |
              ooos::core::KernelEventMask(
                  ooos::core::KernelEventKind::kFilesystemBindingAvailable) |
              ooos::core::KernelEventMask(
                  ooos::core::KernelEventKind::kBlockServiceBindingAvailable) |
              ooos::core::KernelEventMask(
                  ooos::core::KernelEventKind::kProcessCredentialsAvailable)) ||
      !PublishLiveProcessCredentials()) {
    Panic("unable to subscribe VFS to kernel events");
  }
  WriteSerialLine("OOOS: ring-3 VFS service launched");
  if (!LaunchBootErofsProcess("boot/oofs.elf", discovery_endpoint,
                              &g_oofs_process, 0, 0, 0, nullptr, 2,
                              g_vfs_process)) {
    Panic("unable to launch ring-3 OOFS service");
  }
  WriteSerialLine("OOOS: ring-3 OOFS service launched");
  if (!LaunchBootErofsProcess("boot/erofs.elf", discovery_endpoint,
                              &g_erofs_process, 0, g_boot_image_endpoint, 0,
                              nullptr, 1, g_vfs_process)) {
    Panic("unable to launch ring-3 EROFS service");
  }
  WriteSerialLine("OOOS: ring-3 EROFS service launched");
  if (!LaunchBootErofsProcess("boot/ram_block.elf", discovery_endpoint,
                              &g_ram_block_process)) {
    Panic("unable to launch ring-3 RAM block service");
  }
  WriteSerialLine("OOOS: ring-3 RAM block service launched");
  if (!g_virtio_device_ready ||
      !LaunchBootErofsProcess("boot/virtio_blk.elf", discovery_endpoint,
                              &g_virtio_block_process, 0, 0,
                              kVirtioDeviceCapabilityId, nullptr, 0,
                              g_oofs_process)) {
    Panic("unable to launch ring-3 virtio-blk service");
  }
  WriteSerialLine("OOOS: ring-3 virtio-blk service launched");
  if (!LaunchBootErofsProcess("boot/abi_smoke.elf", discovery_endpoint,
                              &g_module_smoke_process, 0,
                              g_boot_image_endpoint)) {
    Panic("unable to launch EROFS module smoke process");
  }
  ProcessId first_user = 0;
  ProcessId second_user = 0;
  ProcessId third_user = 0;
  if (g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &first_user) != ProcessStatus::kOk ||
      g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &second_user) != ProcessStatus::kOk ||
      g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &third_user) != ProcessStatus::kOk) {
    Panic("user process creation failed");
  }
  g_module_echo_client = third_user;

  Handle receive_handle = kInvalidHandle;
  EndpointId endpoint = 0;
  Handle send_handle = kInvalidHandle;
  if (g_messages.CreateEndpoint(first_user, true, &receive_handle,
                                &endpoint) != MessageStatus::kOk ||
      receive_handle != 0 ||
      g_messages.OpenSendHandle(second_user, Privilege::kUser, endpoint,
                                &send_handle) != MessageStatus::kOk ||
      send_handle != 0) {
    Panic("user endpoint creation failed");
  }

  // The first process waits on an empty endpoint, then polls and receives
  // after the second process sends. This exercises the scheduler wakeup path.
  struct UserCodeBuilder {
    uint8_t bytes[2048];
    uint32_t size = 0;
    void Byte(uint8_t value) { bytes[size++] = value; }
    void U32(uint32_t value) {
      for (uint32_t index = 0; index < 4; ++index) {
        Byte(static_cast<uint8_t>(value >> (index * 8)));
      }
    }
    void U64(uint64_t value) {
      for (uint32_t index = 0; index < 8; ++index) {
        Byte(static_cast<uint8_t>(value >> (index * 8)));
      }
    }
    void MovEax(uint32_t value) {
      Byte(0xB8);
      U32(value);
    }
    void MovEdi(uint32_t value) {
      Byte(0xBF);
      U32(value);
    }
    void MovRdi(uint64_t value) {
      Byte(0x48);
      Byte(0xBF);
      U64(value);
    }
    void MovRsi(uint64_t value) {
      Byte(0x48);
      Byte(0xBE);
      U64(value);
    }
    void MovRdx64(uint64_t value) {
      Byte(0x48);
      Byte(0xBA);
      U64(value);
    }
    void MovR10(uint64_t value) {
      Byte(0x49);
      Byte(0xBA);
      U64(value);
    }
    void MovEdx(uint32_t value) {
      Byte(0xBA);
      U32(value);
    }
    // Loads the first initial handle from startup info version 2 in rdi.
    void LoadHandleFromStartupInfo() { LoadEdiFromStartupDisp(12); }
    void LoadEdiFromStartupDisp(uint8_t offset) {
      Byte(0x8B);
      Byte(0x7F);
      Byte(offset);
    }
    // 32-bit loads and stores through rsi and rdi.
    void LoadEdiFromRsi() {
      Byte(0x8B);
      Byte(0x3E);
    }
    void LoadEaxFromRsi() {
      Byte(0x8B);
      Byte(0x06);
    }
    void LoadEaxFromRsiDisp(uint8_t offset) {
      Byte(0x8B);
      Byte(0x46);
      Byte(offset);
    }
    void LoadByteEaxFromRsi() {
      Byte(0x0F);
      Byte(0xB6);
      Byte(0x06);
    }
    void LoadByteEaxFromRsiDisp(uint8_t offset) {
      Byte(0x0F);
      Byte(0xB6);
      Byte(0x46);
      Byte(offset);
    }
    void StoreEaxToRdiDisp(uint8_t offset) {
      Byte(0x89);
      Byte(0x47);
      Byte(offset);
    }
    void Int80() {
      Byte(0xCD);
      Byte(0x80);
    }
    // Compares rax with `value`; a mismatch stops the process in a loop.
    void ExpectRax(uint32_t value) {
      Byte(0x48);
      Byte(0x3D);
      U32(value);
      Byte(0x74);
      Byte(0x02);
      Byte(0xEB);
      Byte(0xFE);
    }
    void LoopForever() {
      Byte(0xEB);
      Byte(0xFE);
    }
  };

  // The first process gets the receive handle from the startup info block,
  // waits, polls, receives one message, then blocks in a second Receive. The
  // second send completes the blocked Receive through the kernel user copy.
  UserCodeBuilder first;
  first.LoadHandleFromStartupInfo();
  first.MovEax(5);  // Wait
  first.Int80();
  first.MovEax(4);  // Poll
  first.MovRsi(kPollReady);
  first.Int80();
  first.MovEax(3);  // Receive message 1
  first.MovRsi(kReceiveBuffer);
  first.MovEdx(0x40);
  first.MovR10(kReceiveLength);
  first.Int80();
  first.MovEax(3);  // Receive message 2 (blocks)
  first.MovRsi(kReceiveBuffer);
  first.MovEdx(0x40);
  first.MovR10(kReceiveLength);
  first.Int80();
  first.MovEax(6);  // Close the receive handle
  first.Int80();
  first.MovEax(7);  // Exit
  first.Int80();
  first.LoopForever();

  // The second process gets the send handle from the startup info block and
  // sends two messages. Then it checks the syscall error results for a
  // malformed length, a malformed user buffer, a never-allocated handle, a
  // closed handle, and an unknown syscall number.
  UserCodeBuilder second;
  second.LoadHandleFromStartupInfo();
  second.MovEax(2);  // Send message 1
  second.MovRsi(kSendBuffer);
  second.MovEdx(3);
  second.Int80();
  second.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  second.MovEax(1);  // Yield
  second.Int80();
  second.MovEax(1);  // Yield
  second.Int80();
  second.MovEax(2);  // Send message 2 (wakes receiver)
  second.MovRsi(kSendBuffer);
  second.MovEdx(3);
  second.Int80();
  second.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  second.MovEax(2);  // Send with length over the message limit
  second.MovRsi(kSendBuffer);
  second.MovEdx(kMaximumMessageSize + 1);
  second.Int80();
  second.ExpectRax(static_cast<uint32_t>(MessageStatus::kInvalidMessage));
  second.MovEax(4);  // Poll with an unmapped user buffer
  second.MovRsi(kUnmappedBuffer);
  second.Int80();
  second.ExpectRax(static_cast<uint32_t>(MessageStatus::kPermissionDenied));
  second.MovEax(2);  // Send with a never-allocated handle
  second.MovEdi(999);
  second.MovRsi(kSendBuffer);
  second.MovEdx(3);
  second.Int80();
  second.ExpectRax(static_cast<uint32_t>(MessageStatus::kInvalidHandle));
  second.MovEax(6);  // Close the send handle
  second.MovEdi(0);
  second.Int80();
  second.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  second.MovEax(2);  // Send with the closed handle
  second.MovRsi(kSendBuffer);
  second.MovEdx(3);
  second.Int80();
  second.ExpectRax(static_cast<uint32_t>(MessageStatus::kClosedHandle));
  second.MovEax(99);  // Unknown syscall number
  second.Int80();
  second.ExpectRax(
      static_cast<uint32_t>(MessageStatus::kInvalidSyscallNumber));
  second.LoopForever();

  // The third process discovers the folder service, resolves /erofs/etc to
  // the mounted EROFS file endpoint, looks up and reads boot.conf, and checks
  // that create and write return kReadOnly.
  UserCodeBuilder third;
  third.LoadEdiFromStartupDisp(8);
  third.MovRsi(kScratchDiscoveryHandle);
  third.MovEax(9);  // OpenSendHandle for discovery
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovEdi(1);  // Public reply endpoint.
  third.MovRsi(kScratchReplyHandle);
  third.MovRdx64(kScratchReplyEndpoint);
  third.MovEax(8);  // CreateEndpoint
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  // Send discovery lookup for "folder".
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kSendBuffer);
  third.StoreEaxToRdiDisp(6);
  third.MovRsi(kScratchDiscoveryHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kSendBuffer);
  third.MovEdx(17);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kReceiveBuffer);
  third.LoadByteEaxFromRsi();
  third.ExpectRax(kDiscoveryProtocolVersion);
  third.LoadEaxFromRsiDisp(1);
  third.ExpectRax(kDiscoveryRequestId);
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>(ServiceStatus::kOk));
  // Open the folder service endpoint from the discovery reply.
  third.MovRsi(kReceiveBuffer + 6);
  third.LoadEdiFromRsi();
  third.MovRsi(kScratchFolderHandle);
  third.MovEax(9);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  // Resolve /erofs/etc and get its mounted service endpoint.
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kFolderRequestBuffer);
  third.StoreEaxToRdiDisp(14);
  third.MovRsi(kScratchFolderHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kFolderRequestBuffer);
  third.MovEdx(kFolderLookupRequestBytes);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kReceiveBuffer);
  third.LoadByteEaxFromRsi();
  third.ExpectRax(kFolderProtocolVersion);
  third.LoadEaxFromRsiDisp(1);
  third.ExpectRax(kFolderRequestId);
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>(ServiceStatus::kOk));
  // Save the resolved folder ID and open the returned service endpoint.
  third.MovRsi(kReceiveBuffer + 6);
  third.LoadEaxFromRsi();
  third.MovRdi(kScratchFolderId);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kReceiveBuffer + 14);
  third.LoadEdiFromRsi();
  third.MovRsi(kScratchFileHandle);
  third.MovEax(9);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  // File lookup of "boot.conf" at offset 0: patch folder ID and reply endpoint.
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kFileRequestBuffer + 10);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchFolderId);
  third.LoadEaxFromRsi();
  third.MovRdi(kFileRequestBuffer + 6);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchFileHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kFileRequestBuffer);
  third.MovEdx(28);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kReceiveBuffer);
  third.LoadByteEaxFromRsi();
  third.ExpectRax(kFileProtocolVersion);
  third.LoadEaxFromRsiDisp(1);
  third.ExpectRax(kFileLookupRequestId);
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>(FileStatus::kOk));
  third.MovRsi(kReceiveBuffer + 6);
  third.LoadEaxFromRsi();
  third.MovRdi(kScratchFileId);
  third.StoreEaxToRdiDisp(0);
  // File write of "hello" at offset 64.
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kFileRequestBuffer + 64 + 10);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchFileId);
  third.LoadEaxFromRsi();
  third.MovRdi(kFileRequestBuffer + 64 + 6);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchFileHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kFileRequestBuffer + 64);
  third.MovEdx(24);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kReceiveBuffer);
  third.LoadByteEaxFromRsi();
  third.ExpectRax(kFileProtocolVersion);
  third.LoadEaxFromRsiDisp(1);
  third.ExpectRax(kFileWriteRequestId);
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>(FileStatus::kReadOnly));
  // File create of "boot.log" at offset 128.
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kFileRequestBuffer + 128 + 10);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchFolderId);
  third.LoadEaxFromRsi();
  third.MovRdi(kFileRequestBuffer + 128 + 6);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchFileHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kFileRequestBuffer + 128);
  third.MovEdx(27);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kReceiveBuffer);
  third.LoadByteEaxFromRsi();
  third.ExpectRax(kFileProtocolVersion);
  third.LoadEaxFromRsiDisp(1);
  third.ExpectRax(kFileCreateRequestId);
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>(FileStatus::kReadOnly));
  // File read of "version 1\n" at offset 192.
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kFileRequestBuffer + 192 + 10);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchFileId);
  third.LoadEaxFromRsi();
  third.MovRdi(kFileRequestBuffer + 192 + 6);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchFileHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kFileRequestBuffer + 192);
  third.MovEdx(19);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kReceiveBuffer);
  third.LoadByteEaxFromRsi();
  third.ExpectRax(kFileProtocolVersion);
  third.LoadEaxFromRsiDisp(1);
  third.ExpectRax(kFileReadRequestId);
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>(FileStatus::kOk));
  third.LoadEaxFromRsiDisp(10);
  third.ExpectRax(0);
  third.LoadEaxFromRsiDisp(14);
  third.ExpectRax(10);
  third.LoadByteEaxFromRsiDisp(18);
  third.ExpectRax(10);
  third.LoadByteEaxFromRsiDisp(19);
  third.ExpectRax(static_cast<uint32_t>('v'));
  third.LoadByteEaxFromRsiDisp(22);
  third.ExpectRax(static_cast<uint32_t>('s'));
  third.LoadByteEaxFromRsiDisp(28);
  third.ExpectRax(static_cast<uint32_t>('\n'));
  // Discover the ring-3 smoke service.
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kSendBuffer + 64);
  third.StoreEaxToRdiDisp(6);
  third.MovRsi(kScratchDiscoveryHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kSendBuffer + 64);
  third.MovEdx(23);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kReceiveBuffer);
  third.LoadByteEaxFromRsi();
  third.ExpectRax(kDiscoveryProtocolVersion);
  third.LoadEaxFromRsiDisp(1);
  third.ExpectRax(kModuleDiscoveryRequestId);
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>(ServiceStatus::kOk));
  third.MovRsi(kReceiveBuffer + 6);
  third.LoadEdiFromRsi();
  third.MovRsi(kScratchModuleHandle);
  third.MovEax(9);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  // Send a five-byte echo request and check the length-prefixed reply.
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kSendBuffer + 128);
  third.StoreEaxToRdiDisp(0);
  third.MovRsi(kScratchModuleHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kSendBuffer + 128);
  third.MovEdx(13);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReceiveLength);
  third.LoadEaxFromRsi();
  third.ExpectRax(9);
  third.MovRsi(kReceiveBuffer);
  third.LoadEaxFromRsi();
  third.ExpectRax(5);
  third.LoadByteEaxFromRsiDisp(4);
  third.ExpectRax(static_cast<uint32_t>('h'));
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>('e'));
  third.LoadByteEaxFromRsiDisp(8);
  third.ExpectRax(static_cast<uint32_t>('o'));
  // Process-exit events remove the smoke service's discovery name.
  third.MovRsi(kScratchReplyEndpoint);
  third.LoadEaxFromRsi();
  third.MovRdi(kSendBuffer + 64);
  third.StoreEaxToRdiDisp(6);
  third.MovRsi(kScratchDiscoveryHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kSendBuffer + 64);
  third.MovEdx(23);
  third.MovEax(2);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kScratchReplyHandle);
  third.LoadEdiFromRsi();
  third.MovRsi(kReceiveBuffer);
  third.MovEdx(64);
  third.MovR10(kScratchReceiveLength);
  third.MovEax(3);
  third.Int80();
  third.ExpectRax(static_cast<uint32_t>(MessageStatus::kOk));
  third.MovRsi(kReceiveBuffer);
  third.LoadByteEaxFromRsi();
  third.ExpectRax(kDiscoveryProtocolVersion);
  third.LoadEaxFromRsiDisp(1);
  third.ExpectRax(kModuleDiscoveryRequestId);
  third.LoadByteEaxFromRsiDisp(5);
  third.ExpectRax(static_cast<uint32_t>(ServiceStatus::kNotFound));
  third.MovEax(7);  // Exit only after every file check passes.
  third.Int80();
  third.LoopForever();

  const ProcessId processes[] = {first_user, second_user, third_user};
  const uint64_t stack_tops[] = {kFirstStackTop, kSecondStackTop,
                                 kThirdStackTop};
  const uint8_t* user_codes[] = {first.bytes, second.bytes, third.bytes};
  const uint32_t user_code_sizes[] = {first.size, second.size, third.size};

  g_syscalls.Initialize(
      &g_processes, &g_messages,
      UserRangeCheck{nullptr, KernelUserRangeMapped, KernelUserRangeWritable},
      DeviceDmaOperations{nullptr, AllocateVirtioDmaPage,
                          FreeVirtioDmaPage},
      DevicePciOperations{nullptr, ReadVirtioPciConfig,
                          SetVirtioBusMaster},
      DeviceMmioOperations{nullptr, ReadVirtioMmio, WriteVirtioMmio},
      UserHeapOperations{nullptr, KernelExpandUserHeap},
      UserProcessCreateOperations{nullptr, CreateUserProcessFromSyscall},
      DevicePortOperations{nullptr, ReadPs2Port, WritePs2Port});
  for (uint32_t process_index = 0; process_index < 3; ++process_index) {
    ProcessInfo info{};
    if (!g_processes.Get(processes[process_index], &info))
      Panic("user process lookup failed");
    const uint64_t code_page = AllocatePage();
    const uint64_t stack_page = AllocatePage();
    const uint64_t send_page = AllocatePage();
    const uint64_t receive_page = AllocatePage();
    const uint64_t scratch_page = AllocatePage();
    const uint64_t startup_page = AllocatePage();
    const uint64_t folder_request_page = AllocatePage();
    const uint64_t file_request_page = AllocatePage();
    if (code_page == 0 || stack_page == 0 || send_page == 0 ||
        receive_page == 0 || scratch_page == 0 || startup_page == 0 ||
        folder_request_page == 0 || file_request_page == 0)
      Panic("user process pages unavailable");
    memset(reinterpret_cast<void*>(receive_page), 0, kPageSize);
    memset(reinterpret_cast<void*>(scratch_page), 0, kPageSize);
    memset(reinterpret_cast<void*>(startup_page), 0, kPageSize);
    memset(reinterpret_cast<void*>(folder_request_page), 0, kPageSize);
    memset(reinterpret_cast<void*>(file_request_page), 0, kPageSize);
    reinterpret_cast<uint8_t*>(send_page)[0] = 0x10;
    reinterpret_cast<uint8_t*>(send_page)[1] = 0x20;
    reinterpret_cast<uint8_t*>(send_page)[2] = 0x30;
    if (process_index == 2) {
      const uint8_t discovery_request[17] = {
          kDiscoveryProtocolVersion,
          static_cast<uint8_t>(kDiscoveryRequestId),
          static_cast<uint8_t>(kDiscoveryRequestId >> 8),
          static_cast<uint8_t>(kDiscoveryRequestId >> 16),
          static_cast<uint8_t>(kDiscoveryRequestId >> 24),
          static_cast<uint8_t>(DiscoveryRequest::kLookup),
          0, 0, 0, 0,
          6, 'f', 'o', 'l', 'd', 'e', 'r'};
      for (uint32_t index = 0; index < sizeof(discovery_request); ++index)
        reinterpret_cast<uint8_t*>(send_page)[index] = discovery_request[index];
      const uint8_t module_lookup[23] = {
          kDiscoveryProtocolVersion,
          static_cast<uint8_t>(kModuleDiscoveryRequestId),
          static_cast<uint8_t>(kModuleDiscoveryRequestId >> 8),
          static_cast<uint8_t>(kModuleDiscoveryRequestId >> 16),
          static_cast<uint8_t>(kModuleDiscoveryRequestId >> 24),
          static_cast<uint8_t>(DiscoveryRequest::kLookup),
          0, 0, 0, 0,  // reply endpoint (patched at runtime)
          12, 'm', 'o', 'd', 'u', 'l', 'e', '-', 's', 'm', 'o', 'k', 'e'};
      const uint8_t echo_request[13] = {
          0, 0, 0, 0,  // reply endpoint (patched at runtime)
          5, 0, 0, 0,  'h', 'e', 'l', 'l', 'o'};
      for (uint32_t index = 0; index < sizeof(module_lookup); ++index)
        reinterpret_cast<uint8_t*>(send_page)[64 + index] = module_lookup[index];
      for (uint32_t index = 0; index < sizeof(echo_request); ++index)
        reinterpret_cast<uint8_t*>(send_page)[128 + index] = echo_request[index];
      const uint8_t folder_request[kFolderLookupRequestBytes] = {
          kFolderProtocolVersion,
          static_cast<uint8_t>(kFolderRequestId),
          static_cast<uint8_t>(kFolderRequestId >> 8),
          static_cast<uint8_t>(kFolderRequestId >> 16),
          static_cast<uint8_t>(kFolderRequestId >> 24),
          static_cast<uint8_t>(FolderRequest::kLookupPath),
          1, 0, 0, 0,  // root folder ID
          0, 0, 0, 0,  // service ID
          0, 0, 0, 0,  // reply endpoint ID (patched at runtime)
          kFolderLookupPathLength, 0, '/', 'e', 'r', 'o', 'f', 's', '/',
          'e', 't', 'c'};
      for (uint32_t index = 0; index < sizeof(folder_request); ++index)
        reinterpret_cast<uint8_t*>(folder_request_page)[index] =
            folder_request[index];
      const uint8_t file_lookup[28] = {
          kFileProtocolVersion,
          static_cast<uint8_t>(kFileLookupRequestId),
          static_cast<uint8_t>(kFileLookupRequestId >> 8),
          static_cast<uint8_t>(kFileLookupRequestId >> 16),
          static_cast<uint8_t>(kFileLookupRequestId >> 24),
          static_cast<uint8_t>(FileRequest::kLookup),
          0, 0, 0, 0,  // folder ID (patched at runtime)
          0, 0, 0, 0,  // reply endpoint ID (patched at runtime)
          0, 0, 0, 0,  // offset
          9, 'b', 'o', 'o', 't', '.', 'c', 'o', 'n', 'f'};
      const uint8_t file_write[24] = {
          kFileProtocolVersion,
          static_cast<uint8_t>(kFileWriteRequestId),
          static_cast<uint8_t>(kFileWriteRequestId >> 8),
          static_cast<uint8_t>(kFileWriteRequestId >> 16),
          static_cast<uint8_t>(kFileWriteRequestId >> 24),
          static_cast<uint8_t>(FileRequest::kWrite),
          0, 0, 0, 0,  // file ID (patched at runtime)
          0, 0, 0, 0,  // reply endpoint ID (patched at runtime)
          0, 0, 0, 0,  // offset
          5, 'h', 'e', 'l', 'l', 'o'};
      const uint8_t file_create[27] = {
          kFileProtocolVersion,
          static_cast<uint8_t>(kFileCreateRequestId),
          static_cast<uint8_t>(kFileCreateRequestId >> 8),
          static_cast<uint8_t>(kFileCreateRequestId >> 16),
          static_cast<uint8_t>(kFileCreateRequestId >> 24),
          static_cast<uint8_t>(FileRequest::kCreate),
          0, 0, 0, 0,  // folder ID (patched at runtime)
          0, 0, 0, 0,  // reply endpoint ID (patched at runtime)
          0, 0, 0, 0,  // offset
          8, 'b', 'o', 'o', 't', '.', 'l', 'o', 'g'};
      const uint8_t file_read[19] = {
          kFileProtocolVersion,
          static_cast<uint8_t>(kFileReadRequestId),
          static_cast<uint8_t>(kFileReadRequestId >> 8),
          static_cast<uint8_t>(kFileReadRequestId >> 16),
          static_cast<uint8_t>(kFileReadRequestId >> 24),
          static_cast<uint8_t>(FileRequest::kRead),
          0, 0, 0, 0,  // file ID (patched at runtime)
          0, 0, 0, 0,  // reply endpoint ID (patched at runtime)
          0, 0, 0, 0,  // offset
          0};
      uint8_t* file_buffer = reinterpret_cast<uint8_t*>(file_request_page);
      for (uint32_t index = 0; index < sizeof(file_lookup); ++index)
        file_buffer[index] = file_lookup[index];
      for (uint32_t index = 0; index < sizeof(file_write); ++index)
        file_buffer[64 + index] = file_write[index];
      for (uint32_t index = 0; index < sizeof(file_create); ++index)
        file_buffer[128 + index] = file_create[index];
      for (uint32_t index = 0; index < sizeof(file_read); ++index)
        file_buffer[192 + index] = file_read[index];
    }
    for (uint32_t index = 0; index < user_code_sizes[process_index]; ++index)
      reinterpret_cast<uint8_t*>(code_page)[index] = user_codes[process_index][index];
    if (MapPageInAddressSpace(info.address_space_root, kUserEntry, code_page,
                              kPageWritable | kPageUser) != MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root,
                              stack_tops[process_index] - kPageSize,
                              stack_page, kPageWritable | kPageUser) !=
            MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root, kSendBuffer, send_page,
                              kPageWritable | kPageUser) != MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root, kReceiveBuffer,
                              receive_page, kPageWritable | kPageUser) !=
            MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root, kScratch,
                              scratch_page, kPageWritable | kPageUser) !=
            MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root, kStartupInfo,
                              startup_page, kPageWritable | kPageUser) !=
            MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root, kFolderRequestBuffer,
                              folder_request_page,
                              kPageWritable | kPageUser) != MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root, kFileRequestBuffer,
                              file_request_page,
                              kPageWritable | kPageUser) != MemoryStatus::kOk) {
      Panic("user process mapping failed");
    }
    if (g_launcher.Launch(processes[process_index], kUserEntry,
                          stack_tops[process_index], kStartupInfo,
                          KernelProcessMemoryWriter(), discovery_endpoint) !=
        ProcessStatus::kOk) {
      Panic("user process launch failed");
    }
  }

  const ProcessId first_scheduled = g_scheduler.ScheduleNext();
  ProcessInfo first_info{};
  if (first_scheduled == 0 ||
      !g_processes.Get(first_scheduled, &first_info)) {
    Panic("initial process scheduling failed");
  }
  g_current_process = first_scheduled;
  if (first_info.privilege == Privilege::kKernel) {
    KernelContext context{};
    if (!g_processes.GetKernelContext(first_scheduled, &context))
      Panic("kernel service process has no context");
    WriteSerialLine("OOOS: kernel service process scheduled");
    RestoreKernelContext(&context);
  }
  WriteSerialLine("OOOS: entering user-mode process");
  EnterUserMode(first_info.address_space_root, kUserEntry,
                first_info.user_context.rsp,
                first_info.user_context.registers[8]);
}

}  // namespace

bool UserRangeAccessible(ProcessId process_id, uint64_t address,
                         uint64_t length, bool writable) {
  ProcessInfo info{};
  if (!g_processes.Get(process_id, &info)) return false;
  if (length == 0) return true;
  const uint64_t last = address + length - 1;
  if (last < address || last >= (1ULL << 47)) return false;
  for (uint64_t page = address & ~(kPageSize - 1); page <= last;
       page += kPageSize) {
    uint64_t physical = 0;
    uint64_t flags = 0;
    if (!TranslatePageInAddressSpace(info.address_space_root, page, &physical,
                                     &flags)) {
      return false;
    }
    if ((flags & kPageUser) == 0) {
      return false;
    }
    if (writable && (flags & kPageWritable) == 0) {
      return false;
    }
    if (page > UINT64_MAX - kPageSize) break;
  }
  return true;
}

bool UserRangeMapped(ProcessId process_id, uint64_t address, uint64_t length) {
  return UserRangeAccessible(process_id, address, length, false);
}

bool UserRangeWritable(ProcessId process_id, uint64_t address,
                       uint64_t length) {
  return UserRangeAccessible(process_id, address, length, true);
}

bool KernelExpandUserHeap(void*, ObjectId process, uint64_t size,
                          uint64_t* out_base) {
  constexpr uint64_t kMaximumExpansion = 64 * 1024 * 1024;
  if (out_base == nullptr || size == 0 || size > kMaximumExpansion ||
      size > UINT64_MAX - (kPageSize - 1)) {
    return false;
  }
  ProcessInfo info{};
  if (!g_processes.Get(process, &info) ||
      info.privilege != Privilege::kUser || info.user_heap_end == 0) {
    return false;
  }
  const uint64_t mapped_size =
      (size + kPageSize - 1) & ~(kPageSize - 1);
  const uint64_t first = info.user_heap_end;
  if (first >= info.user_heap_limit ||
      mapped_size > info.user_heap_limit - first) {
    return false;
  }
  const uint64_t new_end = first + mapped_size;
  uint64_t mapped_pages = 0;
  for (uint64_t address = first; address < new_end; address += kPageSize) {
    const uint64_t page = AllocatePage();
    if (page == 0 ||
        MapPageInAddressSpace(info.address_space_root, address, page,
                              kPageWritable | kPageUser) != MemoryStatus::kOk) {
      if (page != 0) (void)FreePage(page);
      for (uint64_t rollback = 0; rollback < mapped_pages; ++rollback) {
        const uint64_t mapped_address = first + rollback * kPageSize;
        uint64_t physical = 0;
        if (TranslatePageInAddressSpace(info.address_space_root,
                                        mapped_address, &physical) &&
            UnmapPageInAddressSpace(info.address_space_root, mapped_address) ==
                MemoryStatus::kOk) {
          (void)FreePage(physical);
        }
      }
      return false;
    }
    ++mapped_pages;
  }
  if (g_processes.AdvanceUserHeap(process, new_end) != ProcessStatus::kOk) {
    for (uint64_t rollback = 0; rollback < mapped_pages; ++rollback) {
      const uint64_t mapped_address = first + rollback * kPageSize;
      uint64_t physical = 0;
      if (TranslatePageInAddressSpace(info.address_space_root, mapped_address,
                                      &physical) &&
          UnmapPageInAddressSpace(info.address_space_root, mapped_address) ==
              MemoryStatus::kOk) {
        (void)FreePage(physical);
      }
    }
    return false;
  }
  *out_base = first;
  return true;
}

uint64_t MessageStatusValue(MessageStatus status) {
  return static_cast<uint64_t>(status);
}

void SaveUserContext(const uint64_t* registers, const uint64_t* frame,
                     ProcessId process_id) {
  ProcessInfo::UserContext context{};
  for (uint32_t index = 0; index < 15; ++index) {
    context.registers[index] = registers[index];
  }
  context.rip = frame[0];
  context.cs = frame[1];
  context.rflags = frame[2];
  context.rsp = frame[3];
  context.ss = frame[4];
  context.valid = true;
  if (g_processes.SetUserContext(process_id, context) != ProcessStatus::kOk) {
    Panic("unable to save user process context");
  }
}

void InstallUserContext(uint64_t* registers, uint64_t* frame,
                        ProcessId next_process) {
  ProcessInfo next_info{};
  ProcessInfo::UserContext next_context{};
  if (next_process == 0 || !g_processes.Get(next_process, &next_info)) {
    Panic("scheduler found no resumable process");
  }
  if (next_info.privilege == Privilege::kKernel) {
    KernelContext kernel_context{};
    if (!g_processes.GetKernelContext(next_process, &kernel_context))
      Panic("kernel service process has no context");
    (void)registers;
    (void)frame;
    g_current_process = next_process;
    RestoreKernelContext(&kernel_context);
  }
  if (!g_processes.GetUserContext(next_process, &next_context)) {
    Panic("scheduler found no resumable process");
  }
  for (uint32_t index = 0; index < 15; ++index) {
    registers[index] = next_context.registers[index];
  }
  frame[0] = next_context.rip;
  frame[1] = next_context.cs;
  frame[2] = next_context.rflags;
  frame[3] = next_context.rsp;
  frame[4] = next_context.ss;
  g_current_process = next_process;
  ActivateAddressSpace(next_info.address_space_root);
}

void SetUserResult(ProcessId process_id, uint64_t result) {
  if (g_processes.SetWakeResult(process_id, result) != ProcessStatus::kOk) {
    Panic("message waiter has no saved context");
  }
}

void ApplyMessageWakes(const WakeList& wakes) {
  if (wakes.Overflowed()) Panic("message wake list overflow");
  if (wakes.Count() == 0) return;
  for (uint32_t index = 0; index < wakes.Count(); ++index) {
    const MessageWake& wake = wakes.At(index);
    if (wake.process == 0 || wake.process == g_current_process) continue;
    SetUserResult(wake.process, MessageStatusValue(wake.status));
    if (g_scheduler.Wake(wake.process) != ProcessStatus::kOk) {
      Panic("unable to wake message waiter");
    }
  }
  WriteSerialLine("OOOS: native message waiter awakened");
}

void WakeExpiredSleepers() {
  ProcessId process = 0;
  while (g_sleep_queue.PopExpired(TimerMilliseconds(), &process)) {
    SetUserResult(process, MessageStatusValue(MessageStatus::kOk));
    if (g_scheduler.Wake(process) != ProcessStatus::kOk)
      Panic("unable to wake sleeping user process");
  }
}

void SwitchUserProcess(uint64_t* registers, uint64_t* frame,
                       ProcessId previous_process) {
  SaveUserContext(registers, frame, previous_process);
  if (g_processes.SetState(previous_process, ProcessState::kRunnable) !=
      ProcessStatus::kOk) {
    Panic("unable to save user process context");
  }
  const ProcessId next_process = g_scheduler.ScheduleNext();
  InstallUserContext(registers, frame, next_process);
  WriteSerialLine("OOOS: user syscall returned to process");
  WriteSerialLine("OOOS: user process context switched");
}

void BlockAndSwitchUserProcess(uint64_t* registers, uint64_t* frame,
                               ProcessId previous_process) {
  SaveUserContext(registers, frame, previous_process);
  if (g_scheduler.Block(previous_process) != ProcessStatus::kOk)
    Panic("unable to block waiting user process");
  const ProcessId next_process = g_scheduler.ScheduleNext();
  InstallUserContext(registers, frame, next_process);
  WriteSerialLine("OOOS: user process blocked waiting");
}

void ReportLibcSmokeExit(ProcessId process_id, uint32_t exit_status) {
  if (process_id != g_libc_smoke_process) return;
  if (exit_status != 0) Panic("userspace libc smoke returned failure status");
  WriteSerialLine("OOOS: userspace libc startup smoke passed");
  g_libc_smoke_process = 0;
}

void ExitUserProcess(uint64_t* registers, uint64_t* frame,
                     ProcessId process_id) {
  if (process_id == g_keyboard_process) {
    WriteSerialLine("OOOS: ring-3 keyboard service exited; input unavailable");
    g_keyboard_process = 0;
  }
  if (process_id == g_ps2_keyboard_process) {
    WriteSerialLine("OOOS: ring-3 PS/2 driver exited; input unavailable");
    g_ps2_keyboard_process = 0;
  }
  (void)g_sleep_queue.Remove(process_id);
  const uint32_t exit_status = static_cast<uint32_t>(registers[8]);
  if (g_processes.SetExitStatus(process_id, exit_status) != ProcessStatus::kOk)
    Panic("unable to store user process exit status");
  WakeList wakes;
  const uint32_t service_count =
      g_boot_services.ProcessExited(process_id, exit_status);
  const bool dma_cleanup_safe = ReleaseProcessDmaPages(process_id);
  g_messages.DestroyProcess(process_id, &wakes);
  ApplyMessageWakes(wakes);
  if (g_scheduler.Exit(process_id) != ProcessStatus::kOk)
    Panic("unable to exit user process");
  const ProcessId next_process = g_scheduler.ScheduleNext();
  ProcessInfo next_info{};
  if (next_process == 0 || !g_processes.Get(next_process, &next_info))
    Panic("scheduler found no resumable process");
  if (next_info.privilege == Privilege::kKernel) {
    KernelContext kernel_context{};
    if (!g_processes.GetKernelContext(next_process, &kernel_context))
      Panic("kernel service process has no context");
    // Switch away first, then free the old address space from the new one.
    ActivateAddressSpace(next_info.address_space_root);
    if (dma_cleanup_safe) {
      if (g_processes.Destroy(process_id) != ProcessStatus::kOk)
        Panic("unable to destroy user process");
    } else {
      WriteSerialLine("OOOS: retaining address space after DMA teardown failure");
    }
    ReleaseProcessDmaPages(process_id);
    ReportLibcSmokeExit(process_id, exit_status);
    if (process_id == g_disk_demo_child_process) {
      if (exit_status != 0) {
        WriteSerialLine("OOOS: disk ELF console child status:");
        WriteSerialHex(exit_status);
        Panic("disk console demo child returned failure");
      }
      WriteSerialLine("OOOS: disk ELF child exited successfully");
      g_disk_demo_child_process = 0;
    }
    if (process_id == g_module_smoke_process) {
      if (service_count != 0)
        Panic("unexpected kernel service registration on module exit");
      WriteSerialLine("OOOS: process exit notification sent to discovery");
      WriteSerialLine("OOOS: module ABI smoke process exited");
      g_module_smoke_process = 0;
      if (!LaunchKeyboardServices())
        Panic("unable to launch ring-3 keyboard services");
      LaunchLibcSmokeApplication();
    } else {
      if (process_id == g_module_echo_client) {
        WriteSerialLine("OOOS: ring-3 module echo passed");
        g_module_echo_client = 0;
      }
      WriteSerialLine("OOOS: user process exited");
    }
    g_current_process = next_process;
    RestoreKernelContext(&kernel_context);
  }
  InstallUserContext(registers, frame, next_process);
  // Destroy the old address space only after switching away from it.
  if (dma_cleanup_safe) {
    if (g_processes.Destroy(process_id) != ProcessStatus::kOk)
      Panic("unable to destroy user process");
  } else {
    WriteSerialLine("OOOS: retaining address space after DMA teardown failure");
  }
  ReleaseProcessDmaPages(process_id);
  ReportLibcSmokeExit(process_id, exit_status);
  if (process_id == g_module_smoke_process) {
    if (service_count != 0)
      Panic("unexpected kernel service registration on module exit");
    WriteSerialLine("OOOS: process exit notification sent to discovery");
    WriteSerialLine("OOOS: module ABI smoke process exited");
    g_module_smoke_process = 0;
    if (!LaunchKeyboardServices())
      Panic("unable to launch ring-3 keyboard services");
    LaunchLibcSmokeApplication();
  } else {
    if (process_id == g_module_echo_client) {
      WriteSerialLine("OOOS: ring-3 module echo passed");
      g_module_echo_client = 0;
    }
    WriteSerialLine("OOOS: user process exited");
  }
}

void WriteRejectionMarker(MessageStatus status) {
  switch (status) {
    case MessageStatus::kInvalidMessage:
      WriteSerialLine("OOOS: syscall rejected invalid message");
      break;
    case MessageStatus::kPermissionDenied:
      WriteSerialLine("OOOS: syscall rejected permission");
      break;
    case MessageStatus::kInvalidHandle:
      WriteSerialLine("OOOS: syscall rejected invalid handle");
      break;
    case MessageStatus::kClosedHandle:
      WriteSerialLine("OOOS: syscall rejected closed handle");
      break;
    case MessageStatus::kInvalidSyscallNumber:
      WriteSerialLine("OOOS: syscall rejected unknown syscall");
      break;
    default:
      break;
  }
}

extern "C" void SyscallDispatch(uint64_t* registers, uint64_t* frame) {
  if (registers == nullptr || frame == nullptr || (frame[1] & 3) != 3 ||
      g_current_process == 0) {
    Panic("invalid user syscall frame");
  }
  FreePendingKernelStacks();
  PumpKernelEvents();
  WriteSerialLine("OOOS: user syscall dispatched");
  // Push order in user_syscall_stub makes rax registers[14], rdi [8],
  // rsi [9], rdx [12], r10 [5], r8 [7], and r9 [6].
  const NativeSyscall call = static_cast<NativeSyscall>(registers[14]);
  const ProcessId caller = g_current_process;
  if (call == NativeSyscall::kYield) {
    registers[14] = MessageStatusValue(MessageStatus::kOk);
    SwitchUserProcess(registers, frame, caller);
    return;
  }
  if (call == NativeSyscall::kExit) {
    ExitUserProcess(registers, frame, caller);
    return;
  }
  if (call == NativeSyscall::kSleepMilliseconds) {
    const uint64_t milliseconds = registers[8];
    const uint64_t now = TimerMilliseconds();
    MessageStatus status = MessageStatus::kOk;
    if (milliseconds > kMaximumSleepMilliseconds ||
        milliseconds > UINT64_MAX - now) {
      status = MessageStatus::kInvalidMessage;
    } else if (milliseconds != 0) {
      const SleepQueueStatus queued =
          g_sleep_queue.Add(caller, now + milliseconds);
      if (queued == SleepQueueStatus::kFull)
        status = MessageStatus::kQueueFull;
      else if (queued != SleepQueueStatus::kOk)
        status = MessageStatus::kInvalidMessage;
    }
    if (status != MessageStatus::kOk) {
      registers[14] = MessageStatusValue(status);
      WriteRejectionMarker(status);
      return;
    }
    if (milliseconds == 0) {
      registers[14] = MessageStatusValue(MessageStatus::kOk);
      return;
    }
    BlockAndSwitchUserProcess(registers, frame, caller);
    return;
  }
  if (call == NativeSyscall::kRegisterFilesystemService) {
    const EndpointId endpoint = static_cast<EndpointId>(registers[8]);
    const MessageStatus status = RegisterFilesystemService(caller, endpoint);
    registers[14] = MessageStatusValue(status);
    if (status != MessageStatus::kOk) WriteRejectionMarker(status);
    return;
  }
  if (call == NativeSyscall::kRegisterBlockService) {
    const EndpointId endpoint = static_cast<EndpointId>(registers[8]);
    const Handle device_handle = static_cast<Handle>(registers[9]);
    const MessageStatus status =
        RegisterBlockService(caller, endpoint, device_handle);
    registers[14] = MessageStatusValue(status);
    if (status != MessageStatus::kOk) WriteRejectionMarker(status);
    return;
  }
  const SyscallOutcome outcome = g_syscalls.Dispatch(caller, registers);
  ApplyMessageWakes(outcome.wakes);
  if (call == NativeSyscall::kSend) {
    PumpBootImageCapability();
    PumpVgaTextCapability();
  }
  if (outcome.blocked) {
    registers[14] = MessageStatusValue(outcome.status);
    BlockAndSwitchUserProcess(registers, frame, caller);
    return;
  }
  registers[14] = MessageStatusValue(outcome.status);
  if (outcome.status == MessageStatus::kOk) {
    if (call == NativeSyscall::kSend)
      WriteSerialLine("OOOS: native message send completed");
    else if (call == NativeSyscall::kReceive)
      WriteSerialLine("OOOS: native message receive completed");
  } else {
    WriteRejectionMarker(outcome.status);
  }
  if (call == NativeSyscall::kPoll)
    WriteSerialLine("OOOS: native message poll dispatched");
}

extern "C" void TimerInterrupt(uint64_t* frame) {
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x20)),
                   "Nd"(static_cast<uint16_t>(0x20)));
  TimerTick();
  WakeExpiredSleepers();
  FreePendingKernelStacks();
  if (frame == nullptr) return;
  if ((frame[1] & 3) != 3) {
    // A ring-0 service thread may be inside a VFS or registry operation.
    // Defer restarts to the thread's next yield or block point.
    g_service_poll_pending = true;
    return;
  }
  if (g_kernel_events.PendingCount() != 0) PumpKernelEvents();
  if (g_current_process == 0) return;
  g_boot_lifecycle.Poll();
  const ProcessId previous_process = g_current_process;
  uint64_t* registers = frame - 15;
  SaveUserContext(registers, frame, previous_process);
  if (g_processes.SetState(previous_process, ProcessState::kRunnable) !=
      ProcessStatus::kOk) {
    Panic("unable to save timer-preempted context");
  }
  const ProcessId next_process = g_scheduler.ScheduleNext();
  InstallUserContext(registers, frame, next_process);
  static uint32_t preemption_count = 0;
  if (preemption_count++ < 2) {
    WriteSerialLine("OOOS: timer preempted user process");
  }
}

extern "C" void kmain(uint32_t multiboot_magic,
                       uint32_t multiboot_info_address) {
  InitializeSerial();
  const BootInfo boot_info =
      ValidateBootInfo(multiboot_magic, multiboot_info_address);

  WriteSerialLine("OOOS: C++20 kernel entry reached");
  WriteSerialLine("OOOS: Multiboot information validated");
  if ((boot_info.multiboot_info->flags & kMultibootFlagMemoryInfo) != 0) {
    WriteSerialLine("OOOS: conventional memory information available");
  }
  if (!RunBootInfoSmokeTest()) {
    Panic("boot information smoke test failed");
  }
  WriteSerialLine("OOOS: boot information smoke test passed");
  InitializeCpuTables();
  InitializeMemory(boot_info);
  WriteSerialLine("OOOS: physical memory allocator initialized");
  const DmarParseStatus dmar_status = DiscoverDmarTable(
      ReadPhysical, nullptr, g_dmar_scratch, sizeof(g_dmar_scratch),
      &g_dmar_info);
  if (dmar_status == DmarParseStatus::kOk) {
    g_dmar_available = true;
    WriteSerialLine("OOOS: ACPI DMAR table parsed");
    if (InitializeVtdUnits()) {
      WriteSerialLine("OOOS: VT-d register unit probed");
      WriteSerialLine("OOOS: VT-d deny-all translation enabled");
      if (!DiscoverPciDevices()) {
        WriteSerialLine("OOOS: PCI scan failed");
      } else if (g_virtio_block_found) {
        const bool bars_ready = ProbeVirtioPciBars();
        if (bars_ready) {
          WriteSerialLine("OOOS: virtio PCI BAR probe and restore passed");
          for (uint32_t bar_index = 0; bar_index < 6; ++bar_index) {
            if (g_virtio_memory_bars[bar_index].size == 0) continue;
            WriteSerialHex((static_cast<uint64_t>(bar_index) << 56) |
                           (g_virtio_memory_bars[bar_index].size &
                            0x00FFFFFFFFFFFFFFULL));
          }
        } else {
          WriteSerialLine("OOOS: virtio PCI BAR probe failed");
        }
        if (bars_ready &&
            ParseVirtioPciRegions(ReadPciConfig, nullptr,
                                  g_virtio_block_device, g_virtio_memory_bars,
                                  6, g_virtio_regions, 4,
                                  &g_virtio_region_count) ==
                VirtioPciStatus::kOk) {
          g_virtio_regions_ready = true;
          WriteSerialLine("OOOS: virtio PCI capability regions validated");
          for (uint32_t index = 0; index < g_virtio_region_count; ++index) {
            const VirtioPciRegion& region = g_virtio_regions[index];
            WriteSerialHex((static_cast<uint64_t>(region.config_type) << 56) |
                           (static_cast<uint64_t>(region.bar_index) << 48) |
                           region.offset);
          }
        } else {
          WriteSerialLine("OOOS: virtio PCI capability region validation failed");
        }
        if (InstallVirtioDmaContext()) {
          g_virtio_device_ready = bars_ready && g_virtio_regions_ready;
          WriteSerialLine("OOOS: virtio block DMA context installed");
          WriteSerialHex(g_virtio_domain_id);
          WriteSerialHex(g_virtio_dma_iova);
          WriteSerialHex(g_virtio_dma_page);
        } else {
          WriteSerialLine("OOOS: virtio block DMA context setup failed");
        }
      }
    } else {
      WriteSerialLine("OOOS: VT-d register probe failed; device DMA disabled");
    }
  } else {
    WriteSerialLine("OOOS: ACPI DMAR unavailable; device DMA disabled");
  }
  if (!InitializeKernelAllocator()) {
    Panic("kernel allocator initialization failed");
  }
  WriteSerialLine("OOOS: kernel allocator initialized");
  g_messages.Initialize(KernelMessageMemory(), KernelHandleMemory(),
                        KernelMessageUserCopy());
  if (!RunMemorySmokeTest()) {
    Panic("memory mapping smoke test failed");
  }
  WriteSerialLine("OOOS: memory mapping smoke test passed");
  if (!RunAddressSpaceSmokeTest()) {
    Panic("address space teardown smoke test failed");
  }
  WriteSerialLine("OOOS: address space teardown smoke test passed");
  if (!RunCoreRuntimeSmokeTest()) {
    Panic("core runtime smoke test failed");
  }
  WriteSerialLine("OOOS: core runtime smoke test passed");
  if (!RunKernelAllocatorSmokeTest()) {
    Panic("kernel allocator smoke test failed");
  }
  WriteSerialLine("OOOS: kernel allocator smoke test passed");
  if (!RunMessageSmokeTest()) {
    Panic("message queue smoke test failed");
  }
  WriteSerialLine("OOOS: message queue smoke test passed");
  if (!RunSerializationSmokeTest()) {
    Panic("serialization smoke test failed");
  }
  WriteSerialLine("OOOS: serialization smoke test passed");
  if (!RunServiceSmokeTest()) {
    Panic("service and folder smoke test failed");
  }
  WriteSerialLine("OOOS: service and folder smoke test passed");
  WriteSerialLine("OOOS: folder protocol smoke test passed");
  if (!RunFolderServiceSmokeTest()) {
    Panic("folder service smoke test failed");
  }
  WriteSerialLine("OOOS: folder service smoke test passed");
  if (!RunFileServiceSmokeTest()) {
    Panic("file service smoke test failed");
  }
  WriteSerialLine("OOOS: file service smoke test passed");
  if (!RunCompatibilityFileSystemSmokeTest()) {
    Panic("compatibility filesystem smoke test failed");
  }
  WriteSerialLine("OOOS: compatibility filesystem smoke test passed");
  if (!RunVfsSmokeTest()) {
    Panic("VFS smoke test failed");
  }
  WriteSerialLine("OOOS: EROFS VFS smoke test passed");
  if (!RunErofsBootImageSmokeTest()) {
    Panic("EROFS boot image smoke test failed");
  }
  WriteSerialLine("OOOS: EROFS boot image smoke test passed");

  if (!RunBootServiceSmokeTest()) {
    Panic("boot service smoke test failed");
  }
  WriteSerialLine("OOOS: boot service smoke test passed");
  if (!RunServiceProcessSmokeTest()) {
    Panic("service process smoke test failed");
  }
  WriteSerialLine("OOOS: service process smoke test passed");
  if (!RunProcessSmokeTest()) {
    Panic("process and object smoke test failed");
  }
  WriteSerialLine("OOOS: process and object smoke test passed");
  InitializeTimer();
  WriteSerialLine("OOOS: kernel online");
  RunUserModeSmokeTest();
  Halt();
}

}  // namespace ooos
