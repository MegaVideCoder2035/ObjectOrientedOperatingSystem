#include "ooos/kernel_allocator.h"

#include <stdint.h>

namespace ooos {
namespace {

// The kernel identity map covers this BSS arena. A future increment can
// replace this fixed arena with reserved Multiboot memory without changing the
// core allocator.
constexpr uint64_t kKernelArenaSize = 8ULL * core::kMiB;

alignas(core::kMiB) uint8_t kernel_arena[kKernelArenaSize];
bool kernel_arena_acquired = false;

uint8_t* AcquireKernelArena(void* context, uint64_t size, uint64_t alignment) {
  (void)context;
  if (size > kKernelArenaSize || kernel_arena_acquired) return nullptr;
  const uintptr_t address = reinterpret_cast<uintptr_t>(kernel_arena);
  if (address % alignment != 0) return nullptr;
  kernel_arena_acquired = true;
  return kernel_arena;
}

void ReleaseKernelArena(void* context, uint8_t* memory, uint64_t size) {
  (void)context;
  (void)size;
  if (memory == kernel_arena) kernel_arena_acquired = false;
}

core::Allocator g_kernel_allocator;

}  // namespace

bool InitializeKernelAllocator() {
  const core::MemoryProvider provider{nullptr, AcquireKernelArena,
                                      ReleaseKernelArena};
  return g_kernel_allocator.Initialize(provider, kKernelArenaSize) ==
         core::AllocatorStatus::kOk;
}

void* KernelAllocate(uint64_t size) {
  return g_kernel_allocator.Allocate(size);
}

core::AllocatorStatus KernelFree(void* memory, uint64_t size) {
  return g_kernel_allocator.Free(memory, size);
}

core::Allocator& KernelAllocator() { return g_kernel_allocator; }

}  // namespace ooos
