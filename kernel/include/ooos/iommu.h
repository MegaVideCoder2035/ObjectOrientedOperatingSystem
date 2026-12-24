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

struct VtdCapabilities {
  uint8_t version_major;
  uint8_t version_minor;
  uint8_t max_guest_address_width;
  uint8_t domain_count_exponent;
  bool supports_39_bit_addressing;
  bool supports_48_bit_addressing;
  bool supports_queued_invalidation;
  bool supports_pass_through;
};

enum class DmarParseStatus : uint8_t {
  kOk,
  kInvalidArgument,
  kMalformed,
  kUnsupported,
};

using PhysicalRead = bool (*)(void* context, uint64_t address, uint8_t* output,
                              uint32_t length);

// Parses and validates a complete ACPI DMAR table. `available_bytes` bounds
// every header and remapping-structure read; the ACPI checksum is verified.
DmarParseStatus ParseDmarTable(const uint8_t* bytes, uint32_t available_bytes,
                               DmarInfo* info);

// Finds the ACPI RSDP in the EBDA/BIOS scan ranges, follows the RSDT or XSDT,
// and reads the DMAR table through `read_physical`. The caller supplies bounded
// scratch space for the table; no firmware address is dereferenced directly.
DmarParseStatus DiscoverDmarTable(PhysicalRead read_physical, void* context,
                                  uint8_t* scratch, uint32_t scratch_bytes,
                                  DmarInfo* info);

// Decodes the version, CAP, and ECAP registers without touching hardware.
bool DecodeVtdCapabilities(uint32_t version, uint64_t capability,
                           uint64_t extended_capability,
                           VtdCapabilities* decoded);

}  // namespace ooos

#endif  // OOOS_KERNEL_IOMMU_H_
