#include <cstddef>
#include <cstdint>

#include "core/runtime.h"
#include "test_harness.h"

namespace {

int MemcpyAndMemmove() {
  char source[] = "copy me";
  char destination[16] = {};
  OOOS_CHECK(memcpy(destination, source, sizeof(source)) == destination);
  OOOS_CHECK(memcmp(destination, source, sizeof(source)) == 0);

  char overlap[] = "abcdef";
  OOOS_CHECK(memmove(overlap + 2, overlap, 4) == overlap + 2);
  OOOS_CHECK(memcmp(overlap, "ababcd", 6) == 0);

  char backward[] = "abcdef";
  OOOS_CHECK(memmove(backward, backward + 2, 4) == backward);
  OOOS_CHECK(memcmp(backward, "cdefef", 6) == 0);

  OOOS_CHECK(memmove(backward, backward, 0) == backward);
  OOOS_CHECK(memmove(backward, backward, 3) == backward);
  return 0;
}

int SetCompareAndSearch() {
  unsigned char buffer[8];
  OOOS_CHECK(memset(buffer, 0x5A, sizeof(buffer)) == buffer);
  for (size_t index = 0; index < sizeof(buffer); ++index) {
    OOOS_CHECK(buffer[index] == 0x5A);
  }
  buffer[3] = 0x01;
  OOOS_CHECK(memchr(buffer, 0x01, sizeof(buffer)) == buffer + 3);
  OOOS_CHECK(memchr(buffer, 0xFF, sizeof(buffer)) == nullptr);
  OOOS_CHECK(memcmp(buffer, buffer, sizeof(buffer)) == 0);
  unsigned char other[8];
  memset(other, 0x5A, sizeof(other));
  OOOS_CHECK(memcmp(buffer, other, 3) == 0);
  OOOS_CHECK(memcmp(buffer, other, 4) < 0);
  OOOS_CHECK(memcmp(other, buffer, 4) > 0);
  return 0;
}

int LengthAndCompare() {
  OOOS_CHECK(strlen("") == 0);
  OOOS_CHECK(strlen("hello") == 5);
  OOOS_CHECK(strnlen("hello", 3) == 3);
  OOOS_CHECK(strnlen("hello", 10) == 5);
  OOOS_CHECK(strcmp("abc", "abc") == 0);
  OOOS_CHECK(strcmp("abc", "abd") < 0);
  OOOS_CHECK(strcmp("abd", "abc") > 0);
  OOOS_CHECK(strncmp("abcdef", "abcxyz", 3) == 0);
  OOOS_CHECK(strncmp("abcdef", "abcxyz", 4) < 0);
  OOOS_CHECK(strncmp("abc", "abc", 8) == 0);
  return 0;
}

int CopyAndConcat() {
  char buffer[32];
  OOOS_CHECK(strcpy(buffer, "hello") == buffer);
  OOOS_CHECK(strcmp(buffer, "hello") == 0);
  OOOS_CHECK(strcat(buffer, " world") == buffer);
  OOOS_CHECK(strcmp(buffer, "hello world") == 0);
  OOOS_CHECK(strncat(buffer, "!!!", 2) == buffer);
  OOOS_CHECK(strcmp(buffer, "hello world!!") == 0);

  char fixed[5];
  OOOS_CHECK(strncpy(fixed, "abcd", sizeof(fixed)) == fixed);
  OOOS_CHECK(memcmp(fixed, "abcd", 4) == 0);
  OOOS_CHECK(fixed[4] == '\0');

  char truncated[4];
  OOOS_CHECK(strncpy(truncated, "abcdef", sizeof(truncated)) == truncated);
  OOOS_CHECK(memcmp(truncated, "abcd", 4) == 0);

  char short_copy[8];
  memset(short_copy, 'x', sizeof(short_copy));
  OOOS_CHECK(strncpy(short_copy, "hi", sizeof(short_copy)) == short_copy);
  OOOS_CHECK(strcmp(short_copy, "hi") == 0);
  for (size_t index = 2; index < sizeof(short_copy); ++index) {
    OOOS_CHECK(short_copy[index] == '\0');
  }
  return 0;
}

int FindCharactersAndSubstring() {
  const char* text = "banana";
  OOOS_CHECK(strchr(text, 'a') == text + 1);
  OOOS_CHECK(strchr(text, 'z') == nullptr);
  OOOS_CHECK(strchr(text, '\0') == text + 6);
  OOOS_CHECK(strrchr(text, 'a') == text + 5);
  OOOS_CHECK(strrchr(text, 'z') == nullptr);

  OOOS_CHECK(strstr("abcdef", "cd") != nullptr);
  OOOS_CHECK(strcmp(strstr("abcdef", "cd"), "cdef") == 0);
  OOOS_CHECK(strstr("abcdef", "") != nullptr);
  OOOS_CHECK(strstr("abc", "abcd") == nullptr);
  OOOS_CHECK(strstr("abc", "z") == nullptr);
  return 0;
}

int SpanAndCharacterSetSearch() {
  const char sample[] = "abcdef";
  OOOS_CHECK(strspn("aaabxyz", "ab") == 4);
  OOOS_CHECK(strspn("xyz", "ab") == 0);
  OOOS_CHECK(strspn("abc", "") == 0);
  OOOS_CHECK(strcspn("abcde", "dx") == 3);
  OOOS_CHECK(strcspn("abc", "") == 3);
  OOOS_CHECK(strpbrk(sample, "xzde") == sample + 3);
  OOOS_CHECK(strpbrk("abcdef", "xyz") == nullptr);
  OOOS_CHECK(strpbrk("abc", "") == nullptr);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"runtime.memcpy_memmove", MemcpyAndMemmove},
      {"runtime.set_compare_search", SetCompareAndSearch},
      {"runtime.length_compare", LengthAndCompare},
      {"runtime.copy_concat", CopyAndConcat},
      {"runtime.find", FindCharactersAndSubstring},
      {"runtime.span_search", SpanAndCharacterSetSearch},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
