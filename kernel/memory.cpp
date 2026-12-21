#include "ooos/memory.h"

#include <stdint.h>

extern "C" uint64_t kernel_pml4[];
extern "C" char __kernel_start[];
extern "C" char __kernel_end[];

namespace ooos {
namespace {

constexpr uint64_t kMaxPhysicalAddress = 1ULL << 30;
constexpr uint32_t kMaxPages = kMaxPhysicalAddress / kPageSize;
constexpr uint32_t kBitmapWords = (kMaxPages + 63) / 64;
constexpr uint64_t kEntryAddressMask = 0x000FFFFFFFFFF000ULL;
constexpr uint64_t kLargePageBit = 1ULL << 7;

alignas(4096) uint64_t page_bitmap[kBitmapWords];
uint64_t available_pages = 0;
bool Aligned(uint64_t value) { return (value & (kPageSize - 1)) == 0; }
bool Used(uint32_t page) {
  return (page_bitmap[page / 64] & (1ULL << (page % 64))) != 0;
}
void SetUsed(uint32_t page, bool used) {
  const uint64_t bit = 1ULL << (page % 64);
  if (used) page_bitmap[page / 64] |= bit;
  else page_bitmap[page / 64] &= ~bit;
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
    const uint64_t page = AllocatePage();
    if (page == 0) { *status = MemoryStatus::kOutOfMemory; return nullptr; }
    uint64_t* table = reinterpret_cast<uint64_t*>(page);
    for (uint32_t entry = 0; entry < 512; ++entry) table[entry] = 0;
    parent[index] = page | kPagePresent | kPageWritable | (flags & kPageUser);
  } else if ((parent[index] & kLargePageBit) != 0) {
    *status = MemoryStatus::kInvalidAddress;
    return nullptr;
  }
  return Table(parent[index]);
}

}  // namespace

void InitializeMemory(const BootInfo& boot_info) {
  for (uint32_t word = 0; word < kBitmapWords; ++word) {
    page_bitmap[word] = UINT64_MAX;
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
        --available_pages;
        return static_cast<uint64_t>(page) * kPageSize;
      }
    }
  }
  return 0;
}

MemoryStatus FreePage(uint64_t address) {
  if (!Aligned(address) || address < 0x100000 || address >= kMaxPhysicalAddress ||
      (address >= reinterpret_cast<uint64_t>(__kernel_start) &&
       address < reinterpret_cast<uint64_t>(__kernel_end))) {
    return MemoryStatus::kInvalidAddress;
  }
  const uint32_t page = static_cast<uint32_t>(address / kPageSize);
  if (!Used(page)) return MemoryStatus::kInvalidAddress;
  SetUsed(page, false);
  ++available_pages;
  return MemoryStatus::kOk;
}

MemoryStatus MapPage(uint64_t virtual_address, uint64_t physical_address,
                     uint64_t flags) {
  return MapPageInAddressSpace(reinterpret_cast<uint64_t>(kernel_pml4),
                               virtual_address, physical_address, flags);
}

MemoryStatus MapPageInAddressSpace(uint64_t root, uint64_t virtual_address,
                                   uint64_t physical_address, uint64_t flags) {
  if (!Aligned(virtual_address) || !Aligned(physical_address) ||
      physical_address >= kMaxPhysicalAddress) return MemoryStatus::kInvalidAddress;
  MemoryStatus status = MemoryStatus::kOk;
  uint64_t* pml4 = reinterpret_cast<uint64_t*>(root);
  uint64_t* pdpt = GetTable(pml4, (virtual_address >> 39) & 0x1FF, flags, &status);
  if (pdpt == nullptr) return status;
  uint64_t* pd = GetTable(pdpt, (virtual_address >> 30) & 0x1FF, flags, &status);
  if (pd == nullptr) return status;
  uint64_t* pt = GetTable(pd, (virtual_address >> 21) & 0x1FF, flags, &status);
  if (pt == nullptr) return status;
  const uint32_t index = (virtual_address >> 12) & 0x1FF;
  if ((pt[index] & kPagePresent) != 0) return MemoryStatus::kAlreadyMapped;
  pt[index] = physical_address | kPagePresent |
              (flags & (kPageWritable | kPageUser));
  __asm__ volatile("invlpg (%0)" : : "r"(virtual_address) : "memory");
  return MemoryStatus::kOk;
}

MemoryStatus UnmapPage(uint64_t virtual_address) {
  if (!Aligned(virtual_address)) return MemoryStatus::kInvalidAddress;
  uint64_t* pml4 = kernel_pml4;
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
  pt[index] = 0;
  __asm__ volatile("invlpg (%0)" : : "r"(virtual_address) : "memory");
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
  if (physical_address == nullptr || flags == nullptr) return false;
  const uint64_t pml4_entry =
      reinterpret_cast<uint64_t*>(root)[(virtual_address >> 39) & 0x1FF];
  if ((pml4_entry & kPagePresent) == 0) return false;
  const uint64_t pdpt_entry = Table(pml4_entry)[(virtual_address >> 30) & 0x1FF];
  if ((pdpt_entry & kPagePresent) == 0) return false;
  const uint64_t pd_entry = Table(pdpt_entry)[(virtual_address >> 21) & 0x1FF];
  if ((pd_entry & kPagePresent) == 0) return false;
  uint64_t computed_flags = pml4_entry & (kPagePresent | kPageWritable | kPageUser);
  computed_flags &= pdpt_entry & (kPagePresent | kPageWritable | kPageUser);
  computed_flags &= pd_entry & (kPagePresent | kPageWritable | kPageUser);
  if ((pd_entry & kLargePageBit) != 0) {
    *physical_address = (pd_entry & 0x000FFFFFFFE00000ULL) |
                        (virtual_address & 0x1FFFFF);
    *flags = computed_flags;
    return true;
  }
  const uint64_t pt_entry = Table(pd_entry)[(virtual_address >> 12) & 0x1FF];
  if ((pt_entry & kPagePresent) == 0) return false;
  computed_flags &= pt_entry & (kPagePresent | kPageWritable | kPageUser);
  *physical_address = (pt_entry & kEntryAddressMask) |
                      (virtual_address & (kPageSize - 1));
  *flags = computed_flags;
  return true;
}

uint64_t AvailablePageCount() { return available_pages; }

}  // namespace ooos
