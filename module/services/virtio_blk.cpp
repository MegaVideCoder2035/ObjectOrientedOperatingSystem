#include <stdint.h>

#include "ooos/block_protocol.h"
#include "ooos/discovery_protocol.h"
#include "ooos/native_syscall.h"

namespace {

constexpr uint64_t kSend =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kSend);
constexpr uint64_t kReceive =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kReceive);
constexpr uint64_t kReceiveWithSender =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kReceiveWithSender);
constexpr uint64_t kClose =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kClose);
constexpr uint64_t kExit =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kExit);
constexpr uint64_t kYield =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kYield);
constexpr uint64_t kCreateEndpoint =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kCreateEndpoint);
constexpr uint64_t kOpenSendHandle =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kOpenSendHandle);
constexpr uint64_t kOpenSendHandleWithOwner =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kOpenSendHandleWithOwner);
constexpr uint64_t kDeviceDmaAllocate =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceDmaAllocate);
constexpr uint64_t kDeviceDmaFree =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceDmaFree);
constexpr uint64_t kDevicePciConfigRead =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDevicePciConfigRead);
constexpr uint64_t kDevicePciSetBusMaster =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDevicePciSetBusMaster);
constexpr uint64_t kDeviceMmioRead =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceMmioRead);
constexpr uint64_t kDeviceMmioWrite =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceMmioWrite);
constexpr uint64_t kRegisterBlockService =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kRegisterBlockService);

constexpr uint32_t kStartupInfoVersion = 3;
constexpr uint32_t kStartupInfoHeaderBytes = 12;
constexpr uint32_t kStartupInfoHandleBytes = 4;
constexpr uint32_t kQueueSize = 8;
constexpr uint64_t kDescriptorAddress = 0x803FFEE000ULL;
constexpr uint64_t kAvailableAddress = 0x803FFEF000ULL;
constexpr uint64_t kUsedAddress = 0x803FFF0000ULL;
constexpr uint64_t kScratchAddress = 0x803FFF1000ULL;
constexpr uint64_t kRequestHeaderAddress = 0x803FFF2000ULL;
constexpr uint64_t kRequestDataAddress = 0x803FFF3000ULL;
constexpr uint64_t kRequestStatusAddress = 0x803FFF4000ULL;
constexpr uint8_t kDeviceConfigRegion = 4;
constexpr uint8_t kCommonConfigRegion = 1;
constexpr uint8_t kNotifyConfigRegion = 2;
constexpr uint16_t kDescriptorNext = 1;
constexpr uint16_t kDescriptorDeviceWrites = 2;
constexpr uint32_t kVirtioBlockRead = 0;
constexpr uint32_t kVirtioBlockWrite = 1;
constexpr uint32_t kVirtioBlockFlush = 4;
constexpr uint32_t kVirtioBlockFlushFeature = 1u << 9;
constexpr uint32_t kVirtioBlockReadOnlyFeature = 1u << 5;
constexpr uint32_t kCompletionPollLimit = 10'000'000;

struct VirtqueueDescriptor {
  uint64_t address;
  uint32_t length;
  uint16_t flags;
  uint16_t next;
};

struct VirtqueueUsedElement {
  uint32_t id;
  uint32_t length;
};

static_assert(sizeof(VirtqueueDescriptor) == 16);
static_assert(sizeof(VirtqueueUsedElement) == 8);

uint8_t g_request_wire[ooos::module::kBlockMaximumMessageBytes]{};
uint8_t g_reply_wire[ooos::module::kBlockMaximumMessageBytes]{};
ooos::module::BlockRequest g_request{};
ooos::module::BlockReply g_reply{};
uint64_t g_total_blocks = 0;
uint64_t g_trusted_oofs_process = 0;
uint64_t g_descriptor_iova = 0;
uint64_t g_available_iova = 0;
uint64_t g_used_iova = 0;
uint64_t g_header_iova = 0;
uint64_t g_data_iova = 0;
uint64_t g_status_iova = 0;
uint32_t g_notify_multiplier = 0;
uint32_t g_notify_offset = 0;
uint16_t g_next_available = 0;
uint16_t g_next_used = 0;
bool g_flush_supported = false;
bool g_read_only = false;
bool g_queue_failed = false;

uint64_t Call(uint64_t number, uint64_t first = 0, uint64_t second = 0,
              uint64_t third = 0, uint64_t fourth = 0,
              uint64_t fifth = 0) {
  register uint64_t r10 __asm__("r10") = fourth;
  register uint64_t r8 __asm__("r8") = fifth;
  __asm__ volatile("int $0x80"
                   : "+a"(number)
                   : "D"(first), "S"(second), "d"(third), "r"(r10),
                     "r"(r8)
                   : "memory");
  return number;
}

uint32_t Read32(const uint8_t* bytes) {
  return static_cast<uint32_t>(bytes[0]) |
         (static_cast<uint32_t>(bytes[1]) << 8) |
         (static_cast<uint32_t>(bytes[2]) << 16) |
         (static_cast<uint32_t>(bytes[3]) << 24);
}

uint64_t Read64(const uint8_t* bytes) {
  return static_cast<uint64_t>(Read32(bytes)) |
         (static_cast<uint64_t>(Read32(bytes + 4)) << 32);
}

void ClearPage(uint64_t address) {
  volatile uint64_t* words = reinterpret_cast<volatile uint64_t*>(address);
  for (uint32_t index = 0; index < 512; ++index) words[index] = 0;
}

bool MmioRead(uint32_t device_handle, uint8_t region, uint32_t offset,
              uint8_t width, uint32_t* value) {
  return Call(kDeviceMmioRead, device_handle, region, offset, width,
              reinterpret_cast<uint64_t>(value)) == 0;
}

bool MmioWrite(uint32_t device_handle, uint8_t region, uint32_t offset,
               uint8_t width, uint32_t value) {
  return Call(kDeviceMmioWrite, device_handle, region, offset, width, value) ==
         0;
}

bool AllocateDma(uint32_t device_handle, uint64_t address, uint64_t* iova) {
  return Call(kDeviceDmaAllocate, device_handle, address,
              reinterpret_cast<uint64_t>(iova)) == 0;
}

bool FreeDma(uint32_t device_handle, uint64_t address) {
  return Call(kDeviceDmaFree, device_handle, address) == 0;
}

bool WriteCommon64(uint32_t device_handle, uint32_t offset, uint64_t value) {
  return MmioWrite(device_handle, kCommonConfigRegion, offset, 4,
                   static_cast<uint32_t>(value)) &&
         MmioWrite(device_handle, kCommonConfigRegion, offset + 4, 4,
                   static_cast<uint32_t>(value >> 32));
}

bool RegisterService(uint32_t discovery_endpoint, uint32_t service_endpoint) {
  uint32_t discovery_send = 0;
  uint32_t reply_receive = 0;
  uint32_t reply_endpoint = 0;
  if (Call(kOpenSendHandle, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send)) != 0 ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&reply_receive),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    return false;
  }

  ooos::DiscoveryRequestMessage request{};
  request.version = ooos::kDiscoveryProtocolVersion;
  request.request_id = 0x56424c01u;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = service_endpoint;
  constexpr char kName[] = "virtio-blk";
  request.name_length = sizeof(kName) - 1;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = kName[index];

  uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  if (ooos::EncodeDiscoveryRequest(request, request_wire,
                                   sizeof(request_wire), &request_length) !=
          ooos::DiscoveryProtocolStatus::kOk ||
      Call(kSend, discovery_send, reinterpret_cast<uint64_t>(request_wire),
           request_length) != 0) {
    return false;
  }

  uint8_t reply_wire[10]{};
  uint32_t reply_length = 0;
  const bool received =
      Call(kReceive, reply_receive,
           reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
           reinterpret_cast<uint64_t>(&reply_length)) == 0;
  ooos::DiscoveryReplyMessage reply{};
  const bool registered =
      received &&
      ooos::DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      reply.request_id == request.request_id &&
      reply.status == ooos::ServiceStatus::kOk &&
      reply.endpoint == service_endpoint;
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, reply_receive);
  return registered;
}

bool ReadPciConfig(uint32_t device_handle, uint16_t offset, uint8_t width,
                   uint32_t* value) {
  return Call(kDevicePciConfigRead, device_handle, offset, width,
              reinterpret_cast<uint64_t>(value)) == 0;
}

bool ReadNotifyMultiplier(uint32_t device_handle, uint32_t* multiplier) {
  uint32_t status = 0;
  uint32_t capability = 0;
  if (multiplier == nullptr || !ReadPciConfig(device_handle, 6, 2, &status) ||
      (status & (1u << 4)) == 0 ||
      !ReadPciConfig(device_handle, 0x34, 1, &capability)) {
    return false;
  }
  capability &= 0xFFu;
  for (uint32_t visited = 0; capability != 0 && visited < 48; ++visited) {
    if (capability < 0x40 || capability > 0xFC || (capability & 3u) != 0)
      return false;
    uint32_t id = 0;
    uint32_t next = 0;
    uint32_t length = 0;
    uint32_t type = 0;
    if (!ReadPciConfig(device_handle, capability, 1, &id) ||
        !ReadPciConfig(device_handle, capability + 1, 1, &next) ||
        !ReadPciConfig(device_handle, capability + 2, 1, &length) ||
        !ReadPciConfig(device_handle, capability + 3, 1, &type)) {
      return false;
    }
    if (id == 0x09 && type == kNotifyConfigRegion) {
      if (length < 20 ||
          !ReadPciConfig(device_handle, capability + 16, 4, multiplier) ||
          *multiplier == 0) {
        return false;
      }
      return true;
    }
    if (next == capability) return false;
    capability = next & 0xFFu;
  }
  return false;
}

bool InitializeDevice(uint32_t device_handle) {
  uint32_t identity = 0;
  uint32_t feature_selector = 0;
  if (Call(kDevicePciConfigRead, device_handle, 0, 4,
           reinterpret_cast<uint64_t>(&identity)) != 0 ||
      (identity & 0xFFFFu) != 0x1AF4u ||
      ((identity >> 16) != 0x1001u && (identity >> 16) != 0x1042u) ||
      !MmioRead(device_handle, kCommonConfigRegion, 0, 4,
                &feature_selector) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 0, 4, feature_selector)) {
    return false;
  }

  // Prove the kernel rejects queue rings that are not backed by this
  // process's approved DMA pages before configuring the real queue.
  if (!MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 0)) return false;
  uint32_t queue_count = 0;
  uint32_t queue_maximum = 0;
  if (!MmioRead(device_handle, kCommonConfigRegion, 18, 2, &queue_count) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 22, 2, 0) ||
      !MmioRead(device_handle, kCommonConfigRegion, 24, 2, &queue_maximum) ||
      queue_count == 0 || queue_maximum < kQueueSize) {
    return false;
  }
  constexpr uint32_t kUnownedRingBases[] = {0x400000, 0, 0x401000,
                                             0, 0x402000, 0};
  for (uint32_t index = 0; index < 6; ++index) {
    if (!MmioWrite(device_handle, kCommonConfigRegion, 32 + index * 4, 4,
                   kUnownedRingBases[index])) {
      return false;
    }
  }
  if (MmioWrite(device_handle, kCommonConfigRegion, 28, 2, 1) ||
      Call(kDevicePciSetBusMaster, device_handle, 1) == 0) {
    return false;
  }
  uint32_t command = 0;
  if (Call(kDevicePciConfigRead, device_handle, 4, 2,
           reinterpret_cast<uint64_t>(&command)) != 0 ||
      (command & 4u) != 0) {
    return false;
  }

  uint32_t status = 0;
  uint32_t feature_high = 0;
  uint32_t feature_low = 0;
  if (!MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 1) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 3) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 0, 4, 0) ||
      !MmioRead(device_handle, kCommonConfigRegion, 4, 4, &feature_low) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 0, 4, 1) ||
      !MmioRead(device_handle, kCommonConfigRegion, 4, 4, &feature_high) ||
      (feature_high & 3u) != 3u ||
      !MmioWrite(device_handle, kCommonConfigRegion, 8, 4, 0) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 12, 4,
                 feature_low & (kVirtioBlockFlushFeature |
                                kVirtioBlockReadOnlyFeature)) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 8, 4, 1) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 12, 4, 3) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 11) ||
      !MmioRead(device_handle, kCommonConfigRegion, 20, 1, &status) ||
      (status & 8u) == 0) {
    return false;
  }
  g_flush_supported = (feature_low & kVirtioBlockFlushFeature) != 0;
  g_read_only = (feature_low & kVirtioBlockReadOnlyFeature) != 0;

  if (!AllocateDma(device_handle, kDescriptorAddress, &g_descriptor_iova) ||
      !AllocateDma(device_handle, kAvailableAddress, &g_available_iova) ||
      !AllocateDma(device_handle, kUsedAddress, &g_used_iova) ||
      !AllocateDma(device_handle, kRequestHeaderAddress, &g_header_iova) ||
      !AllocateDma(device_handle, kRequestDataAddress, &g_data_iova) ||
      !AllocateDma(device_handle, kRequestStatusAddress, &g_status_iova)) {
    return false;
  }
  ClearPage(kDescriptorAddress);
  ClearPage(kAvailableAddress);
  ClearPage(kUsedAddress);
  ClearPage(kRequestHeaderAddress);
  ClearPage(kRequestDataAddress);
  ClearPage(kRequestStatusAddress);
  // Exercise allocation and revocation while bus mastering is still off.
  uint64_t scratch_iova = 0;
  if (!AllocateDma(device_handle, kScratchAddress, &scratch_iova) ||
      scratch_iova == 0 || !FreeDma(device_handle, kScratchAddress)) {
    return false;
  }
  uint32_t queue_notify_offset = 0;
  if (!MmioRead(device_handle, kCommonConfigRegion, 30, 2,
                &queue_notify_offset) ||
      !ReadNotifyMultiplier(device_handle, &g_notify_multiplier) ||
      (queue_notify_offset != 0 &&
       g_notify_multiplier > UINT32_MAX / queue_notify_offset)) {
    return false;
  }
  g_notify_offset = queue_notify_offset * g_notify_multiplier;
  if (!MmioWrite(device_handle, kCommonConfigRegion, 22, 2, 0) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 24, 2, kQueueSize) ||
      !WriteCommon64(device_handle, 32, g_descriptor_iova) ||
      !WriteCommon64(device_handle, 40, g_available_iova) ||
      !WriteCommon64(device_handle, 48, g_used_iova) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 28, 2, 1) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 15) ||
      Call(kDevicePciSetBusMaster, device_handle, 1) != 0) {
    return false;
  }
  if (Call(kDevicePciConfigRead, device_handle, 4, 2,
           reinterpret_cast<uint64_t>(&command)) != 0 ||
      (command & 4u) == 0) {
    return false;
  }

  uint32_t capacity_low = 0;
  uint32_t capacity_high = 0;
  if (!MmioRead(device_handle, kDeviceConfigRegion, 0, 4, &capacity_low) ||
      !MmioRead(device_handle, kDeviceConfigRegion, 4, 4, &capacity_high)) {
    return false;
  }
  g_total_blocks = (static_cast<uint64_t>(capacity_high) << 32) | capacity_low;
  if (g_total_blocks == 0) return false;
  return true;
}

void WriteLe32(volatile uint8_t* bytes, uint32_t value) {
  bytes[0] = static_cast<uint8_t>(value);
  bytes[1] = static_cast<uint8_t>(value >> 8);
  bytes[2] = static_cast<uint8_t>(value >> 16);
  bytes[3] = static_cast<uint8_t>(value >> 24);
}

void WriteLe64(volatile uint8_t* bytes, uint64_t value) {
  WriteLe32(bytes, static_cast<uint32_t>(value));
  WriteLe32(bytes + 4, static_cast<uint32_t>(value >> 32));
}

bool SubmitBlockRequest(uint32_t device_handle, uint32_t operation,
                        uint64_t first_block, uint32_t block_count,
                        uint32_t data_length) {
  if (g_queue_failed) return false;
  const bool is_flush = operation == kVirtioBlockFlush;
  const uint32_t transfer_bytes = block_count * 512;
  if (is_flush) {
    if (!g_flush_supported || block_count != 0 || data_length != 0)
      return false;
  } else if (block_count == 0 ||
             block_count > ooos::module::kBlockMaximumBlocksPerRequest ||
             first_block > g_total_blocks ||
             block_count > g_total_blocks - first_block ||
             transfer_bytes > ooos::module::kBlockMaximumTransferBytes) {
    return false;
  }
  if (operation == kVirtioBlockWrite) {
    if (g_read_only) return false;
    if (data_length != transfer_bytes) return false;
  } else if (operation == kVirtioBlockRead) {
    if (data_length != 0) return false;
  } else if (!is_flush) {
    return false;
  }

  volatile uint8_t* header =
      reinterpret_cast<volatile uint8_t*>(kRequestHeaderAddress);
  WriteLe32(header, operation);
  WriteLe32(header + 4, 0);
  WriteLe64(header + 8, first_block);
  volatile uint8_t* status =
      reinterpret_cast<volatile uint8_t*>(kRequestStatusAddress);
  *status = 0xFF;
  if (operation == kVirtioBlockWrite) {
    volatile uint8_t* data =
        reinterpret_cast<volatile uint8_t*>(kRequestDataAddress);
    for (uint32_t index = 0; index < data_length; ++index)
      data[index] = g_request.data[index];
  }

  volatile VirtqueueDescriptor* descriptors =
      reinterpret_cast<volatile VirtqueueDescriptor*>(kDescriptorAddress);
  descriptors[0].address = g_header_iova;
  descriptors[0].length = 16;
  descriptors[0].flags = kDescriptorNext;
  descriptors[0].next = 1;
  if (is_flush) {
    descriptors[1].address = g_status_iova;
    descriptors[1].length = 1;
    descriptors[1].flags = kDescriptorDeviceWrites;
    descriptors[1].next = 0;
  } else {
    descriptors[1].address = g_data_iova;
    descriptors[1].length = transfer_bytes;
    descriptors[1].flags =
        kDescriptorNext |
        (operation == kVirtioBlockRead ? kDescriptorDeviceWrites : 0);
    descriptors[1].next = 2;
    descriptors[2].address = g_status_iova;
    descriptors[2].length = 1;
    descriptors[2].flags = kDescriptorDeviceWrites;
    descriptors[2].next = 0;
  }

  volatile uint16_t* available_index =
      reinterpret_cast<volatile uint16_t*>(kAvailableAddress + 2);
  volatile uint16_t* available_ring =
      reinterpret_cast<volatile uint16_t*>(kAvailableAddress + 4);
  available_ring[g_next_available % kQueueSize] = 0;
  __asm__ volatile("mfence" : : : "memory");
  ++g_next_available;
  *available_index = g_next_available;
  __asm__ volatile("mfence" : : : "memory");
  if (!MmioWrite(device_handle, kNotifyConfigRegion, g_notify_offset, 2, 0)) {
    g_queue_failed = true;
    return false;
  }

  volatile uint16_t* used_index =
      reinterpret_cast<volatile uint16_t*>(kUsedAddress + 2);
  uint32_t spins = 0;
  while (*used_index == g_next_used &&
         spins < kCompletionPollLimit) {
    ++spins;
    if ((spins & 0x3FFu) == 0 && Call(kYield) != 0) {
      g_queue_failed = true;
      return false;
    }
  }
  if (*used_index != static_cast<uint16_t>(g_next_used + 1)) {
    g_queue_failed = true;
    return false;
  }
  __asm__ volatile("mfence" : : : "memory");
  volatile const VirtqueueUsedElement* used_ring =
      reinterpret_cast<volatile const VirtqueueUsedElement*>(kUsedAddress + 4);
  const uint32_t completed_id = used_ring[g_next_used % kQueueSize].id;
  const uint32_t completed_length =
      used_ring[g_next_used % kQueueSize].length;
  const uint32_t expected_length =
      operation == kVirtioBlockRead ? transfer_bytes + 1 : 1;
  if (completed_id != 0 || completed_length != expected_length) {
    g_queue_failed = true;
    return false;
  }
  ++g_next_used;
  if (*status != 0) return false;
  if (operation == kVirtioBlockRead) {
    volatile const uint8_t* data =
        reinterpret_cast<volatile const uint8_t*>(kRequestDataAddress);
    for (uint32_t index = 0; index < transfer_bytes; ++index)
      g_reply.data[index] = data[index];
  }
  g_reply.transferred_bytes = is_flush ? 0 : transfer_bytes;
  return true;
}

void HandleRequest(uint32_t device_handle, const uint8_t* wire,
                   uint32_t length, uint64_t sender) {
  if (ooos::module::DecodeBlockRequest(wire, length, &g_request) !=
      ooos::module::BlockProtocolStatus::kOk) {
    return;
  }
  uint32_t reply_send = UINT32_MAX;
  uint64_t reply_owner = 0;
  if (Call(kOpenSendHandleWithOwner, g_request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send),
           reinterpret_cast<uint64_t>(&reply_owner)) != 0 ||
      reply_owner != sender) {
    if (reply_send != UINT32_MAX) (void)Call(kClose, reply_send);
    return;
  }

  g_reply = ooos::module::BlockReply{};
  g_reply.version = ooos::module::kBlockProtocolVersion;
  g_reply.request_id = g_request.request_id;
  g_reply.status = ooos::module::BlockStatus::kIoError;
  if (sender != g_trusted_oofs_process) {
    g_reply.status = ooos::module::BlockStatus::kPermissionDenied;
  } else if (g_request.operation == ooos::module::BlockOperation::kGeometry) {
    g_reply.status = ooos::module::BlockStatus::kOk;
    g_reply.block_size = 512;
    g_reply.total_blocks = g_total_blocks;
  } else if (g_request.operation == ooos::module::BlockOperation::kRead ||
             g_request.operation == ooos::module::BlockOperation::kWrite ||
             g_request.operation == ooos::module::BlockOperation::kFlush) {
    uint32_t operation = kVirtioBlockRead;
    if (g_request.operation == ooos::module::BlockOperation::kWrite)
      operation = kVirtioBlockWrite;
    else if (g_request.operation == ooos::module::BlockOperation::kFlush)
      operation = kVirtioBlockFlush;
    if (operation == kVirtioBlockWrite && g_read_only) {
      g_reply.status = ooos::module::BlockStatus::kReadOnly;
    } else if (operation == kVirtioBlockFlush && !g_flush_supported) {
      g_reply.status = ooos::module::BlockStatus::kUnsupported;
    } else if (operation != kVirtioBlockFlush &&
               (g_request.block_count == 0 ||
                g_request.block_count >
                    ooos::module::kBlockMaximumBlocksPerRequest)) {
      g_reply.status = ooos::module::BlockStatus::kInvalidRequest;
    } else if (operation != kVirtioBlockFlush &&
               (g_request.first_block > g_total_blocks ||
                g_request.block_count >
                    g_total_blocks - g_request.first_block)) {
      g_reply.status = ooos::module::BlockStatus::kOutOfRange;
    } else if ((operation == kVirtioBlockWrite &&
                g_request.data_length != g_request.block_count * 512) ||
               (operation == kVirtioBlockRead &&
                g_request.data_length != 0)) {
      g_reply.status = ooos::module::BlockStatus::kInvalidRequest;
    } else if (SubmitBlockRequest(device_handle, operation,
                                  g_request.first_block, g_request.block_count,
                                  g_request.data_length)) {
      g_reply.status = ooos::module::BlockStatus::kOk;
      g_reply.block_size = 512;
      g_reply.total_blocks = g_total_blocks;
    }
  }
  uint32_t reply_length = 0;
  if (ooos::module::EncodeBlockReply(g_reply, g_reply_wire,
                                     sizeof(g_reply_wire), &reply_length) ==
      ooos::module::BlockProtocolStatus::kOk) {
    (void)Call(kSend, reply_send, reinterpret_cast<uint64_t>(g_reply_wire),
               reply_length);
  }
  (void)Call(kClose, reply_send);
}

[[noreturn]] void Fail() {
  (void)Call(kExit);
  for (;;) __asm__ volatile("pause");
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr ||
      Read32(startup_info) != kStartupInfoVersion ||
      Read32(startup_info + 4) != 1 || Read32(startup_info + 8) == 0) {
    Fail();
  }
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  const uint32_t device_handle = Read32(startup_info + 12);
  g_trusted_oofs_process = Read64(
      startup_info + kStartupInfoHeaderBytes + kStartupInfoHandleBytes);
  if (g_trusted_oofs_process == 0) Fail();
  uint32_t receive_handle = 0;
  uint32_t service_endpoint = 0;
  if (!InitializeDevice(device_handle) ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&receive_handle),
           reinterpret_cast<uint64_t>(&service_endpoint)) != 0 ||
      Call(kRegisterBlockService, service_endpoint, device_handle) != 0 ||
      !RegisterService(discovery_endpoint, service_endpoint)) {
    Fail();
  }

  for (;;) {
    uint32_t request_length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, receive_handle,
             reinterpret_cast<uint64_t>(g_request_wire),
             sizeof(g_request_wire),
             reinterpret_cast<uint64_t>(&request_length),
             reinterpret_cast<uint64_t>(&sender)) != 0) {
      Fail();
    }
    HandleRequest(device_handle, g_request_wire, request_length, sender);
  }
}
