#include <cstddef>
#include <cstdint>
#include <limits>

#include "test_harness.h"

extern "C" void* ooos_test_malloc(size_t size);
extern "C" void* ooos_test_calloc(size_t count, size_t size);
extern "C" void* ooos_test_realloc(void* memory, size_t size);
extern "C" void ooos_test_free(void* memory);
extern "C" void qsort(void* base, size_t count, size_t size,
                       int (*compare)(const void*, const void*));
extern "C" void* bsearch(const void* key, const void* base, size_t count,
                         size_t size,
                         int (*compare)(const void*, const void*));

namespace {

alignas(4096) uint8_t g_heap[8 * 1024 * 1024];
size_t g_heap_used = 0;
bool g_heap_fails = false;

int CompareInts(const void* left, const void* right) {
  const int first = *static_cast<const int*>(left);
  const int second = *static_cast<const int*>(right);
  return (first > second) - (first < second);
}

int BasicAllocationAndResize() {
  OOOS_CHECK(ooos_test_malloc(0) == nullptr);
  OOOS_CHECK(ooos_test_calloc(0, 12) == nullptr);
  ooos_test_free(nullptr);

  auto* bytes = static_cast<uint8_t*>(ooos_test_malloc(37));
  OOOS_CHECK(bytes != nullptr);
  OOOS_CHECK(reinterpret_cast<uintptr_t>(bytes) % 16 == 0);
  for (size_t index = 0; index < 37; ++index) bytes[index] = index + 1;

  auto* zeroed = static_cast<uint8_t*>(ooos_test_calloc(32, 4));
  OOOS_CHECK(zeroed != nullptr);
  for (size_t index = 0; index < 32 * 4; ++index)
    OOOS_CHECK(zeroed[index] == 0);

  auto* grown = static_cast<uint8_t*>(ooos_test_realloc(bytes, 96));
  OOOS_CHECK(grown != nullptr);
  for (size_t index = 0; index < 37; ++index)
    OOOS_CHECK(grown[index] == index + 1);
  OOOS_CHECK(ooos_test_realloc(grown, 24) == grown);
  ooos_test_free(grown);
  ooos_test_free(zeroed);
  return 0;
}

int OverflowAndFailedGrowth() {
  constexpr size_t kMaximum = std::numeric_limits<size_t>::max();
  OOOS_CHECK(ooos_test_malloc(kMaximum) == nullptr);
  OOOS_CHECK(ooos_test_calloc(kMaximum, 2) == nullptr);

  auto* original = static_cast<uint8_t*>(ooos_test_malloc(48));
  OOOS_CHECK(original != nullptr);
  for (size_t index = 0; index < 48; ++index) original[index] = 0xA5;

  g_heap_fails = true;
  OOOS_CHECK(ooos_test_malloc(4 * 1024 * 1024) == nullptr);
  OOOS_CHECK(ooos_test_realloc(original, 4 * 1024 * 1024) == nullptr);
  g_heap_fails = false;
  for (size_t index = 0; index < 48; ++index)
    OOOS_CHECK(original[index] == 0xA5);
  ooos_test_free(original);
  return 0;
}

int SortingAndSearching() {
  int values[] = {7, -2, 4, 4, 0, 19, 1};
  qsort(values, sizeof(values) / sizeof(values[0]), sizeof(values[0]),
        CompareInts);
  for (size_t index = 1; index < sizeof(values) / sizeof(values[0]); ++index)
    OOOS_CHECK(values[index - 1] <= values[index]);

  const int key = 4;
  auto* found = static_cast<const int*>(
      bsearch(&key, values, sizeof(values) / sizeof(values[0]), sizeof(values[0]),
              CompareInts));
  OOOS_CHECK(found != nullptr && *found == key);
  const int missing = 11;
  OOOS_CHECK(bsearch(&missing, values, sizeof(values) / sizeof(values[0]),
                     sizeof(values[0]), CompareInts) == nullptr);
  qsort(nullptr, 2, sizeof(int), CompareInts);
  qsort(values, 2, 0, CompareInts);
  return 0;
}

}  // namespace

extern "C" uint64_t ooos_userspace_test_heap_expand(uint64_t size,
                                                     uint64_t* base) {
  if (g_heap_fails || base == nullptr || size > sizeof(g_heap) - g_heap_used)
    return 1;
  const size_t aligned = (g_heap_used + 4095) & ~static_cast<size_t>(4095);
  if (aligned > sizeof(g_heap) || size > sizeof(g_heap) - aligned) return 1;
  *base = reinterpret_cast<uint64_t>(g_heap + aligned);
  g_heap_used = aligned + size;
  return 0;
}

int main() {
  const TestCase tests[] = {
      {"userspace.basic_allocation_resize", BasicAllocationAndResize},
      {"userspace.overflow_failed_growth", OverflowAndFailedGrowth},
      {"userspace.sort_search", SortingAndSearching},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
