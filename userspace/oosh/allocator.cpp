#include "ooos/oosh_syntax.h"

#include <stdlib.h>

namespace ooos::oosh {
namespace {
void* Allocate(void*, uint64_t size, uint64_t alignment) {
  if (alignment > alignof(max_align_t)) return nullptr;
  return malloc(static_cast<size_t>(size));
}

void Release(void*, void* memory, uint64_t, uint64_t) { free(memory); }
}  // namespace

Allocator LibcAllocator() { return {nullptr, Allocate, Release}; }
}  // namespace ooos::oosh
