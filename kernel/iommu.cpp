#include "ooos/iommu.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

constexpr uint32_t kAcpiHeaderBytes = 36;
constexpr uint32_t kDmarHeaderBytes = 12;
constexpr uint32_t kDmarMinimumBytes = kAcpiHeaderBytes + kDmarHeaderBytes;
constexpr uint32_t kAcpiRootHeaderBytes = 36;
constexpr uint32_t kMaximumAcpiTableBytes = 1024 * 1024;
constexpr uint32_t kChecksumChunkBytes = 64;
constexpr uint16_t kDrhdStructure = 0;
constexpr uint32_t kDrhdBytes = 16;
constexpr uint64_t kPageMask = 0xFFF;
constexpr uint64_t kVtdPhysicalMask = 0x000FFFFFFFFFF000ULL;
constexpr uint64_t kVtdMaximumPhysicalAddress = 1ULL << 52;
constexpr uint64_t kVtdIovaLimit = 1ULL << 39;
constexpr uint64_t kVtdPresentPermissions = kVtdDmaReadWrite;

bool SignatureIsDmar(const uint8_t* bytes) {
  return bytes[0] == 'D' && bytes[1] == 'M' && bytes[2] == 'A' &&
         bytes[3] == 'R';
}

bool ChecksumValid(const uint8_t* bytes, uint32_t length) {
  uint8_t sum = 0;
  for (uint32_t index = 0; index < length; ++index) {
    sum = static_cast<uint8_t>(sum + bytes[index]);
  }
  return sum == 0;
}

bool SignatureEquals(const uint8_t* bytes, const char* signature,
                     uint32_t length) {
  for (uint32_t index = 0; index < length; ++index) {
    if (bytes[index] != static_cast<uint8_t>(signature[index])) return false;
  }
  return true;
}

bool ChecksumPhysical(PhysicalRead read_physical, void* context,
                      uint64_t address, uint32_t length) {
  if (length != 0 && address > UINT64_MAX - (length - 1)) return false;
  uint8_t chunk[kChecksumChunkBytes];
  uint8_t sum = 0;
  uint32_t offset = 0;
  while (offset < length) {
    const uint32_t remaining = length - offset;
    const uint32_t count = remaining < sizeof(chunk) ? remaining
                                                     : sizeof(chunk);
    if (!read_physical(context, address + offset, chunk, count)) return false;
    for (uint32_t index = 0; index < count; ++index) {
      sum = static_cast<uint8_t>(sum + chunk[index]);
    }
    offset += count;
  }
  return sum == 0;
}

bool FindRsdpInRange(PhysicalRead read_physical, void* context,
                     uint64_t begin, uint64_t end, uint64_t* rsdp_address) {
  uint8_t signature[8];
  for (uint64_t address = (begin + 15) & ~15ULL; address + 20 <= end;
       address += 16) {
    if (!read_physical(context, address, signature, sizeof(signature)) ||
        !SignatureEquals(signature, "RSD PTR ", sizeof(signature)) ||
        !ChecksumPhysical(read_physical, context, address, 20)) {
      continue;
    }
    *rsdp_address = address;
    return true;
  }
  return false;
}

DmarParseStatus FindDmarInRoot(PhysicalRead read_physical, void* context,
                               uint64_t root_address, bool xsdt,
                               uint8_t* scratch, uint32_t scratch_bytes,
                               DmarInfo* info) {
  if (root_address == 0) return DmarParseStatus::kMalformed;
  uint8_t header[kAcpiRootHeaderBytes];
  if (!read_physical(context, root_address, header, sizeof(header))) {
    return DmarParseStatus::kMalformed;
  }
  if ((xsdt && !SignatureEquals(header, "XSDT", 4)) ||
      (!xsdt && !SignatureEquals(header, "RSDT", 4))) {
    return DmarParseStatus::kMalformed;
  }
  const uint32_t root_bytes = wire::Read32(header + 4);
  const uint32_t entry_bytes = xsdt ? 8 : 4;
  if (root_bytes < kAcpiRootHeaderBytes ||
      root_bytes > kMaximumAcpiTableBytes ||
      (root_bytes - kAcpiRootHeaderBytes) % entry_bytes != 0 ||
      !ChecksumPhysical(read_physical, context, root_address, root_bytes)) {
    return DmarParseStatus::kMalformed;
  }
  const uint32_t entries = (root_bytes - kAcpiRootHeaderBytes) / entry_bytes;
  uint8_t table_header[kAcpiHeaderBytes];
  for (uint32_t index = 0; index < entries; ++index) {
    uint8_t entry[8]{};
    const uint64_t entry_address = root_address + kAcpiRootHeaderBytes +
                                   static_cast<uint64_t>(index) * entry_bytes;
    if (!read_physical(context, entry_address, entry, entry_bytes)) {
      return DmarParseStatus::kMalformed;
    }
    const uint64_t table_address = xsdt ? wire::Read64(entry)
                                        : wire::Read32(entry);
    if (table_address == 0 ||
        !read_physical(context, table_address, table_header,
                       sizeof(table_header))) {
      continue;
    }
    if (!SignatureIsDmar(table_header)) continue;
    const uint32_t table_bytes = wire::Read32(table_header + 4);
    if (table_bytes > scratch_bytes) return DmarParseStatus::kUnsupported;
    if (table_bytes < kDmarMinimumBytes ||
        !read_physical(context, table_address, scratch, table_bytes)) {
      return DmarParseStatus::kMalformed;
    }
    return ParseDmarTable(scratch, table_bytes, info);
  }
  return DmarParseStatus::kUnsupported;
}

}  // namespace

DmarParseStatus ParseDmarTable(const uint8_t* bytes, uint32_t available_bytes,
                               DmarInfo* info) {
  if (bytes == nullptr || info == nullptr) {
    return DmarParseStatus::kInvalidArgument;
  }
  if (available_bytes < kDmarMinimumBytes || !SignatureIsDmar(bytes)) {
    return DmarParseStatus::kMalformed;
  }
  const uint32_t table_bytes = wire::Read32(bytes + 4);
  if (table_bytes < kDmarMinimumBytes || table_bytes > available_bytes ||
      !ChecksumValid(bytes, table_bytes)) {
    return DmarParseStatus::kMalformed;
  }

  DmarInfo parsed{};
  parsed.host_address_width = bytes[kAcpiHeaderBytes];
  parsed.flags = bytes[kAcpiHeaderBytes + 1];
  if (parsed.host_address_width > 63) return DmarParseStatus::kUnsupported;

  uint32_t offset = kDmarMinimumBytes;
  while (offset < table_bytes) {
    if (table_bytes - offset < 4) return DmarParseStatus::kMalformed;
    const uint16_t type = wire::Read16(bytes + offset);
    const uint16_t structure_bytes = wire::Read16(bytes + offset + 2);
    if (structure_bytes < 4 || structure_bytes > table_bytes - offset) {
      return DmarParseStatus::kMalformed;
    }
    if (type == kDrhdStructure) {
      if (structure_bytes < kDrhdBytes) return DmarParseStatus::kMalformed;
      if (parsed.unit_count == kMaximumDmarUnits) {
        return DmarParseStatus::kUnsupported;
      }
      const uint8_t* drhd = bytes + offset;
      const uint64_t register_base = wire::Read64(drhd + 8);
      if (register_base == 0 || (register_base & kPageMask) != 0) {
        return DmarParseStatus::kMalformed;
      }
      DmarUnit& unit = parsed.units[parsed.unit_count++];
      unit.register_base = register_base;
      unit.segment = wire::Read16(drhd + 6);
      unit.first_scope = static_cast<uint16_t>(parsed.scope_count);
      unit.scope_count = 0;
      unit.include_all_devices = (drhd[4] & 1u) != 0;
      uint32_t scope_offset = kDrhdBytes;
      while (scope_offset < structure_bytes) {
        if (structure_bytes - scope_offset < 6) {
          return DmarParseStatus::kMalformed;
        }
        const uint8_t* scope = drhd + scope_offset;
        const uint8_t scope_bytes = scope[1];
        if (scope_bytes < 8 || scope_bytes > structure_bytes - scope_offset ||
            ((scope_bytes - 6) & 1u) != 0) {
          return DmarParseStatus::kMalformed;
        }
        const uint8_t path_length = (scope_bytes - 6) / 2;
        if (path_length == 0 || parsed.scope_count == kMaximumDmarScopes) {
          return DmarParseStatus::kUnsupported;
        }
        const uint8_t* last_path = scope + 6 + (path_length - 1) * 2;
        if (last_path[0] > 31 || last_path[1] > 7) {
          return DmarParseStatus::kMalformed;
        }
        parsed.scopes[parsed.scope_count++] = DmarDeviceScope{
            scope[0], scope[5], path_length, last_path[0], last_path[1]};
        ++unit.scope_count;
        scope_offset += scope_bytes;
      }
    }
    offset += structure_bytes;
  }
  if (parsed.unit_count == 0) return DmarParseStatus::kUnsupported;
  *info = parsed;
  return DmarParseStatus::kOk;
}

DmarParseStatus DiscoverDmarTable(PhysicalRead read_physical, void* context,
                                  uint8_t* scratch, uint32_t scratch_bytes,
                                  DmarInfo* info) {
  if (read_physical == nullptr || scratch == nullptr || info == nullptr) {
    return DmarParseStatus::kInvalidArgument;
  }
  uint64_t rsdp_address = 0;
  uint8_t ebda_segment[2];
  if (read_physical(context, 0x40E, ebda_segment, sizeof(ebda_segment))) {
    const uint64_t ebda = static_cast<uint64_t>(wire::Read16(ebda_segment)) << 4;
    if (ebda >= 0x400 && ebda < 0xA0000 &&
        FindRsdpInRange(read_physical, context, ebda, ebda + 1024,
                        &rsdp_address)) {
      // Found in the EBDA.
    }
  }
  if (rsdp_address == 0 &&
      !FindRsdpInRange(read_physical, context, 0xE0000, 0x100000,
                       &rsdp_address)) {
    return DmarParseStatus::kUnsupported;
  }

  uint8_t rsdp[36]{};
  if (!read_physical(context, rsdp_address, rsdp, 20)) {
    return DmarParseStatus::kMalformed;
  }
  const uint8_t revision = rsdp[15];
  if (revision >= 2) {
    if (!read_physical(context, rsdp_address, rsdp, sizeof(rsdp))) {
      return DmarParseStatus::kMalformed;
    }
    const uint32_t rsdp_bytes = wire::Read32(rsdp + 20);
    if (rsdp_bytes < sizeof(rsdp) || rsdp_bytes > 4096 ||
        !ChecksumPhysical(read_physical, context, rsdp_address, rsdp_bytes)) {
      return DmarParseStatus::kMalformed;
    }
    const uint64_t xsdt_address = wire::Read64(rsdp + 24);
    const DmarParseStatus xsdt_status = FindDmarInRoot(
        read_physical, context, xsdt_address, true, scratch, scratch_bytes,
        info);
    if (xsdt_status == DmarParseStatus::kOk ||
        xsdt_status == DmarParseStatus::kMalformed) {
      return xsdt_status;
    }
  }
  return FindDmarInRoot(read_physical, context, wire::Read32(rsdp + 16), false,
                        scratch, scratch_bytes, info);
}

bool DecodeVtdCapabilities(uint32_t version, uint64_t capability,
                           uint64_t extended_capability,
                           VtdCapabilities* decoded) {
  if (decoded == nullptr) return false;
  VtdCapabilities result{};
  result.version_major = static_cast<uint8_t>((version >> 4) & 0x0F);
  result.version_minor = static_cast<uint8_t>(version & 0x0F);
  result.domain_count_exponent = static_cast<uint8_t>(capability & 0x07);
  const uint8_t sagaw = static_cast<uint8_t>((capability >> 8) & 0x1F);
  result.supports_39_bit_addressing = (sagaw & (1u << 1)) != 0;
  result.supports_48_bit_addressing = (sagaw & (1u << 2)) != 0;
  result.max_guest_address_width = static_cast<uint8_t>((capability >> 16) & 0x3F);
  result.supports_queued_invalidation = (extended_capability & (1ULL << 1)) != 0;
  result.supports_pass_through = (extended_capability & (1ULL << 6)) != 0;
  result.iotlb_register_offset_units =
      static_cast<uint16_t>((extended_capability >> 8) & 0x3FF);
  if (result.version_major == 0 || !result.supports_39_bit_addressing) {
    return false;
  }
  *decoded = result;
  return true;
}

bool BuildVtdRootEntry(uint64_t context_table, uint64_t* low, uint64_t* high) {
  if (low == nullptr || high == nullptr || context_table == 0 ||
      (context_table & kPageMask) != 0 ||
      context_table >= kVtdMaximumPhysicalAddress) {
    return false;
  }
  *low = context_table | 1;
  *high = 0;
  return true;
}

bool BuildVtdContextEntry(uint64_t second_level_root, uint16_t domain_id,
                          uint8_t address_width, uint64_t* low,
                          uint64_t* high) {
  if (low == nullptr || high == nullptr || second_level_root == 0 ||
      (second_level_root & kPageMask) != 0 ||
      second_level_root >= kVtdMaximumPhysicalAddress || domain_id == 0 ||
      address_width != 1) {
    return false;
  }
  *low = second_level_root | 1;
  *high = (static_cast<uint64_t>(domain_id) << 8) | address_width;
  return true;
}

VtdMapStatus MapVtdSecondLevelPage(const VtdPageMemory& memory,
                                   uint64_t root_physical, uint64_t iova,
                                   uint64_t physical_page,
                                   uint8_t permissions) {
  if (memory.allocate_zeroed_page == nullptr || memory.page_entries == nullptr ||
      root_physical == 0 || (root_physical & kPageMask) != 0 ||
      root_physical >= kVtdMaximumPhysicalAddress || (iova & kPageMask) != 0 ||
      (physical_page & kPageMask) != 0 ||
      permissions == 0 || (permissions & ~kVtdPresentPermissions) != 0) {
    return VtdMapStatus::kInvalidArgument;
  }
  if (iova >= kVtdIovaLimit || physical_page >= kVtdMaximumPhysicalAddress) {
    return VtdMapStatus::kOutOfRange;
  }

  uint64_t* table = memory.page_entries(memory.context, root_physical);
  if (table == nullptr) return VtdMapStatus::kInvalidArgument;
  constexpr uint32_t kParentShifts[] = {30, 21};
  for (uint32_t shift : kParentShifts) {
    const uint32_t index = static_cast<uint32_t>((iova >> shift) & 0x1FF);
    uint64_t entry = table[index];
    if ((entry & kVtdPresentPermissions) == 0) {
      const uint64_t child =
          memory.allocate_zeroed_page(memory.context);
      if (child == 0) return VtdMapStatus::kOutOfMemory;
      if ((child & kPageMask) != 0 || child >= kVtdMaximumPhysicalAddress) {
        return VtdMapStatus::kInvalidArgument;
      }
      entry = child | kVtdPresentPermissions;
      table[index] = entry;
    } else if ((entry & kVtdPresentPermissions) != kVtdPresentPermissions ||
               (entry & (1ULL << 7)) != 0) {
      return VtdMapStatus::kInvalidArgument;
    }
    table = memory.page_entries(memory.context, entry & kVtdPhysicalMask);
    if (table == nullptr) return VtdMapStatus::kInvalidArgument;
  }
  const uint32_t leaf_index = static_cast<uint32_t>((iova >> 12) & 0x1FF);
  if ((table[leaf_index] & kVtdPresentPermissions) != 0) {
    return VtdMapStatus::kAlreadyMapped;
  }
  table[leaf_index] = physical_page | permissions;
  return VtdMapStatus::kOk;
}

VtdMapStatus UnmapVtdSecondLevelPage(const VtdPageMemory& memory,
                                     uint64_t root_physical, uint64_t iova) {
  if (memory.page_entries == nullptr || root_physical == 0 ||
      (root_physical & kPageMask) != 0 ||
      root_physical >= kVtdMaximumPhysicalAddress || (iova & kPageMask) != 0) {
    return VtdMapStatus::kInvalidArgument;
  }
  if (iova >= kVtdIovaLimit) return VtdMapStatus::kOutOfRange;

  uint64_t* table = memory.page_entries(memory.context, root_physical);
  if (table == nullptr) return VtdMapStatus::kInvalidArgument;
  constexpr uint32_t kParentShifts[] = {30, 21};
  for (uint32_t shift : kParentShifts) {
    const uint32_t index = static_cast<uint32_t>((iova >> shift) & 0x1FF);
    const uint64_t entry = table[index];
    if ((entry & kVtdPresentPermissions) == 0) {
      return VtdMapStatus::kNotMapped;
    }
    if ((entry & kVtdPresentPermissions) != kVtdPresentPermissions ||
        (entry & (1ULL << 7)) != 0) {
      return VtdMapStatus::kInvalidArgument;
    }
    table = memory.page_entries(memory.context, entry & kVtdPhysicalMask);
    if (table == nullptr) return VtdMapStatus::kInvalidArgument;
  }
  const uint32_t leaf_index = static_cast<uint32_t>((iova >> 12) & 0x1FF);
  if ((table[leaf_index] & kVtdPresentPermissions) == 0) {
    return VtdMapStatus::kNotMapped;
  }
  table[leaf_index] = 0;
  __asm__ volatile("mfence" : : : "memory");
  return VtdMapStatus::kOk;
}

}  // namespace ooos
