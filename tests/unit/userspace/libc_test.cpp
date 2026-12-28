#include <cstddef>
#include <cstdint>
#include <limits.h>
#include <limits>
#include <setjmp.h>

#include "errno.h"
#include "test_harness.h"

extern "C" void* ooos_test_malloc(size_t size);
extern "C" void* ooos_test_calloc(size_t count, size_t size);
extern "C" void* ooos_test_realloc(void* memory, size_t size);
extern "C" void ooos_test_free(void* memory);
extern "C" [[noreturn]] void ooos_test_exit(int status);
extern "C" [[noreturn]] void ooos_test__Exit(int status);
extern "C" [[noreturn]] void ooos_test_abort();
extern "C" long ooos_test_strtol(const char* string, char** end, int base);
extern "C" unsigned long ooos_test_strtoul(const char* string, char** end,
                                             int base);
extern "C" int ooos_test_atoi(const char* string);
extern "C" int ooos_test_abs(int value);
extern "C" long ooos_test_labs(long value);
extern "C" int* __ooos_errno_location(void);
extern "C" void qsort(void* base, size_t count, size_t size,
                       int (*compare)(const void*, const void*));
extern "C" void* bsearch(const void* key, const void* base, size_t count,
                         size_t size,
                         int (*compare)(const void*, const void*));

namespace {

alignas(4096) uint8_t g_heap[8 * 1024 * 1024];
size_t g_heap_used = 0;
bool g_heap_fails = false;
jmp_buf g_exit_jump;
uint32_t g_exit_status = 0;

int& OoosErrno() { return *__ooos_errno_location(); }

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

int ProcessExitStatus() {
  if (setjmp(g_exit_jump) == 0) ooos_test_exit(-7);
  OOOS_CHECK(g_exit_status == static_cast<uint32_t>(-7));
  if (setjmp(g_exit_jump) == 0) ooos_test__Exit(23);
  OOOS_CHECK(g_exit_status == 23);
  if (setjmp(g_exit_jump) == 0) ooos_test_abort();
  OOOS_CHECK(g_exit_status == 134);
  return 0;
}

int IntegerConversionAndErrno() {
  OoosErrno() = 0;
  char* end = nullptr;
  OOOS_CHECK(ooos_test_strtol("  -0x2a!", &end, 0) == -42);
  OOOS_CHECK(*end == '!');
  OOOS_CHECK(OoosErrno() == 0);
  OOOS_CHECK(ooos_test_strtol("077x", &end, 0) == 63 && *end == 'x');
  OOOS_CHECK(ooos_test_strtol("-9223372036854775808z", &end, 10) == LONG_MIN);
  OOOS_CHECK(*end == 'z');
  OOOS_CHECK(ooos_test_strtoul("-1!", &end, 10) == ULONG_MAX && *end == '!');

  const char* no_digits = "  +x";
  OOOS_CHECK(ooos_test_strtol(no_digits, &end, 10) == 0);
  OOOS_CHECK(end == no_digits);
  OOOS_CHECK(ooos_test_strtol("12", &end, 1) == 0);
  OOOS_CHECK(end[0] == '1' && OoosErrno() == EINVAL);
  OOOS_CHECK(ooos_test_strtol("999999999999999999999999999999", &end, 10) ==
             LONG_MAX);
  OOOS_CHECK(*end == '\0' && OoosErrno() == ERANGE);
  OOOS_CHECK(ooos_test_atoi("-23") == -23);
  OOOS_CHECK(ooos_test_atoi("999999999999999999999") == INT_MAX);
  OOOS_CHECK(ooos_test_abs(-7) == 7);
  OOOS_CHECK(ooos_test_abs(INT_MIN) == INT_MIN && OoosErrno() == ERANGE);
  OOOS_CHECK(ooos_test_labs(LONG_MIN) == LONG_MIN && OoosErrno() == ERANGE);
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

extern "C" [[noreturn]] void ooos_userspace_test_exit(uint32_t status) {
  g_exit_status = status;
  longjmp(g_exit_jump, 1);
}

int main() {
  const TestCase tests[] = {
      {"userspace.basic_allocation_resize", BasicAllocationAndResize},
      {"userspace.overflow_failed_growth", OverflowAndFailedGrowth},
      {"userspace.sort_search", SortingAndSearching},
      {"userspace.process_exit_status", ProcessExitStatus},
      {"userspace.integer_conversion_errno", IntegerConversionAndErrno},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
