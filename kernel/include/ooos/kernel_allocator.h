#ifndef OOOS_KERNEL_ALLOCATOR_H_
#define OOOS_KERNEL_ALLOCATOR_H_

#include <stdint.h>

#include "core/allocator.h"

namespace ooos {

// Initializes the kernel's core allocator on a reserved kernel arena. The core
// allocator does not know how kernel memory is obtained; this module supplies
// the arena and will adapt it to Multiboot-managed memory later.
bool InitializeKernelAllocator();
void* KernelAllocate(uint64_t size);
core::AllocatorStatus KernelFree(void* memory, uint64_t size);
core::Allocator& KernelAllocator();

}  // namespace ooos

#endif  // OOOS_KERNEL_ALLOCATOR_H_
