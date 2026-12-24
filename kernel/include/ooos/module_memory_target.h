#ifndef OOOS_KERNEL_MODULE_MEMORY_TARGET_H_
#define OOOS_KERNEL_MODULE_MEMORY_TARGET_H_

#include <stdint.h>

#include "ooos/elf_loader.h"

namespace ooos {

// Small page-operation boundary so the segment target can be tested without
// hardware. `page_bytes` returns the kernel's writable identity view of a
// newly allocated physical page.
struct ModuleMemoryOperations {
  void* context;
  uint64_t (*allocate_page)(void* context);
  bool (*map_page)(void* context, uint64_t root, uint64_t virtual_address,
                   uint64_t physical_address, uint64_t flags);
  bool (*unmap_page)(void* context, uint64_t root, uint64_t virtual_address);
  bool (*free_page)(void* context, uint64_t physical_address);
  uint8_t* (*page_bytes)(void* context, uint64_t physical_address);
};

class ModuleMemoryTarget {
 public:
  void Initialize(uint64_t address_space_root,
                  const ModuleMemoryOperations& operations);
  ElfLoadTarget Target();

 private:
  struct Mapping {
    uint64_t virtual_address;
    uint64_t physical_address;
  };

  static bool Begin(void* context);
  static bool LoadSegment(void* context, uint64_t address,
                          uint64_t memory_size, const uint8_t* file_data,
                          uint64_t file_size, uint32_t flags);
  static bool Commit(void* context);
  static void Rollback(void* context);

  uint64_t address_space_root_ = 0;
  ModuleMemoryOperations operations_{};
  Mapping mappings_[kModuleMaximumMappedPages]{};
  uint32_t mapping_count_ = 0;
  bool transaction_open_ = false;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_MODULE_MEMORY_TARGET_H_
