#include "ooos/module_memory_target.h"

#include "ooos/memory.h"

namespace ooos {
namespace {

constexpr uint64_t kElfFlagWrite = 2;

uint64_t PageFloor(uint64_t address) {
  return address & ~(kPageSize - 1);
}

}  // namespace

void ModuleMemoryTarget::Initialize(
    uint64_t address_space_root, const ModuleMemoryOperations& operations) {
  address_space_root_ = address_space_root;
  operations_ = operations;
  mapping_count_ = 0;
  transaction_open_ = false;
}

ElfLoadTarget ModuleMemoryTarget::Target() {
  return ElfLoadTarget{this, Begin, LoadSegment, Commit, Rollback};
}

bool ModuleMemoryTarget::Begin(void* context) {
  auto* target = static_cast<ModuleMemoryTarget*>(context);
  if (target == nullptr || target->address_space_root_ == 0 ||
      target->operations_.allocate_page == nullptr ||
      target->operations_.map_page == nullptr ||
      target->operations_.unmap_page == nullptr ||
      target->operations_.free_page == nullptr ||
      target->operations_.page_bytes == nullptr || target->transaction_open_) {
    return false;
  }
  target->mapping_count_ = 0;
  target->transaction_open_ = true;
  return true;
}

bool ModuleMemoryTarget::LoadSegment(void* context, uint64_t address,
                                     uint64_t memory_size,
                                     const uint8_t* file_data,
                                     uint64_t file_size, uint32_t flags) {
  auto* target = static_cast<ModuleMemoryTarget*>(context);
  if (target == nullptr || !target->transaction_open_ || memory_size == 0 ||
      file_size > memory_size || (file_size != 0 && file_data == nullptr) ||
      memory_size > kModuleMaximumMemoryBytes) {
    return false;
  }
  const uint64_t end = address + memory_size;
  const uint64_t first_page = PageFloor(address);
  const uint64_t last_page = PageFloor(end - 1);
  const uint64_t page_count = (last_page - first_page) / kPageSize + 1;
  if (page_count > kModuleMaximumMappedPages - target->mapping_count_)
    return false;

  for (uint64_t page = first_page; page <= last_page; page += kPageSize) {
    const uint64_t physical =
        target->operations_.allocate_page(target->operations_.context);
    if (physical == 0) return false;
    uint64_t page_flags = kPageUser;
    if ((flags & kElfFlagWrite) != 0) page_flags |= kPageWritable;
    if (!target->operations_.map_page(target->operations_.context,
                                      target->address_space_root_, page,
                                      physical, page_flags)) {
      (void)target->operations_.free_page(target->operations_.context, physical);
      return false;
    }
    target->mappings_[target->mapping_count_++] = Mapping{page, physical};
    uint8_t* destination = target->operations_.page_bytes(
        target->operations_.context, physical);
    if (destination == nullptr) return false;
    for (uint32_t byte = 0; byte < kPageSize; ++byte) destination[byte] = 0;

    const uint64_t copy_begin = address > page ? address : page;
    const uint64_t segment_file_end = address + file_size;
    const uint64_t page_end = page + kPageSize;
    const uint64_t copy_end = segment_file_end < page_end
                                  ? segment_file_end
                                  : page_end;
    for (uint64_t copy = copy_begin; copy < copy_end; ++copy) {
      destination[copy - page] = file_data[copy - address];
    }
  }
  return true;
}

bool ModuleMemoryTarget::Commit(void* context) {
  auto* target = static_cast<ModuleMemoryTarget*>(context);
  if (target == nullptr || !target->transaction_open_) return false;
  target->mapping_count_ = 0;
  target->transaction_open_ = false;
  return true;
}

void ModuleMemoryTarget::Rollback(void* context) {
  auto* target = static_cast<ModuleMemoryTarget*>(context);
  if (target == nullptr || !target->transaction_open_) return;
  while (target->mapping_count_ != 0) {
    const Mapping mapping = target->mappings_[--target->mapping_count_];
    if (target->operations_.unmap_page(target->operations_.context,
                                       target->address_space_root_,
                                       mapping.virtual_address)) {
      (void)target->operations_.free_page(target->operations_.context,
                                          mapping.physical_address);
    }
  }
  target->transaction_open_ = false;
}

}  // namespace ooos
