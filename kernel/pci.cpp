#include "ooos/pci.h"

namespace ooos {
namespace {

constexpr uint32_t kAbsentVendor = 0xFFFF;
constexpr uint8_t kFunctionCount = 8;
constexpr uint8_t kDeviceCount = 32;
constexpr uint16_t kBusCount = 256;

PciScanStatus ReadDevice(PciConfigRead read_config, void* context,
                         uint8_t bus, uint8_t device, uint8_t function,
                         PciDeviceInfo* info, bool* present) {
  uint32_t identity = 0;
  if (!read_config(context, bus, device, function, 0, &identity)) {
    return PciScanStatus::kConfigReadFailed;
  }
  const uint16_t vendor = static_cast<uint16_t>(identity);
  if (vendor == kAbsentVendor || vendor == 0) {
    *present = false;
    return PciScanStatus::kOk;
  }

  uint32_t class_revision = 0;
  uint32_t header = 0;
  if (!read_config(context, bus, device, function, 8, &class_revision) ||
      !read_config(context, bus, device, function, 12, &header)) {
    return PciScanStatus::kConfigReadFailed;
  }
  *info = PciDeviceInfo{
      bus,
      device,
      function,
      static_cast<uint8_t>((header >> 16) & 0xFF),
      static_cast<uint8_t>((class_revision >> 8) & 0xFF),
      static_cast<uint8_t>((class_revision >> 16) & 0xFF),
      static_cast<uint8_t>((class_revision >> 24) & 0xFF),
      vendor,
      static_cast<uint16_t>(identity >> 16),
  };
  *present = true;
  return PciScanStatus::kOk;
}

}  // namespace

PciScanStatus ScanPciDevices(PciConfigRead read_config, void* context,
                             PciDeviceInfo* devices, uint32_t capacity,
                             uint32_t* device_count) {
  if (read_config == nullptr || devices == nullptr || device_count == nullptr ||
      capacity == 0) {
    return PciScanStatus::kInvalidArgument;
  }
  *device_count = 0;
  for (uint16_t bus_index = 0; bus_index < kBusCount; ++bus_index) {
    const uint8_t bus = static_cast<uint8_t>(bus_index);
    for (uint8_t device = 0; device < kDeviceCount; ++device) {
      PciDeviceInfo info{};
      bool present = false;
      PciScanStatus status = ReadDevice(read_config, context, bus, device, 0,
                                        &info, &present);
      if (status != PciScanStatus::kOk) return status;
      if (!present) continue;
      if (*device_count == capacity) return PciScanStatus::kCapacityExceeded;
      devices[(*device_count)++] = info;
      if ((info.header_type & 0x80) == 0) continue;
      for (uint8_t function = 1; function < kFunctionCount; ++function) {
        status = ReadDevice(read_config, context, bus, device, function, &info,
                            &present);
        if (status != PciScanStatus::kOk) return status;
        if (!present) continue;
        if (*device_count == capacity) return PciScanStatus::kCapacityExceeded;
        devices[(*device_count)++] = info;
      }
    }
  }
  return PciScanStatus::kOk;
}

bool DecodePciMemoryBar(uint32_t original_low, uint32_t original_high,
                        uint32_t mask_low, uint32_t mask_high,
                        PciMemoryBar* bar) {
  if (bar == nullptr || (original_low & 1u) != 0) return false;
  const uint32_t type = (original_low >> 1) & 3u;
  if (type != 0 && type != 2) return false;
  const bool address_64_bit = type == 2;
  const uint64_t base = address_64_bit
                            ? (static_cast<uint64_t>(original_high) << 32) |
                                  (original_low & 0xFFFFFFF0u)
                            : original_low & 0xFFFFFFF0u;
  const uint64_t mask = address_64_bit
                            ? (static_cast<uint64_t>(mask_high) << 32) |
                                  (mask_low & 0xFFFFFFF0u)
                            : mask_low & 0xFFFFFFF0u;
  const uint64_t size = address_64_bit ? (~mask + 1)
                                       : ((~mask + 1) & 0xFFFFFFFFULL);
  if (size == 0 || (size & (size - 1)) != 0 || (base & (size - 1)) != 0 ||
      base > UINT64_MAX - size) {
    return false;
  }
  *bar = PciMemoryBar{base, size, address_64_bit};
  return true;
}

VirtioPciStatus ParseVirtioPciRegions(PciConfigRead read_config, void* context,
                                      const PciDeviceInfo& device,
                                      const PciMemoryBar* bars,
                                      uint32_t bar_count,
                                      VirtioPciRegion* regions,
                                      uint32_t capacity,
                                      uint32_t* region_count) {
  if (read_config == nullptr || bars == nullptr || bar_count != 6 ||
      regions == nullptr || capacity < 4 || region_count == nullptr) {
    return VirtioPciStatus::kInvalidArgument;
  }
  *region_count = 0;
  uint32_t status = 0;
  uint32_t pointer_word = 0;
  if (!read_config(context, device.bus, device.device, device.function, 4,
                   &status) ||
      !read_config(context, device.bus, device.device, device.function, 0x34,
                   &pointer_word)) {
    return VirtioPciStatus::kConfigReadFailed;
  }
  if ((status & (1u << 20)) == 0) return VirtioPciStatus::kUnsupported;

  uint8_t pointer = static_cast<uint8_t>(pointer_word);
  bool visited[64]{};
  bool found[5]{};
  uint32_t steps = 0;
  while (pointer != 0) {
    if (pointer < 0x40 || pointer > 0xFC || (pointer & 3u) != 0 ||
        visited[pointer >> 2] || ++steps > 48) {
      return VirtioPciStatus::kMalformed;
    }
    visited[pointer >> 2] = true;
    uint32_t header = 0;
    if (!read_config(context, device.bus, device.device, device.function,
                     pointer, &header)) {
      return VirtioPciStatus::kConfigReadFailed;
    }
    const uint8_t next = static_cast<uint8_t>(header >> 8);
    const uint8_t capability_length = static_cast<uint8_t>(header >> 16);
    const uint8_t config_type = static_cast<uint8_t>(header >> 24);
    if (static_cast<uint8_t>(header) == 0x09 && config_type >= 1 &&
        config_type <= 4) {
      if (capability_length < 16 ||
          static_cast<uint16_t>(pointer) + capability_length > 256) {
        return VirtioPciStatus::kMalformed;
      }
      if (found[config_type]) return VirtioPciStatus::kMalformed;
      uint32_t bar_word = 0;
      uint32_t offset = 0;
      uint32_t length = 0;
      if (!read_config(context, device.bus, device.device, device.function,
                       static_cast<uint8_t>(pointer + 4), &bar_word) ||
          !read_config(context, device.bus, device.device, device.function,
                       static_cast<uint8_t>(pointer + 8), &offset) ||
          !read_config(context, device.bus, device.device, device.function,
                       static_cast<uint8_t>(pointer + 12), &length)) {
        return VirtioPciStatus::kConfigReadFailed;
      }
      const uint8_t bar_index = static_cast<uint8_t>(bar_word);
      if (bar_index >= bar_count || length == 0) {
        return VirtioPciStatus::kMalformed;
      }
      if (bars[bar_index].size == 0 || offset > bars[bar_index].size ||
          length > bars[bar_index].size - offset) {
        return VirtioPciStatus::kBarOutOfRange;
      }
      uint32_t notify_multiplier = 0;
      if (config_type == 2) {
        if (capability_length < 20 ||
            !read_config(context, device.bus, device.device, device.function,
                         static_cast<uint8_t>(pointer + 16),
                         &notify_multiplier)) {
          return capability_length < 20 ? VirtioPciStatus::kMalformed
                                        : VirtioPciStatus::kConfigReadFailed;
        }
      }
      if (*region_count == capacity) return VirtioPciStatus::kCapacityExceeded;
      regions[(*region_count)++] =
          VirtioPciRegion{config_type, bar_index, offset, length,
                          notify_multiplier};
      found[config_type] = true;
    }
    pointer = next;
  }
  for (uint8_t config_type = 1; config_type <= 4; ++config_type) {
    if (!found[config_type]) return VirtioPciStatus::kUnsupported;
  }
  return VirtioPciStatus::kOk;
}

}  // namespace ooos
