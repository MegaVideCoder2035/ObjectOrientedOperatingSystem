#ifndef OOOS_KERNEL_IOMMU_H_
#define OOOS_KERNEL_IOMMU_H_

#include <stdint.h>

namespace ooos {

constexpr uint32_t kMaximumDmarUnits = 8;
constexpr uint32_t kMaximumDmarScopes = 64;
constexpr uint8_t kVtdDmaRead = 1u << 0;
constexpr uint8_t kVtdDmaWrite = 1u << 1;
constexpr uint8_t kVtdDmaReadWrite = kVtdDmaRead | kVtdDmaWrite;

struct DmarUnit {
  uint64_t register_base;
  uint16_t segment;
  uint16_t first_scope;
  uint16_t scope_count;
  bool include_all_devices;
};

struct DmarDeviceScope {
  uint8_t type;
  uint8_t start_bus;
  uint8_t path_length;
  uint8_t device;
  uint8_t function;
};

struct DmarInfo {
  uint8_t host_address_width;
  uint8_t flags;
  uint32_t unit_count;
  DmarUnit units[kMaximumDmarUnits];
  uint32_t scope_count;
  DmarDeviceScope scopes[kMaximumDmarScopes];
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
  uint16_t iotlb_register_offset_units;
};

struct VtdPageMemory {
  void* context;
  uint64_t (*allocate_zeroed_page)(void* context);
  uint64_t* (*page_entries)(void* context, uint64_t physical_address);
};

enum class VtdMapStatus : uint8_t {
  kOk,
  kInvalidArgument,
  kOutOfRange,
  kOutOfMemory,
  kAlreadyMapped,
  kNotMapped,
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

// Builds legacy-format root/context entries for 39-bit second-level
// translation (AW=1). Context entries begin not-present and are intended to
// have their present bit stored last by the caller.
bool BuildVtdRootEntry(uint64_t context_table, uint64_t* low, uint64_t* high);
bool BuildVtdContextEntry(uint64_t second_level_root, uint16_t domain_id,
                          uint8_t address_width, uint64_t* low,
                          uint64_t* high);

// Maps one 4 KiB IOVA to one 4 KiB physical page using 39-bit (3-level)
// second-level paging. New intermediate pages are zeroed by the allocator.
VtdMapStatus MapVtdSecondLevelPage(const VtdPageMemory& memory,
                                   uint64_t root_physical, uint64_t iova,
                                   uint64_t physical_page,
                                   uint8_t permissions);
VtdMapStatus UnmapVtdSecondLevelPage(const VtdPageMemory& memory,
                                     uint64_t root_physical, uint64_t iova);

}  // namespace ooos

#endif  // OOOS_KERNEL_IOMMU_H_
