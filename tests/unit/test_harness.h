#ifndef OOOS_TESTS_UNIT_TEST_HARNESS_H_
#define OOOS_TESTS_UNIT_TEST_HARNESS_H_

#include <cstdio>

// Use this macro inside a test function that returns int. It prints the
// failing file, line, and condition, then returns 1.
#define OOOS_CHECK(condition)                                             \
  do {                                                                    \
    if (!(condition)) {                                                   \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
      return 1;                                                           \
    }                                                                     \
  } while (false)

struct TestCase {
  const char* name;
  int (*run)();
};

inline int RunTests(const TestCase* tests, size_t count) {
  int failures = 0;
  for (size_t index = 0; index < count; ++index) {
    const int result = tests[index].run();
    if (result == 0) {
      std::printf("PASS %s\n", tests[index].name);
    } else {
      std::printf("FAIL %s\n", tests[index].name);
      ++failures;
    }
  }
  return failures == 0 ? 0 : 1;
}

#endif  // OOOS_TESTS_UNIT_TEST_HARNESS_H_
