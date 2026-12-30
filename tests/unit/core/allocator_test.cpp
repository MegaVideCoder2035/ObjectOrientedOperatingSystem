#include <cstddef>
#include <cstdint>

#include "core/allocator.h"
#include "test_harness.h"

namespace {

using ooos::core::Allocator;
using ooos::core::AllocatorStatus;
using ooos::core::MemoryProvider;
using ooos::core::kKiB;
using ooos::core::kKiBAllocationLimit;
using ooos::core::kMiB;
using ooos::core::kSmallAllocationLimit;

constexpr uint64_t kArenaSize = 8 * kMiB;

alignas(kMiB) uint8_t g_arena[kArenaSize];

struct ProviderState {
  uint64_t acquire_count;
  uint64_t release_count;
  bool fail_acquire;
  uint8_t* last_released_base;
  uint64_t last_released_size;
};

uint8_t* TestAcquire(void* context, uint64_t size, uint64_t alignment) {
  ProviderState* state = static_cast<ProviderState*>(context);
  ++state->acquire_count;
  if (state->fail_acquire || size > kArenaSize || alignment > kMiB) {
    return nullptr;
  }
  return g_arena;
}

void TestRelease(void* context, uint8_t* memory, uint64_t size) {
  ProviderState* state = static_cast<ProviderState*>(context);
  ++state->release_count;
  state->last_released_base = memory;
  state->last_released_size = size;
}

MemoryProvider MakeProvider(ProviderState* state) {
  MemoryProvider provider{};
  provider.context = state;
  provider.acquire = TestAcquire;
  provider.release = TestRelease;
  return provider;
}

int InitializationValidation() {
  ProviderState state = {};
  Allocator allocator{};
  OOOS_CHECK(allocator.Allocate(16) == nullptr);
  OOOS_CHECK(allocator.Free(g_arena, 16) == AllocatorStatus::kNotInitialized);
  OOOS_CHECK(allocator.FreeBytes() == 0);

  MemoryProvider missing = {};
  OOOS_CHECK(allocator.Initialize(missing, kMiB) ==
             AllocatorStatus::kInvalidSize);
  OOOS_CHECK(allocator.Initialize(MakeProvider(&state), 0) ==
             AllocatorStatus::kInvalidSize);
  OOOS_CHECK(allocator.Initialize(MakeProvider(&state), kMiB + 1) ==
             AllocatorStatus::kInvalidSize);
  OOOS_CHECK(state.acquire_count == 0);

  state.fail_acquire = true;
  OOOS_CHECK(allocator.Initialize(MakeProvider(&state), kMiB) ==
             AllocatorStatus::kOutOfMemory);
  state.fail_acquire = false;

  OOOS_CHECK(allocator.Initialize(MakeProvider(&state), kArenaSize) ==
             AllocatorStatus::kOk);
  OOOS_CHECK(state.acquire_count == 2);
  OOOS_CHECK(allocator.FreeBytes() > 0);
  OOOS_CHECK(allocator.FreeBytes() < kArenaSize);

  Allocator second{};
  OOOS_CHECK(second.Initialize(MakeProvider(&state), kArenaSize) ==
             AllocatorStatus::kOk);
  allocator.Shutdown();
  OOOS_CHECK(state.release_count == 1);
  OOOS_CHECK(state.last_released_base == g_arena);
  OOOS_CHECK(state.last_released_size == kArenaSize);
  OOOS_CHECK(allocator.Allocate(16) == nullptr);
  second.Shutdown();
  OOOS_CHECK(state.release_count == 2);
  return 0;
}

int KiBAndMiBAllocations() {
  ProviderState state = {};
  Allocator allocator{};
  OOOS_CHECK(allocator.Initialize(MakeProvider(&state), kArenaSize) ==
             AllocatorStatus::kOk);

  void* one = allocator.Allocate(1);
  void* boundary = allocator.Allocate(kSmallAllocationLimit);
  OOOS_CHECK(one != nullptr);
  OOOS_CHECK(boundary != nullptr);
  OOOS_CHECK(one != boundary);
  OOOS_CHECK(static_cast<uint8_t*>(one) + 1 <=
             static_cast<uint8_t*>(boundary));
  OOOS_CHECK(allocator.Free(boundary, kSmallAllocationLimit) ==
             AllocatorStatus::kOk);
  OOOS_CHECK(allocator.Free(one, 1) == AllocatorStatus::kOk);

  // An 801-byte request rounds up to one KiB chunk, so the next KiB request
  // lands at least a KiB away.
  void* small_large = allocator.Allocate(kSmallAllocationLimit + 1);
  OOOS_CHECK(small_large != nullptr);
  const uintptr_t base = reinterpret_cast<uintptr_t>(small_large);
  OOOS_CHECK(base % kKiB == 0);
  void* next_kib = allocator.Allocate(2 * kKiB + 1);
  OOOS_CHECK(next_kib != nullptr);
  OOOS_CHECK(reinterpret_cast<uintptr_t>(next_kib) % kKiB == 0);
  OOOS_CHECK(reinterpret_cast<uintptr_t>(next_kib) >= base + kKiB);
  OOOS_CHECK(allocator.Free(next_kib, 2 * kKiB + 1) == AllocatorStatus::kOk);
  OOOS_CHECK(allocator.Free(small_large, kSmallAllocationLimit + 1) ==
             AllocatorStatus::kOk);

  void* near_boundary = allocator.Allocate(kKiBAllocationLimit - 1);
  OOOS_CHECK(near_boundary != nullptr);
  OOOS_CHECK(allocator.Free(near_boundary, kKiBAllocationLimit - 1) ==
             AllocatorStatus::kOk);

  const uint64_t before_mib = allocator.FreeBytes();
  void* mib = allocator.Allocate(kKiBAllocationLimit);
  OOOS_CHECK(mib != nullptr);
  OOOS_CHECK(reinterpret_cast<uintptr_t>(mib) % kMiB == 0);
  OOOS_CHECK(before_mib - allocator.FreeBytes() == kMiB);
  OOOS_CHECK(allocator.Free(mib, kKiBAllocationLimit) == AllocatorStatus::kOk);
  OOOS_CHECK(allocator.FreeBytes() == before_mib);

  OOOS_CHECK(allocator.Allocate(kArenaSize + kMiB) == nullptr);
  OOOS_CHECK(allocator.Allocate(0) == nullptr);
  OOOS_CHECK(allocator.Free(nullptr, 16) == AllocatorStatus::kInvalidPointer);
  OOOS_CHECK(allocator.Free(g_arena, 0) == AllocatorStatus::kInvalidPointer);

  allocator.Shutdown();
  return 0;
}

int InvalidAndDoubleFree() {
  ProviderState state = {};
  Allocator allocator{};
  OOOS_CHECK(allocator.Initialize(MakeProvider(&state), kArenaSize) ==
             AllocatorStatus::kOk);

  void* kib = allocator.Allocate(2 * kKiB);
  OOOS_CHECK(kib != nullptr);
  OOOS_CHECK(allocator.Free(kib, 2 * kKiB) == AllocatorStatus::kOk);
  OOOS_CHECK(allocator.Free(kib, 2 * kKiB) ==
             AllocatorStatus::kInvalidPointer);

  // The metadata at the start of the arena must not be freeable.
  OOOS_CHECK(allocator.Free(g_arena, kKiB) == AllocatorStatus::kInvalidPointer);

  // A KiB pointer cannot be freed through the MiB path.
  void* second = allocator.Allocate(2 * kKiB);
  OOOS_CHECK(second != nullptr);
  OOOS_CHECK(allocator.Free(second, kMiB) == AllocatorStatus::kInvalidPointer);
  OOOS_CHECK(allocator.Free(second, 2 * kKiB) == AllocatorStatus::kOk);

  // A MiB pointer cannot be freed through the KiB path.
  void* mib = allocator.Allocate(kMiB);
  OOOS_CHECK(mib != nullptr);
  OOOS_CHECK(allocator.Free(mib, kKiB) == AllocatorStatus::kInvalidPointer);
  OOOS_CHECK(allocator.Free(mib, kMiB) == AllocatorStatus::kOk);
  OOOS_CHECK(allocator.Free(mib, kMiB) == AllocatorStatus::kInvalidPointer);

  allocator.Shutdown();
  return 0;
}

int SmallLedgerAndDefragmentation() {
  ProviderState state = {};
  Allocator allocator{};
  OOOS_CHECK(allocator.Initialize(MakeProvider(&state), kArenaSize) ==
             AllocatorStatus::kOk);

  void* pointers[64];
  for (uint64_t index = 0; index < 64; ++index) {
    pointers[index] = allocator.Allocate(32);
    OOOS_CHECK(pointers[index] != nullptr);
  }
  for (uint64_t index = 0; index < 64; ++index) {
    OOOS_CHECK(allocator.Free(pointers[index], 32) == AllocatorStatus::kOk);
  }
  OOOS_CHECK(allocator.Free(pointers[0], 32) ==
             AllocatorStatus::kInvalidPointer);

  // Fill one ledger slab with 32-byte portions, free them all, then request a
  // portion that fits only after adjacent free portions merge.
  const uint64_t before_defrag = allocator.DefragmentationCount();
  void* filled[85];
  for (uint64_t index = 0; index < 85; ++index) {
    filled[index] = allocator.Allocate(32);
    OOOS_CHECK(filled[index] != nullptr);
  }
  for (uint64_t index = 0; index < 85; ++index) {
    OOOS_CHECK(allocator.Free(filled[index], 32) == AllocatorStatus::kOk);
  }
  void* merged = allocator.Allocate(kSmallAllocationLimit);
  OOOS_CHECK(merged != nullptr);
  OOOS_CHECK(allocator.DefragmentationCount() > before_defrag);
  OOOS_CHECK(allocator.Free(merged, kSmallAllocationLimit) ==
             AllocatorStatus::kOk);

  allocator.Shutdown();
  return 0;
}

int SmallPortionsPreserveAlignment() {
  ProviderState state = {};
  Allocator allocator{};
  OOOS_CHECK(allocator.Initialize(MakeProvider(&state), kArenaSize) ==
             AllocatorStatus::kOk);

  void* first = allocator.Allocate(1);
  void* second = allocator.Allocate(3);
  void* third = allocator.Allocate(17);
  OOOS_CHECK(first != nullptr && second != nullptr && third != nullptr);
  OOOS_CHECK(reinterpret_cast<uintptr_t>(first) % alignof(max_align_t) == 0);
  OOOS_CHECK(reinterpret_cast<uintptr_t>(second) % alignof(max_align_t) == 0);
  OOOS_CHECK(reinterpret_cast<uintptr_t>(third) % alignof(max_align_t) == 0);
  OOOS_CHECK(allocator.Free(second, 3) == AllocatorStatus::kOk);
  OOOS_CHECK(allocator.Free(first, 1) == AllocatorStatus::kOk);
  OOOS_CHECK(allocator.Free(third, 17) == AllocatorStatus::kOk);

  // Splitting and coalescing odd-sized portions must keep every following
  // header aligned for the allocator's metadata loads and stores.
  void* replacement = allocator.Allocate(19);
  OOOS_CHECK(replacement != nullptr);
  OOOS_CHECK(reinterpret_cast<uintptr_t>(replacement) % alignof(max_align_t) ==
             0);
  OOOS_CHECK(allocator.Free(replacement, 19) == AllocatorStatus::kOk);
  allocator.Shutdown();
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"allocator.initialization_validation", InitializationValidation},
      {"allocator.kib_mib_allocations", KiBAndMiBAllocations},
      {"allocator.invalid_double_free", InvalidAndDoubleFree},
      {"allocator.small_ledger_defragmentation", SmallLedgerAndDefragmentation},
      {"allocator.small_portions_preserve_alignment",
       SmallPortionsPreserveAlignment},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
