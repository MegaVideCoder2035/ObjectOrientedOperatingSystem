#include <stddef.h>
#include <stdint.h>
#include <limits.h>

void* operator new(size_t, void* address) noexcept { return address; }
void operator delete(void*, void*) noexcept {}

#include "core/allocator.h"
#include "errno.h"
#include "stdio.h"
#include "ooos/user_syscall.h"

extern "C" char** environ;

#if defined(OOOS_USERSPACE_HOST_TEST)
extern "C" uint64_t ooos_userspace_test_heap_expand(uint64_t size,
                                                     uint64_t* base);
extern "C" [[noreturn]] void ooos_userspace_test_exit(uint32_t status);
#endif

namespace {

constexpr uint64_t kPageBytes = 4096;
constexpr uint64_t kMiB = 1024 * 1024;
constexpr uint64_t kMallocAlignment = 16;
constexpr uint64_t kAllocationMagic = 0x4F4F4F53414C4C4FULL;

struct Pool {
  Pool* next;
  uint64_t arena_size;
  ooos::core::Allocator allocator;
};

struct alignas(16) AllocationHeader {
  Pool* pool;
  uint64_t allocation_size;
  uint64_t magic;
  void* allocation_base;
  uint64_t requested_size;
};

Pool* g_first_pool = nullptr;
Pool* g_last_pool = nullptr;
int g_errno = 0;

int DigitValue(uint8_t character) {
  if (character >= '0' && character <= '9') return character - '0';
  if (character >= 'a' && character <= 'z') return character - 'a' + 10;
  if (character >= 'A' && character <= 'Z') return character - 'A' + 10;
  return -1;
}

bool IsSpace(uint8_t character) {
  return character == ' ' || character == '\t' || character == '\n' ||
         character == '\v' || character == '\f' || character == '\r';
}

struct ParsedInteger {
  unsigned long magnitude;
  const char* end;
  bool negative;
  bool converted;
  bool overflow;
};

ParsedInteger ParseInteger(const char* string, int requested_base,
                           unsigned long positive_limit,
                           unsigned long negative_limit) {
  ParsedInteger parsed{0, string, false, false, false};
  if (string == nullptr) return parsed;
  const char* cursor = string;
  while (IsSpace(static_cast<uint8_t>(*cursor))) ++cursor;
  if (*cursor == '+' || *cursor == '-') {
    parsed.negative = *cursor == '-';
    ++cursor;
  }

  int base = requested_base;
  if (base == 0 || base == 16) {
    if (cursor[0] == '0' && (cursor[1] == 'x' || cursor[1] == 'X') &&
        DigitValue(static_cast<uint8_t>(cursor[2])) >= 0 &&
        DigitValue(static_cast<uint8_t>(cursor[2])) < 16) {
      base = 16;
      cursor += 2;
    }
  }
  if (base == 0) base = *cursor == '0' ? 8 : 10;
  if (base < 2 || base > 36) return parsed;

  const unsigned long limit =
      parsed.negative ? negative_limit : positive_limit;
  for (;;) {
    const int digit = DigitValue(static_cast<uint8_t>(*cursor));
    if (digit < 0 || digit >= base) break;
    parsed.converted = true;
    if (!parsed.overflow) {
      const unsigned long unsigned_digit = static_cast<unsigned long>(digit);
      if (parsed.magnitude > limit / static_cast<unsigned long>(base) ||
          (parsed.magnitude == limit / static_cast<unsigned long>(base) &&
           unsigned_digit > limit % static_cast<unsigned long>(base))) {
        parsed.overflow = true;
      } else {
        parsed.magnitude =
            parsed.magnitude * static_cast<unsigned long>(base) +
            unsigned_digit;
      }
    }
    ++cursor;
  }
  if (parsed.converted) parsed.end = cursor;
  return parsed;
}

[[noreturn]] void TerminateProcess(int status) {
#if defined(OOOS_USERSPACE_HOST_TEST)
  ooos_userspace_test_exit(static_cast<uint32_t>(status));
#else
  (void)ooos::userspace::NativeCall(
      ooos::module::NativeSyscall::kExit, static_cast<uint32_t>(status));
#endif
  for (;;) __asm__ volatile("pause");
}

uint64_t CallHeapExpand(uint64_t size, uint64_t* base) {
#if defined(OOOS_USERSPACE_HOST_TEST)
  return ooos_userspace_test_heap_expand(size, base);
#else
  return ooos::userspace::NativeCall(
      ooos::module::NativeSyscall::kHeapExpand, size,
      reinterpret_cast<uint64_t>(base));
#endif
}

uint64_t RoundUp(uint64_t value, uint64_t alignment) {
  if (value > UINT64_MAX - (alignment - 1)) return 0;
  return (value + alignment - 1) & ~(alignment - 1);
}

Pool* AddPool(uint64_t allocation_size) {
  uint64_t arena_size = RoundUp(allocation_size, kMiB);
  // MiB-class allocations also need room for the allocator's in-arena
  // bitsets, so reserve one additional MiB beyond their rounded payload.
  if (allocation_size >= ooos::core::kKiBAllocationLimit) {
    if (arena_size == 0 || arena_size > UINT64_MAX - kMiB) return nullptr;
    arena_size += kMiB;
  }
  if (arena_size == 0 || arena_size > UINT64_MAX - kPageBytes) return nullptr;
  const uint64_t extent_size = arena_size + kPageBytes;
  uint64_t base = 0;
  if (CallHeapExpand(extent_size, &base) != 0 || base == 0) return nullptr;

  Pool* pool = new (reinterpret_cast<void*>(base)) Pool{};
  pool->next = nullptr;
  pool->arena_size = arena_size;
  auto* arena = reinterpret_cast<uint8_t*>(base + kPageBytes);
  if (pool->allocator.InitializeArena(arena, arena_size) !=
      ooos::core::AllocatorStatus::kOk) {
    return nullptr;
  }
  if (g_last_pool == nullptr) {
    g_first_pool = pool;
  } else {
    g_last_pool->next = pool;
  }
  g_last_pool = pool;
  return pool;
}

void* AllocateFromPool(Pool* pool, uint64_t requested_size,
                       uint64_t allocation_size) {
  void* allocation_base = pool->allocator.Allocate(allocation_size);
  if (allocation_base == nullptr) return nullptr;
  const uint64_t first_user_address =
      reinterpret_cast<uint64_t>(allocation_base) + sizeof(AllocationHeader);
  const uint64_t user_address =
      RoundUp(first_user_address, kMallocAlignment);
  if (user_address == 0) {
    (void)pool->allocator.Free(allocation_base, allocation_size);
    return nullptr;
  }
  auto* header = reinterpret_cast<AllocationHeader*>(
      user_address - sizeof(AllocationHeader));
  header->pool = pool;
  header->allocation_size = allocation_size;
  header->magic = kAllocationMagic;
  header->allocation_base = allocation_base;
  header->requested_size = requested_size;
  return reinterpret_cast<void*>(user_address);
}

uint8_t* ElementAt(uint8_t* base, uint64_t index, uint64_t size) {
  return base + index * size;
}

void SwapElements(uint8_t* left, uint8_t* right, uint64_t size) {
  for (uint64_t index = 0; index < size; ++index) {
    const uint8_t temporary = left[index];
    left[index] = right[index];
    right[index] = temporary;
  }
}

void SiftDown(uint8_t* base, uint64_t root, uint64_t end, uint64_t size,
              int (*compare)(const void*, const void*)) {
  while (root < end / 2) {
    uint64_t child = root * 2 + 1;
    if (child + 1 < end &&
        compare(ElementAt(base, child, size),
                ElementAt(base, child + 1, size)) < 0) {
      ++child;
    }
    if (compare(ElementAt(base, root, size), ElementAt(base, child, size)) >=
        0) {
      return;
    }
    SwapElements(ElementAt(base, root, size), ElementAt(base, child, size),
                 size);
    root = child;
  }
}

}  // namespace

extern "C" int* __ooos_errno_location(void) { return &g_errno; }

extern "C" void* malloc(size_t size) {
  if (size == 0 ||
      size > UINT64_MAX - sizeof(AllocationHeader) - (kMallocAlignment - 1))
    return nullptr;
  const uint64_t allocation_size =
      size + sizeof(AllocationHeader) + kMallocAlignment - 1;
  for (Pool* pool = g_first_pool; pool != nullptr; pool = pool->next) {
    if (void* result = AllocateFromPool(pool, size, allocation_size))
      return result;
  }
  Pool* pool = AddPool(allocation_size);
  return pool == nullptr
             ? nullptr
             : AllocateFromPool(pool, size, allocation_size);
}

extern "C" void* calloc(size_t count, size_t size) {
  if (count != 0 && size > UINT64_MAX / count) return nullptr;
  const uint64_t total = static_cast<uint64_t>(count) * size;
  auto* memory = static_cast<uint8_t*>(malloc(total));
  if (memory == nullptr) return nullptr;
  for (uint64_t index = 0; index < total; ++index) memory[index] = 0;
  return memory;
}

extern "C" void free(void* memory) {
  if (memory == nullptr) return;
  auto* header = static_cast<AllocationHeader*>(memory) - 1;
  if (header->magic != kAllocationMagic || header->pool == nullptr) return;
  Pool* pool = header->pool;
  const uint64_t allocation_size = header->allocation_size;
  void* allocation_base = header->allocation_base;
  header->magic = 0;
  (void)pool->allocator.Free(allocation_base, allocation_size);
}

extern "C" char* getenv(const char* name) {
  if (name == nullptr || name[0] == '\0') return nullptr;
  for (const char* cursor = name; *cursor != '\0'; ++cursor)
    if (*cursor == '=') return nullptr;
  if (environ == nullptr) return nullptr;
  for (char** entry = environ; *entry != nullptr; ++entry) {
    size_t index = 0;
    while (name[index] != '\0' && (*entry)[index] == name[index]) ++index;
    if (name[index] == '\0' && (*entry)[index] == '=')
      return *entry + index + 1;
  }
  return nullptr;
}

extern "C" long strtol(const char* string, char** end, int base) {
  const unsigned long positive_limit = static_cast<unsigned long>(LONG_MAX);
  const unsigned long negative_limit = positive_limit + 1;
  const ParsedInteger parsed =
      ParseInteger(string, base, positive_limit, negative_limit);
  if (end != nullptr) {
    *end = const_cast<char*>(parsed.converted ? parsed.end : string);
  }
  if (string == nullptr || (base != 0 && (base < 2 || base > 36))) {
    errno = EINVAL;
    return 0;
  }
  if (parsed.overflow) {
    errno = ERANGE;
    return parsed.negative ? LONG_MIN : LONG_MAX;
  }
  if (!parsed.converted || parsed.magnitude == 0) return 0;
  if (parsed.negative) {
    if (parsed.magnitude == negative_limit) return LONG_MIN;
    return -static_cast<long>(parsed.magnitude);
  }
  return static_cast<long>(parsed.magnitude);
}

extern "C" unsigned long strtoul(const char* string, char** end, int base) {
  const ParsedInteger parsed =
      ParseInteger(string, base, ULONG_MAX, ULONG_MAX);
  if (end != nullptr) {
    *end = const_cast<char*>(parsed.converted ? parsed.end : string);
  }
  if (string == nullptr || (base != 0 && (base < 2 || base > 36))) {
    errno = EINVAL;
    return 0;
  }
  if (parsed.overflow) {
    errno = ERANGE;
    return ULONG_MAX;
  }
  return parsed.negative ? 0UL - parsed.magnitude : parsed.magnitude;
}

extern "C" int atoi(const char* string) {
  const long value = strtol(string, nullptr, 10);
  if (value > INT_MAX) {
    errno = ERANGE;
    return INT_MAX;
  }
  if (value < INT_MIN) {
    errno = ERANGE;
    return INT_MIN;
  }
  return static_cast<int>(value);
}

extern "C" int abs(int value) {
  if (value == INT_MIN) {
    errno = ERANGE;
    return INT_MIN;
  }
  return value < 0 ? -value : value;
}

extern "C" long labs(long value) {
  if (value == LONG_MIN) {
    errno = ERANGE;
    return LONG_MIN;
  }
  return value < 0 ? -value : value;
}

extern "C" [[noreturn]] void exit(int status) {
#if !defined(OOOS_USERSPACE_HOST_TEST)
  (void)fflush(nullptr);
#endif
  TerminateProcess(status);
}

extern "C" [[noreturn]] void _Exit(int status) {
  TerminateProcess(status);
}

extern "C" [[noreturn]] void abort() { TerminateProcess(134); }

extern "C" void* realloc(void* memory, size_t size) {
  if (memory == nullptr) return malloc(size);
  if (size == 0) {
    free(memory);
    return nullptr;
  }

  auto* old_header = static_cast<AllocationHeader*>(memory) - 1;
  if (old_header->magic != kAllocationMagic || old_header->pool == nullptr)
    return nullptr;
  if (size <= old_header->requested_size) {
    old_header->requested_size = size;
    return memory;
  }

  void* replacement = malloc(size);
  if (replacement == nullptr) return nullptr;
  auto* destination = static_cast<uint8_t*>(replacement);
  auto* source = static_cast<const uint8_t*>(memory);
  for (uint64_t index = 0; index < old_header->requested_size; ++index)
    destination[index] = source[index];
  free(memory);
  return replacement;
}

extern "C" void qsort(void* base, size_t count, size_t size,
                      int (*compare)(const void*, const void*)) {
  if (base == nullptr || compare == nullptr || count < 2 || size == 0 ||
      count > UINT64_MAX / size) {
    return;
  }
  auto* bytes = static_cast<uint8_t*>(base);
  uint64_t root = count / 2;
  while (root > 0) {
    --root;
    SiftDown(bytes, root, count, size, compare);
  }
  uint64_t end = count;
  while (end > 1) {
    --end;
    SwapElements(bytes, ElementAt(bytes, end, size), size);
    SiftDown(bytes, 0, end, size, compare);
  }
}

extern "C" void* bsearch(const void* key, const void* base, size_t count,
                         size_t size,
                         int (*compare)(const void*, const void*)) {
  if (key == nullptr || base == nullptr || compare == nullptr || size == 0 ||
      count > UINT64_MAX / size) {
    return nullptr;
  }
  auto* bytes = const_cast<uint8_t*>(static_cast<const uint8_t*>(base));
  uint64_t first = 0;
  uint64_t last = count;
  while (first < last) {
    const uint64_t middle = first + (last - first) / 2;
    uint8_t* element = ElementAt(bytes, middle, size);
    const int order = compare(key, element);
    if (order < 0) {
      last = middle;
    } else if (order > 0) {
      first = middle + 1;
    } else {
      return element;
    }
  }
  return nullptr;
}
