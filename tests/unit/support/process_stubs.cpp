#include <cstdint>

#include "ooos/memory.h"

// Host-test stand-ins for the kernel memory functions used by process.cpp.
// They keep the process and scheduler tests independent of hardware page
// tables. Each address space root is a unique, non-zero fake address.
extern "C" uint64_t kernel_pml4[512] = {};

namespace ooos {
namespace {

uint64_t next_root = 0x200000;

}  // namespace

uint64_t AllocateAddressSpace() {
  const uint64_t root = next_root;
  next_root += kPageSize;
  return root;
}

MemoryStatus DestroyAddressSpace(uint64_t address_space_root) {
  if (address_space_root == 0) return MemoryStatus::kInvalidAddress;
  return MemoryStatus::kOk;
}

}  // namespace ooos
