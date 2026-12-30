#include "core/allocator.h"

#include <stddef.h>
#include <stdint.h>

namespace ooos::core {
namespace {

constexpr uint64_t kKiBChunksPerMiB = kMiB / kKiB;

}  // namespace

bool Allocator::TestBit(const uint64_t* bits, uint64_t index) {
  return (bits[index / 64] & (1ULL << (index % 64))) != 0;
}

void Allocator::AssignBit(uint64_t* bits, uint64_t index, bool value) {
  const uint64_t mask = 1ULL << (index % 64);
  if (value) {
    bits[index / 64] |= mask;
  } else {
    bits[index / 64] &= ~mask;
  }
}

bool Allocator::KiBChunkFree(uint64_t index) const {
  return index < kib_bit_count_ && !TestBit(kib_bits_, index);
}

bool Allocator::MiBChunkFree(uint64_t index) const {
  if (index >= mib_bit_count_ || TestBit(mib_bits_, index)) return false;
  const uint64_t start = index * kKiBChunksPerMiB;
  return KiBUnusedRange(start, kKiBChunksPerMiB);
}

bool Allocator::KiBUnusedRange(uint64_t start, uint64_t count) const {
  if (start > kib_bit_count_ || count > kib_bit_count_ - start) return false;
  for (uint64_t offset = 0; offset < count; ++offset) {
    if (!KiBChunkFree(start + offset)) return false;
  }
  return true;
}

void Allocator::AssignKiBRange(uint64_t start, uint64_t count, bool used) {
  for (uint64_t offset = 0; offset < count; ++offset) {
    AssignBit(kib_bits_, start + offset, used);
  }
}

AllocatorStatus Allocator::Initialize(const MemoryProvider& provider,
                                      uint64_t arena_size) {
  (void)InitializeArena(nullptr, 0);
  provider_ = provider;
  if (provider.acquire == nullptr || arena_size == 0 ||
      arena_size % kMiB != 0) {
    return AllocatorStatus::kInvalidSize;
  }
  // Chunk addresses are arena base plus whole KiB or MiB offsets. Request
  // MiB alignment so both chunk sizes are naturally aligned.
  uint8_t* arena = provider.acquire(provider.context, arena_size, kMiB);
  if (arena == nullptr) return AllocatorStatus::kOutOfMemory;

  const AllocatorStatus status = InitializeArena(arena, arena_size);
  if (status != AllocatorStatus::kOk) {
    if (provider.release != nullptr)
      provider.release(provider.context, arena, arena_size);
    return status;
  }
  provider_ = provider;
  owns_arena_ = true;
  return AllocatorStatus::kOk;
}

AllocatorStatus Allocator::InitializeArena(uint8_t* arena,
                                           uint64_t arena_size) {
  arena_base_ = nullptr;
  arena_size_ = 0;
  owns_arena_ = false;
  kib_bits_ = nullptr;
  mib_bits_ = nullptr;
  kib_bit_count_ = 0;
  mib_bit_count_ = 0;
  kib_words_ = 0;
  mib_words_ = 0;
  metadata_kib_chunks_ = 0;
  slab_count_ = 0;
  total_portions_ = 0;
  portions_after_defrag_ = 0;
  defragmentation_count_ = 0;
  provider_ = MemoryProvider{};
  if (arena == nullptr || arena_size == 0 || arena_size % kMiB != 0 ||
      reinterpret_cast<uintptr_t>(arena) % kKiB != 0) {
    return AllocatorStatus::kInvalidSize;
  }
  arena_base_ = arena;
  arena_size_ = arena_size;
  kib_bit_count_ = arena_size_ / kKiB;
  mib_bit_count_ = arena_size_ / kMiB;
  kib_words_ = (kib_bit_count_ + 63) / 64;
  mib_words_ = (mib_bit_count_ + 63) / 64;
  const uint64_t bitset_bytes = kib_words_ * sizeof(uint64_t) +
                                mib_words_ * sizeof(uint64_t);
  const uint64_t metadata_bytes =
      (bitset_bytes + kKiB - 1) & ~(kKiB - 1);
  if (metadata_bytes == 0 || metadata_bytes > arena_size_) {
    arena_base_ = nullptr;
    arena_size_ = 0;
    return AllocatorStatus::kInvalidSize;
  }
  metadata_kib_chunks_ = metadata_bytes / kKiB;

  kib_bits_ = reinterpret_cast<uint64_t*>(arena_base_);
  for (uint64_t word = 0; word < kib_words_; ++word) kib_bits_[word] = 0;
  mib_bits_ = reinterpret_cast<uint64_t*>(arena_base_ + kib_words_ * sizeof(uint64_t));
  for (uint64_t word = 0; word < mib_words_; ++word) mib_bits_[word] = 0;
  // Reserve the chunks that hold the bitsets themselves.
  AssignKiBRange(0, metadata_kib_chunks_, true);
  return AllocatorStatus::kOk;
}

void Allocator::Shutdown() {
  if (owns_arena_ && arena_base_ != nullptr && provider_.release != nullptr) {
    provider_.release(provider_.context, arena_base_, arena_size_);
  }
  arena_base_ = nullptr;
  arena_size_ = 0;
  owns_arena_ = false;
  kib_bits_ = nullptr;
  mib_bits_ = nullptr;
  kib_bit_count_ = 0;
  mib_bit_count_ = 0;
  kib_words_ = 0;
  mib_words_ = 0;
  metadata_kib_chunks_ = 0;
  slab_count_ = 0;
  total_portions_ = 0;
  portions_after_defrag_ = 0;
  defragmentation_count_ = 0;
}

void* Allocator::Allocate(uint64_t size) {
  if (arena_base_ == nullptr || size == 0) return nullptr;
  if (size <= kSmallAllocationLimit) return AllocateSmall(size);
  if (size < kKiBAllocationLimit) {
    const uint64_t chunks = (size + kKiB - 1) / kKiB;
    return AllocateKiBChunks(chunks);
  }
  const uint64_t chunks = (size + kMiB - 1) / kMiB;
  return AllocateMiBChunks(chunks);
}

AllocatorStatus Allocator::Free(void* memory, uint64_t size) {
  if (arena_base_ == nullptr) return AllocatorStatus::kNotInitialized;
  if (memory == nullptr || size == 0) return AllocatorStatus::kInvalidPointer;
  if (size <= kSmallAllocationLimit) return FreeSmall(memory, size);
  if (size < kKiBAllocationLimit) return FreeKiBChunks(memory, size);
  return FreeMiBChunks(memory, size);
}

uint64_t Allocator::FreeBytes() const {
  if (kib_bits_ == nullptr) return 0;
  uint64_t free_chunks = 0;
  for (uint64_t index = 0; index < kib_bit_count_; ++index) {
    if (!TestBit(kib_bits_, index)) ++free_chunks;
  }
  return free_chunks * kKiB;
}

void* Allocator::AllocateKiBChunks(uint64_t chunk_count) {
  if (chunk_count == 0 || chunk_count > kib_bit_count_) return nullptr;
  for (uint64_t start = 0; start + chunk_count <= kib_bit_count_; ++start) {
    if (!KiBUnusedRange(start, chunk_count)) continue;
    AssignKiBRange(start, chunk_count, true);
    return arena_base_ + start * kKiB;
  }
  return nullptr;
}

void* Allocator::AllocateMiBChunks(uint64_t chunk_count) {
  if (chunk_count == 0 || chunk_count > mib_bit_count_) return nullptr;
  for (uint64_t start = 0; start + chunk_count <= mib_bit_count_; ++start) {
    bool free = true;
    for (uint64_t index = start; index < start + chunk_count; ++index) {
      if (!MiBChunkFree(index)) {
        free = false;
        break;
      }
    }
    if (!free) continue;
    for (uint64_t index = start; index < start + chunk_count; ++index) {
      AssignBit(mib_bits_, index, true);
      AssignKiBRange(index * kKiBChunksPerMiB, kKiBChunksPerMiB, true);
    }
    return arena_base_ + start * kMiB;
  }
  return nullptr;
}

AllocatorStatus Allocator::FreeKiBChunks(void* memory, uint64_t size) {
  const uint64_t chunks = (size + kKiB - 1) / kKiB;
  const uintptr_t address = reinterpret_cast<uintptr_t>(memory);
  const uintptr_t base = reinterpret_cast<uintptr_t>(arena_base_);
  if (address < base) return AllocatorStatus::kInvalidPointer;
  const uint64_t offset = address - base;
  if (offset % kKiB != 0) return AllocatorStatus::kInvalidPointer;
  const uint64_t start = offset / kKiB;
  if (start < metadata_kib_chunks_ ||
      start > kib_bit_count_ || chunks > kib_bit_count_ - start) {
    return AllocatorStatus::kInvalidPointer;
  }
  // A chunk owned by a MiB allocation must be freed through the MiB path.
  for (uint64_t index = start; index < start + chunks; ++index) {
    if (!TestBit(kib_bits_, index)) return AllocatorStatus::kInvalidPointer;
    const uint64_t mib_index = index / kKiBChunksPerMiB;
    if (mib_index < mib_bit_count_ && TestBit(mib_bits_, mib_index)) {
      return AllocatorStatus::kInvalidPointer;
    }
  }
  AssignKiBRange(start, chunks, false);
  return AllocatorStatus::kOk;
}

AllocatorStatus Allocator::FreeMiBChunks(void* memory, uint64_t size) {
  const uint64_t chunks = (size + kMiB - 1) / kMiB;
  const uintptr_t address = reinterpret_cast<uintptr_t>(memory);
  const uintptr_t base = reinterpret_cast<uintptr_t>(arena_base_);
  if (address < base) return AllocatorStatus::kInvalidPointer;
  const uint64_t offset = address - base;
  if (offset % kMiB != 0) return AllocatorStatus::kInvalidPointer;
  const uint64_t start = offset / kMiB;
  if (start > mib_bit_count_ || chunks > mib_bit_count_ - start) {
    return AllocatorStatus::kInvalidPointer;
  }
  for (uint64_t index = start; index < start + chunks; ++index) {
    if (!TestBit(mib_bits_, index)) return AllocatorStatus::kInvalidPointer;
  }
  for (uint64_t index = start; index < start + chunks; ++index) {
    AssignBit(mib_bits_, index, false);
    AssignKiBRange(index * kKiBChunksPerMiB, kKiBChunksPerMiB, false);
  }
  return AllocatorStatus::kOk;
}

Allocator::Slab* Allocator::FindSlab(uint8_t* memory) {
  const uintptr_t address = reinterpret_cast<uintptr_t>(memory);
  for (uint32_t index = 0; index < slab_count_; ++index) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(slabs_[index].base);
    if (address >= base && address < base + slabs_[index].size) {
      return &slabs_[index];
    }
  }
  return nullptr;
}

void* Allocator::FindSmallPortion(uint64_t total_needed,
                                  uint64_t requested_size) {
  for (uint32_t slab_index = 0; slab_index < slab_count_; ++slab_index) {
    Slab& slab = slabs_[slab_index];
    uint32_t offset = 0;
    while (offset + sizeof(PortionHeader) <= slab.size) {
      PortionHeader* header =
          reinterpret_cast<PortionHeader*>(slab.base + offset);
      if (header->total_size < sizeof(PortionHeader) ||
          header->total_size > slab.size - offset) {
        break;
      }
      const uint32_t portion_size = header->total_size;
      if (header->used == 0 && portion_size >= total_needed) {
        const uint32_t remainder =
            portion_size - static_cast<uint32_t>(total_needed);
        if (remainder >= sizeof(PortionHeader)) {
          PortionHeader* split = reinterpret_cast<PortionHeader*>(
              slab.base + offset + total_needed);
          split->total_size = remainder;
          split->requested_size = 0;
          split->used = 0;
          split->reserved = 0;
          header->total_size = static_cast<uint32_t>(total_needed);
          ++total_portions_;
        }
        header->used = 1;
        header->requested_size = static_cast<uint32_t>(requested_size);
        return slab.base + offset + sizeof(PortionHeader);
      }
      offset += portion_size;
    }
  }
  return nullptr;
}

bool Allocator::ShouldDefragment() const {
  return portions_after_defrag_ > 0 &&
         total_portions_ >= portions_after_defrag_ * 2;
}

void Allocator::Defragment() {
  for (uint32_t slab_index = 0; slab_index < slab_count_; ++slab_index) {
    Slab& slab = slabs_[slab_index];
    uint32_t offset = 0;
    PortionHeader* previous = nullptr;
    while (offset + sizeof(PortionHeader) <= slab.size) {
      PortionHeader* current =
          reinterpret_cast<PortionHeader*>(slab.base + offset);
      if (current->total_size < sizeof(PortionHeader) ||
          current->total_size > slab.size - offset) {
        break;
      }
      const uint32_t portion_size = current->total_size;
      if (previous != nullptr && previous->used == 0 && current->used == 0) {
        previous->total_size += portion_size;
        if (total_portions_ > 0) --total_portions_;
      } else {
        previous = current;
      }
      offset += portion_size;
    }
  }
  portions_after_defrag_ = total_portions_;
  ++defragmentation_count_;
}

bool Allocator::AddLedgerSlab() {
  if (slab_count_ >= kMaximumLedgerSlabs) return false;
  uint8_t* memory = static_cast<uint8_t*>(
      AllocateKiBChunks(kLedgerSlabSize / kKiB));
  if (memory == nullptr) return false;
  slabs_[slab_count_].base = memory;
  slabs_[slab_count_].size = static_cast<uint32_t>(kLedgerSlabSize);
  ++slab_count_;
  PortionHeader* header = reinterpret_cast<PortionHeader*>(memory);
  header->total_size = static_cast<uint32_t>(kLedgerSlabSize);
  header->requested_size = 0;
  header->used = 0;
  header->reserved = 0;
  ++total_portions_;
  return true;
}

void* Allocator::AllocateSmall(uint64_t size) {
  constexpr uint64_t portion_alignment = alignof(max_align_t);
  const uint64_t unaligned_total = size + sizeof(PortionHeader);
  const uint64_t total_needed =
      (unaligned_total + portion_alignment - 1) & ~(portion_alignment - 1);
  if (total_needed > kLedgerSlabSize) return nullptr;
  if (ShouldDefragment()) Defragment();
  void* memory = FindSmallPortion(total_needed, size);
  if (memory != nullptr) return memory;
  Defragment();
  memory = FindSmallPortion(total_needed, size);
  if (memory != nullptr) return memory;
  if (!AddLedgerSlab()) return nullptr;
  return FindSmallPortion(total_needed, size);
}

AllocatorStatus Allocator::FreeSmall(void* memory, uint64_t size) {
  Slab* slab = FindSlab(static_cast<uint8_t*>(memory));
  if (slab == nullptr) return AllocatorStatus::kInvalidPointer;
  const uintptr_t address = reinterpret_cast<uintptr_t>(memory);
  const uintptr_t base = reinterpret_cast<uintptr_t>(slab->base);
  if (address < base + sizeof(PortionHeader)) {
    return AllocatorStatus::kInvalidPointer;
  }
  const uint64_t offset = address - base - sizeof(PortionHeader);
  if (offset + sizeof(PortionHeader) > slab->size) {
    return AllocatorStatus::kInvalidPointer;
  }
  PortionHeader* header =
      reinterpret_cast<PortionHeader*>(slab->base + offset);
  if (header->used == 0 || header->requested_size != size ||
      offset + header->total_size > slab->size) {
    return AllocatorStatus::kInvalidPointer;
  }
  header->used = 0;
  header->requested_size = 0;
  return AllocatorStatus::kOk;
}

}  // namespace ooos::core
