#ifndef OOOS_CORE_ALLOCATOR_H_
#define OOOS_CORE_ALLOCATOR_H_

#include <stdint.h>

// Abstract allocator shared by the kernel and future userspace cstdlib.
// It knows nothing about page tables or syscalls. The runtime supplies one
// contiguous arena through MemoryProvider, and the allocator manages that arena
// with 1 KiB and 1 MiB chunk bitsets plus a ledger for small allocations.
namespace ooos::core {

constexpr uint64_t kKiB = 1024;
constexpr uint64_t kMiB = 1024 * 1024;

// Requests at or below this size use the small-allocation ledger.
constexpr uint64_t kSmallAllocationLimit = 800;
// Requests below this size use rounded 1 KiB chunks. Larger requests use
// rounded 1 MiB chunks.
constexpr uint64_t kKiBAllocationLimit = 900 * kKiB;

// Memory for the small ledger comes from the large allocator in this size.
constexpr uint64_t kLedgerSlabSize = 4 * kKiB;
constexpr uint32_t kMaximumLedgerSlabs = 64;

struct MemoryProvider {
  void* context;
  // Returns a contiguous arena of `size` bytes with `alignment` alignment, or
  // nullptr if the runtime cannot supply it.
  uint8_t* (*acquire)(void* context, uint64_t size, uint64_t alignment);
  // Returns a previously acquired arena to the runtime.
  void (*release)(void* context, uint8_t* memory, uint64_t size);
};

enum class AllocatorStatus {
  kOk,
  kInvalidSize,
  kOutOfMemory,
  kInvalidPointer,
  kNotInitialized,
};

class Allocator {
 public:
  // Leave the object trivially constructible so it can live in kernel BSS
  // without a C++ global constructor.
  Allocator() = default;

  // Acquires one arena of `arena_size` bytes from `provider`. The arena size
  // must be a non-zero multiple of 1 MiB. The allocator stores its bitsets at
  // the start of the arena and reserves that metadata before handing out
  // chunks.
  AllocatorStatus Initialize(const MemoryProvider& provider,
                             uint64_t arena_size);
  // Manages a caller-provided, KiB-aligned arena without acquiring or
  // releasing it through MemoryProvider. This lets a runtime keep allocator
  // control state in an adjacent heap page.
  AllocatorStatus InitializeArena(uint8_t* arena_base, uint64_t arena_size);
  void Shutdown();

  // Allocates at least `size` bytes. Returns nullptr when the arena is full or
  // the request is invalid. Small requests are not rounded to chunk sizes.
  void* Allocate(uint64_t size);

  // Frees memory returned by Allocate() with the same requested size. The
  // size selects the same allocation path used during allocation.
  AllocatorStatus Free(void* memory, uint64_t size);

  // Returns the number of KiB chunks that are currently free. Space inside a
  // partially used ledger slab counts as used.
  uint64_t FreeBytes() const;

  // Number of times the small ledger has run defragmentation. Exposed for
  // deterministic tests.
  uint32_t DefragmentationCount() const { return defragmentation_count_; }

 private:
  struct Slab {
    uint8_t* base;
    uint32_t size;
  };

  struct PortionHeader {
    uint32_t total_size;
    uint32_t requested_size;
    uint32_t used;
    uint32_t reserved;
  };

  static bool TestBit(const uint64_t* bits, uint64_t index);
  static void AssignBit(uint64_t* bits, uint64_t index, bool value);

  bool KiBChunkFree(uint64_t index) const;
  bool MiBChunkFree(uint64_t index) const;
  bool KiBUnusedRange(uint64_t start, uint64_t count) const;
  void AssignKiBRange(uint64_t start, uint64_t count, bool used);

  void* AllocateSmall(uint64_t size);
  void* AllocateKiBChunks(uint64_t chunk_count);
  void* AllocateMiBChunks(uint64_t chunk_count);
  AllocatorStatus FreeSmall(void* memory, uint64_t size);
  AllocatorStatus FreeKiBChunks(void* memory, uint64_t size);
  AllocatorStatus FreeMiBChunks(void* memory, uint64_t size);

  void* FindSmallPortion(uint64_t total_needed, uint64_t requested_size);
  bool AddLedgerSlab();
  bool ShouldDefragment() const;
  void Defragment();
  Slab* FindSlab(uint8_t* memory);

  MemoryProvider provider_;
  uint8_t* arena_base_;
  uint64_t arena_size_;
  bool owns_arena_;
  uint64_t* kib_bits_;
  uint64_t* mib_bits_;
  uint64_t kib_bit_count_;
  uint64_t mib_bit_count_;
  uint64_t kib_words_;
  uint64_t mib_words_;
  uint64_t metadata_kib_chunks_;
  Slab slabs_[kMaximumLedgerSlabs];
  uint32_t slab_count_;
  uint32_t total_portions_;
  uint32_t portions_after_defrag_;
  uint32_t defragmentation_count_;
};

}  // namespace ooos::core

#endif  // OOOS_CORE_ALLOCATOR_H_
