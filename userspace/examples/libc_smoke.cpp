#include <stddef.h>

#include "stdio.h"
#include "stdlib.h"
#include "string.h"

extern "C" char** environ;

namespace {

int CompareIntegers(const void* left, const void* right) {
  const int first = *static_cast<const int*>(left);
  const int second = *static_cast<const int*>(right);
  return (first > second) - (first < second);
}

}  // namespace

extern "C" int main(int argc, char** argv) {
  if (argc != 2 || strcmp(argv[0], "libc-smoke") != 0 ||
      strcmp(argv[1], "accepted") != 0) {
    return 11;
  }
  if (environ == nullptr || strcmp(environ[0], "OOOS_TEST=ready") != 0 ||
      environ[1] != nullptr) {
    return 12;
  }

  char* text = static_cast<char*>(malloc(8));
  if (text == nullptr) return 13;
  strcpy(text, "hello");
  char* resized = static_cast<char*>(realloc(text, 24));
  if (resized == nullptr) {
    free(text);
    return 14;
  }
  if (strcmp(resized, "hello") != 0) {
    free(resized);
    return 15;
  }
  free(resized);

  char formatted[32]{};
  if (snprintf(formatted, sizeof(formatted), "%s:%d:%x", "value", -17, 42) !=
          12 ||
      strcmp(formatted, "value:-17:2a") != 0) {
    return 17;
  }

  int values[] = {9, -4, 3, 1};
  qsort(values, sizeof(values) / sizeof(values[0]), sizeof(values[0]),
        CompareIntegers);
  for (size_t index = 1; index < sizeof(values) / sizeof(values[0]); ++index) {
    if (values[index - 1] > values[index]) return 16;
  }
  return 0;
}
