#include "ooos/memory.h"

#include <stdint.h>

extern "C" uint64_t kernel_pml4[];
extern "C" char __kernel_start[];
extern "C" char __kernel_end[];

namespace ooos {
namespace {

constexpr uint64_t kMaxPhysicalAddress = 1ULL << 30;
constexpr uint64_t kMaxDevicePhysicalAddress = 1ULL << 52;
constexpr uint32_t kMaxPages = kMaxPhysicalAddress / kPageSize;
constexpr uint32_t kBitmapWords = (kMaxPages + 63) / 64;
constexpr uint64_t kEntryAddressMask = 0x000FFFFFFFFFF000ULL;
constexpr uint64_t kLargePageBit = 1ULL << 7;

alignas(4096) uint64_t page_bitmap[kBitmapWords];
// Per-page ownership metadata for allocated pages. Page-table pages cannot be
// returned to the allocator directly, and pages with active mappings must be
// unmapped or destroyed before they can be freed.
uint8_t page_is_table[kMaxPages];
uint16_t page_map_count[kMaxPages];
uint64_t available_pages = 0;
bool Aligned(uint64_t value) { return (value & (kPageSize - 1)) == 0; }
bool Canonical(uint64_t address) {
  const uint64_t upper = address >> 47;
  return upper == 0 || upper == 0x1FFFF;
}
bool Used(uint32_t page) {
  return (page_bitmap[page / 64] & (1ULL << (page % 64))) != 0;
}
void SetUsed(uint32_t page, bool used) {
  const uint64_t bit = 1ULL << (page % 64);
  if (used) page_bitmap[page / 64] |= bit;
  else page_bitmap[page / 64] &= ~bit;
}
void ClearPageMetadata(uint32_t page) {
  page_is_table[page] = 0;
  page_map_count[page] = 0;
}
void ReleaseUsedPage(uint64_t address) {
  if (!Aligned(address) || address >= kMaxPhysicalAddress) return;
  const uint32_t page = static_cast<uint32_t>(address / kPageSize);
  if (page >= kMaxPages || !Used(page)) return;
  SetUsed(page, false);
  ClearPageMetadata(page);
  ++available_pages;
}
void ReleaseUserPage(uint64_t address) {
  if (!Aligned(address) || address >= kMaxPhysicalAddress) return;
  const uint32_t page = static_cast<uint32_t>(address / kPageSize);
  if (page >= kMaxPages || !Used(page) || page_is_table[page] != 0 ||
      page_map_count[page] != 0) {
    return;
  }
  ReleaseUsedPage(address);
}
bool ValidAddressSpaceRoot(uint64_t root) {
  if (!Aligned(root) || root == 0 || root >= kMaxPhysicalAddress) return false;
  if (root == reinterpret_cast<uint64_t>(kernel_pml4)) return true;
  const uint32_t page = static_cast<uint32_t>(root / kPageSize);
  return page < kMaxPages && Used(page) && page_is_table[page] != 0;
}
void MarkRange(uint64_t begin, uint64_t end, bool used) {
  begin = (begin + kPageSize - 1) & ~(kPageSize - 1);
  if (used) end = (end + kPageSize - 1) & ~(kPageSize - 1);
  else end &= ~(kPageSize - 1);
  for (uint64_t address = begin; address < end; address += kPageSize) {
    const uint32_t page = static_cast<uint32_t>(address / kPageSize);
    if (page < kMaxPages && Used(page) != used) {
      SetUsed(page, used);
      if (used) --available_pages;
      else ++available_pages;
    }
  }
}
uint64_t* Table(uint64_t entry) {
  return reinterpret_cast<uint64_t*>(entry & kEntryAddressMask);
}
uint64_t* GetTable(uint64_t* parent, uint32_t index, uint64_t flags,
                   MemoryStatus* status) {
  if ((parent[index] & kPagePresent) == 0) {
    const uint64_t page = AllocatePageTable();
    if (page == 0) { *status = MemoryStatus::kOutOfMemory; return nullptr; }
    parent[index] = page | kPagePresent | kPageWritable | (flags & kPageUser);
  } else if ((parent[index] & kLargePageBit) != 0) {
    *status = MemoryStatus::kInvalidAddress;
    return nullptr;
  } else {
    // A later user mapping may share an existing table created by a
    // supervisor mapping. Effective permissions AND all levels, so make sure
    // the intermediate entry carries the user bit when it is needed.
    parent[index] |= flags & kPageUser;
  }
  return Table(parent[index]);
}

MemoryStatus MapPageInAddressSpaceBounded(uint64_t root,
                                          uint64_t virtual_address,
                                          uint64_t physical_address,
                                          uint64_t flags,
                                          uint64_t physical_limit,
                                          bool device_mapping) {
  if (!ValidAddressSpaceRoot(root) || !Canonical(virtual_address) ||
      !Aligned(virtual_address) || !Aligned(physical_address) ||
      physical_address >= physical_limit) {
    return MemoryStatus::kInvalidAddress;
  }
  if (root != reinterpret_cast<uint64_t>(kernel_pml4) &&
      ((virtual_address >> 39) & 0x1FF) == 0) {
    return MemoryStatus::kInvalidAddress;
  }
  MemoryStatus status = MemoryStatus::kOk;
  uint64_t* pml4 = reinterpret_cast<uint64_t*>(root);
  uint64_t* pdpt = GetTable(pml4, (virtual_address >> 39) & 0x1FF, flags,
                            &status);
  if (pdpt == nullptr) return status;
  uint64_t* pd = GetTable(pdpt, (virtual_address >> 30) & 0x1FF, flags,
                          &status);
  if (pd == nullptr) return status;
  uint64_t* pt = GetTable(pd, (virtual_address >> 21) & 0x1FF, flags,
                          &status);
  if (pt == nullptr) return status;
  const uint32_t index = (virtual_address >> 12) & 0x1FF;
  if ((pt[index] & kPagePresent) != 0) return MemoryStatus::kAlreadyMapped;
  uint64_t page_flags = flags & (kPageWritable | kPageUser);
  if (device_mapping) {
    page_flags |= kPageWriteThrough | kPageCacheDisable;
  }
  pt[index] = physical_address | kPagePresent | page_flags;
  const uint64_t physical_page = physical_address / kPageSize;
  if (physical_page < kMaxPages &&
      page_map_count[static_cast<uint32_t>(physical_page)] != UINT16_MAX) {
    ++page_map_count[static_cast<uint32_t>(physical_page)];
  }
  __asm__ volatile("invlpg (%0)" : : "r"(virtual_address) : "memory");
  return MemoryStatus::kOk;
}

}  // namespace

void InitializeMemory(const BootInfo& boot_info) {
  for (uint32_t word = 0; word < kBitmapWords; ++word) {
    page_bitmap[word] = UINT64_MAX;
  }
  for (uint32_t page = 0; page < kMaxPages; ++page) {
    ClearPageMetadata(page);
  }
  available_pages = 0;
  const uint64_t memory_end =
      (static_cast<uint64_t>(boot_info.multiboot_info->memory_upper_kib) +
       1024) * 1024;
  const uint64_t managed_end = memory_end < kMaxPhysicalAddress
                                   ? memory_end : kMaxPhysicalAddress;
  if (managed_end > 0x100000) MarkRange(0x100000, managed_end, false);
  MarkRange(reinterpret_cast<uint64_t>(__kernel_start),
            reinterpret_cast<uint64_t>(__kernel_end), true);
}

uint64_t AllocatePage() {
  for (uint32_t word = 0; word < kBitmapWords; ++word) {
    if (page_bitmap[word] == UINT64_MAX) continue;
    for (uint32_t bit = 0; bit < 64; ++bit) {
      const uint32_t page = word * 64 + bit;
      if (page < kMaxPages && !Used(page)) {
        SetUsed(page, true);
        ClearPageMetadata(page);
        --available_pages;
        return static_cast<uint64_t>(page) * kPageSize;
      }
    }
  }
  return 0;
}

uint64_t AllocatePageTable() {
  const uint64_t address = AllocatePage();
  if (address == 0) return 0;
  uint64_t* table = reinterpret_cast<uint64_t*>(address);
  for (uint32_t entry = 0; entry < 512; ++entry) table[entry] = 0;
  page_is_table[address / kPageSize] = 1;
  return address;
}

uint64_t AllocateAddressSpace() {
  const uint64_t root = AllocatePageTable();
  if (root == 0) return 0;
  uint64_t* pml4 = reinterpret_cast<uint64_t*>(root);
  // Share only the kernel identity-mapping entry; user entries start clear.
  pml4[0] = kernel_pml4[0];
  return root;
}

MemoryStatus FreePage(uint64_t address) {
  if (!Aligned(address) || address < 0x100000 || address >= kMaxPhysicalAddress ||
      (address >= reinterpret_cast<uint64_t>(__kernel_start) &&
       address < reinterpret_cast<uint64_t>(__kernel_end))) {
    return MemoryStatus::kInvalidAddress;
  }
  const uint32_t page = static_cast<uint32_t>(address / kPageSize);
  if (!Used(page)) return MemoryStatus::kInvalidAddress;
  if (page_is_table[page] != 0 || page_map_count[page] != 0) {
    return MemoryStatus::kPageInUse;
  }
  SetUsed(page, false);
  ClearPageMetadata(page);
  ++available_pages;
  return MemoryStatus::kOk;
}

MemoryStatus MapPage(uint64_t virtual_address, uint64_t physical_address,
                     uint64_t flags) {
  return MapPageInAddressSpaceBounded(
      reinterpret_cast<uint64_t>(kernel_pml4), virtual_address,
      physical_address, flags, kMaxPhysicalAddress, false);
}

MemoryStatus MapDevicePage(uint64_t virtual_address, uint64_t physical_address,
                           uint64_t flags) {
  return MapDevicePageInAddressSpace(reinterpret_cast<uint64_t>(kernel_pml4),
                                     virtual_address, physical_address, flags);
}

MemoryStatus MapPageInAddressSpace(uint64_t root, uint64_t virtual_address,
                                   uint64_t physical_address, uint64_t flags) {
  return MapPageInAddressSpaceBounded(root, virtual_address, physical_address,
                                      flags, kMaxPhysicalAddress, false);
}

MemoryStatus MapDevicePageInAddressSpace(uint64_t root,
                                         uint64_t virtual_address,
                                         uint64_t physical_address,
                                         uint64_t flags) {
  return MapPageInAddressSpaceBounded(root, virtual_address, physical_address,
                                      flags, kMaxDevicePhysicalAddress, true);
}

MemoryStatus UnmapPage(uint64_t virtual_address) {
  return UnmapPageInAddressSpace(reinterpret_cast<uint64_t>(kernel_pml4),
                                 virtual_address);
}

MemoryStatus UnmapPageInAddressSpace(uint64_t root, uint64_t virtual_address) {
  if (!ValidAddressSpaceRoot(root) || !Canonical(virtual_address) ||
      !Aligned(virtual_address)) return MemoryStatus::kInvalidAddress;
  if (root != reinterpret_cast<uint64_t>(kernel_pml4) &&
      ((virtual_address >> 39) & 0x1FF) == 0) {
    return MemoryStatus::kInvalidAddress;
  }
  uint64_t* pml4 = reinterpret_cast<uint64_t*>(root);
  const uint64_t pml4_entry = pml4[(virtual_address >> 39) & 0x1FF];
  if ((pml4_entry & kPagePresent) == 0) return MemoryStatus::kNotMapped;
  uint64_t* pdpt = Table(pml4_entry);
  const uint64_t pdpt_entry = pdpt[(virtual_address >> 30) & 0x1FF];
  if ((pdpt_entry & kPagePresent) == 0) return MemoryStatus::kNotMapped;
  uint64_t* pd = Table(pdpt_entry);
  const uint64_t pd_entry = pd[(virtual_address >> 21) & 0x1FF];
  if ((pd_entry & kPagePresent) == 0 || (pd_entry & kLargePageBit) != 0)
    return MemoryStatus::kNotMapped;
  uint64_t* pt = Table(pd_entry);
  const uint32_t index = (virtual_address >> 12) & 0x1FF;
  if ((pt[index] & kPagePresent) == 0) return MemoryStatus::kNotMapped;
  const uint64_t physical = pt[index] & kEntryAddressMask;
  const uint64_t physical_page = physical / kPageSize;
  if (physical_page < kMaxPages &&
      page_map_count[static_cast<uint32_t>(physical_page)] > 0) {
    --page_map_count[static_cast<uint32_t>(physical_page)];
  }
  pt[index] = 0;
  __asm__ volatile("invlpg (%0)" : : "r"(virtual_address) : "memory");
  return MemoryStatus::kOk;
}

MemoryStatus DestroyAddressSpace(uint64_t root) {
  // The kernel address space is shared and must never be destroyed.
  if (!ValidAddressSpaceRoot(root) ||
      root == reinterpret_cast<uint64_t>(kernel_pml4)) {
    return MemoryStatus::kInvalidAddress;
  }
  uint64_t* pml4 = reinterpret_cast<uint64_t*>(root);
  for (uint32_t pml4_index = 1; pml4_index < 512; ++pml4_index) {
    if ((pml4[pml4_index] & kPagePresent) == 0) continue;
    const uint64_t pdpt_address = pml4[pml4_index] & kEntryAddressMask;
    uint64_t* pdpt = Table(pml4[pml4_index]);
    for (uint32_t pdpt_index = 0; pdpt_index < 512; ++pdpt_index) {
      if ((pdpt[pdpt_index] & kPagePresent) == 0) continue;
      if ((pdpt[pdpt_index] & kLargePageBit) != 0) {
        pdpt[pdpt_index] = 0;
        continue;
      }
      const uint64_t pd_address = pdpt[pdpt_index] & kEntryAddressMask;
      uint64_t* pd = Table(pdpt[pdpt_index]);
      for (uint32_t pd_index = 0; pd_index < 512; ++pd_index) {
        if ((pd[pd_index] & kPagePresent) == 0) continue;
        if ((pd[pd_index] & kLargePageBit) != 0) {
          pd[pd_index] = 0;
          continue;
        }
        const uint64_t pt_address = pd[pd_index] & kEntryAddressMask;
        uint64_t* pt = Table(pd[pd_index]);
        for (uint32_t pt_index = 0; pt_index < 512; ++pt_index) {
          if ((pt[pt_index] & kPagePresent) == 0) continue;
          const uint64_t entry = pt[pt_index];
          const uint64_t physical = entry & kEntryAddressMask;
          const uint64_t physical_page = physical / kPageSize;
          if (physical_page < kMaxPages &&
              page_map_count[static_cast<uint32_t>(physical_page)] > 0) {
            --page_map_count[static_cast<uint32_t>(physical_page)];
          }
          if ((entry & kPageUser) != 0) ReleaseUserPage(physical);
          pt[pt_index] = 0;
        }
        ReleaseUsedPage(pt_address);
        pd[pd_index] = 0;
      }
      ReleaseUsedPage(pd_address);
      pdpt[pdpt_index] = 0;
    }
    ReleaseUsedPage(pdpt_address);
    pml4[pml4_index] = 0;
  }
  ReleaseUsedPage(root);
  return MemoryStatus::kOk;
}

bool TranslatePage(uint64_t virtual_address, uint64_t* physical_address) {
  return TranslatePageInAddressSpace(reinterpret_cast<uint64_t>(kernel_pml4),
                                     virtual_address, physical_address);
}

bool TranslatePageInAddressSpace(uint64_t root, uint64_t virtual_address,
                                 uint64_t* physical_address) {
  uint64_t flags = 0;
  return TranslatePageInAddressSpace(root, virtual_address, physical_address,
                                     &flags);
}

bool TranslatePageInAddressSpace(uint64_t root, uint64_t virtual_address,
                                 uint64_t* physical_address, uint64_t* flags) {
  if (physical_address == nullptr || flags == nullptr ||
      !ValidAddressSpaceRoot(root) || !Canonical(virtual_address)) return false;
  const uint64_t pml4_entry =
      reinterpret_cast<uint64_t*>(root)[(virtual_address >> 39) & 0x1FF];
  if ((pml4_entry & kPagePresent) == 0) return false;
  const uint64_t pdpt_entry = Table(pml4_entry)[(virtual_address >> 30) & 0x1FF];
  if ((pdpt_entry & kPagePresent) == 0) return false;
  const uint64_t pd_entry = Table(pdpt_entry)[(virtual_address >> 21) & 0x1FF];
  if ((pd_entry & kPagePresent) == 0) return false;
  constexpr uint64_t kReportedFlags = kPagePresent | kPageWritable | kPageUser;
  uint64_t computed_flags = pml4_entry & kReportedFlags;
  computed_flags &= pdpt_entry & kReportedFlags;
  computed_flags &= pd_entry & kReportedFlags;
  if ((pd_entry & kLargePageBit) != 0) {
    *physical_address = (pd_entry & 0x000FFFFFFFE00000ULL) |
                        (virtual_address & 0x1FFFFF);
    *flags = computed_flags;
    return true;
  }
  const uint64_t pt_entry = Table(pd_entry)[(virtual_address >> 12) & 0x1FF];
  if ((pt_entry & kPagePresent) == 0) return false;
  computed_flags &= pt_entry & kReportedFlags;
  computed_flags |= pt_entry & (kPageWriteThrough | kPageCacheDisable);
  *physical_address = (pt_entry & kEntryAddressMask) |
                      (virtual_address & (kPageSize - 1));
  *flags = computed_flags;
  return true;
}

uint64_t AvailablePageCount() { return available_pages; }

}  // namespace ooos
