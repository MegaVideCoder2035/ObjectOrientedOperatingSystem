#ifndef OOOS_KERNEL_MEMORY_H_
#define OOOS_KERNEL_MEMORY_H_

#include <stdint.h>

#include "ooos/boot_info.h"

namespace ooos {

constexpr uint64_t kPageSize = 4096;
constexpr uint64_t kPagePresent = 1ULL;
constexpr uint64_t kPageWritable = 1ULL << 1;
constexpr uint64_t kPageUser = 1ULL << 2;

enum class MemoryStatus { kOk, kAlreadyMapped, kNotMapped, kInvalidAddress,
                          kOutOfMemory };

void InitializeMemory(const BootInfo& boot_info);
uint64_t AllocatePage();
MemoryStatus FreePage(uint64_t physical_address);
MemoryStatus MapPageInAddressSpace(uint64_t address_space_root,
                                   uint64_t virtual_address,
                                   uint64_t physical_address, uint64_t flags);
MemoryStatus MapPage(uint64_t virtual_address, uint64_t physical_address,
                    uint64_t flags);
MemoryStatus UnmapPage(uint64_t virtual_address);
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
