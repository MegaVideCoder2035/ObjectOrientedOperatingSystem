#ifndef OOOS_KERNEL_IOMMU_H_
#define OOOS_KERNEL_IOMMU_H_

#include <stdint.h>

namespace ooos {

constexpr uint32_t kMaximumDmarUnits = 8;

struct DmarUnit {
  uint64_t register_base;
  uint16_t segment;
  bool include_all_devices;
};

struct DmarInfo {
  uint8_t host_address_width;
  uint8_t flags;
  uint32_t unit_count;
  DmarUnit units[kMaximumDmarUnits];
};

enum class DmarParseStatus : uint8_t {
  kOk,
  kInvalidArgument,
  kMalformed,
  kUnsupported,
};

// Parses and validates a complete ACPI DMAR table. `available_bytes` bounds
// every header and remapping-structure read; the ACPI checksum is verified.
DmarParseStatus ParseDmarTable(const uint8_t* bytes, uint32_t available_bytes,
                               DmarInfo* info);

}  // namespace ooos

#endif  // OOOS_KERNEL_IOMMU_H_
