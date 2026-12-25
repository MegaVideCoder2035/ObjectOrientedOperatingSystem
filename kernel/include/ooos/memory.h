#ifndef OOOS_KERNEL_MEMORY_H_
#define OOOS_KERNEL_MEMORY_H_

#include <stdint.h>

#include "ooos/boot_info.h"

namespace ooos {

constexpr uint64_t kPageSize = 4096;
constexpr uint64_t kPagePresent = 1ULL;
constexpr uint64_t kPageWritable = 1ULL << 1;
constexpr uint64_t kPageWriteThrough = 1ULL << 3;
constexpr uint64_t kPageCacheDisable = 1ULL << 4;
constexpr uint64_t kPageUser = 1ULL << 2;

enum class MemoryStatus { kOk, kAlreadyMapped, kNotMapped, kInvalidAddress,
                          kOutOfMemory, kPageInUse };

void InitializeMemory(const BootInfo& boot_info);
uint64_t AllocatePage();
// Allocates a new page-table root whose kernel identity mapping is shared
// with the kernel address space. Destroy it with DestroyAddressSpace().
uint64_t AllocateAddressSpace();
uint64_t AllocatePageTable();
MemoryStatus FreePage(uint64_t physical_address);
MemoryStatus MapPageInAddressSpace(uint64_t address_space_root,
                                   uint64_t virtual_address,
                                   uint64_t physical_address, uint64_t flags);
// Maps an authorized device register page. The caller must already have a
// device capability that grants the physical page; this does not allocate RAM.
MemoryStatus MapDevicePageInAddressSpace(uint64_t address_space_root,
                                         uint64_t virtual_address,
                                         uint64_t physical_address,
                                         uint64_t flags);
MemoryStatus MapPage(uint64_t virtual_address, uint64_t physical_address,
                    uint64_t flags);
MemoryStatus MapDevicePage(uint64_t virtual_address, uint64_t physical_address,
                           uint64_t flags);
MemoryStatus UnmapPage(uint64_t virtual_address);
MemoryStatus UnmapPageInAddressSpace(uint64_t address_space_root,
                                     uint64_t virtual_address);
// Frees the user mappings, page-table pages, and root of a non-kernel
// address space. Rejects the kernel address space root.
MemoryStatus DestroyAddressSpace(uint64_t address_space_root);
bool TranslatePage(uint64_t virtual_address, uint64_t* physical_address);
bool TranslatePageInAddressSpace(uint64_t address_space_root,
                                 uint64_t virtual_address,
                                 uint64_t* physical_address);
bool TranslatePageInAddressSpace(uint64_t address_space_root,
                                 uint64_t virtual_address,
                                 uint64_t* physical_address,
                                 uint64_t* flags);
uint64_t AvailablePageCount();

}  // namespace ooos

#endif  // OOOS_KERNEL_MEMORY_H_
