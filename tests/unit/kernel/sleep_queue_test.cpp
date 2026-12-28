#include <cstdint>

#include "ooos/sleep_queue.h"
#include "test_harness.h"

namespace {

using ooos::ProcessId;
using ooos::ProcessSleepQueue;
using ooos::SleepQueueStatus;

int DeadlinesAndRemoval() {
  ProcessSleepQueue queue;
  queue.Initialize();
  OOOS_CHECK(queue.Add(7, 3000) == SleepQueueStatus::kOk);
  OOOS_CHECK(queue.Add(8, 5000) == SleepQueueStatus::kOk);
  ProcessId process = 0;
  OOOS_CHECK(!queue.PopExpired(2999, &process));
  OOOS_CHECK(queue.PopExpired(3000, &process));
  OOOS_CHECK(process == 7);
  OOOS_CHECK(queue.Remove(8));
  OOOS_CHECK(!queue.PopExpired(5000, &process));
  OOOS_CHECK(!queue.Remove(8));
  OOOS_CHECK(!queue.PopExpired(6000, nullptr));
  return 0;
}

int ValidationAndCapacity() {
  ProcessSleepQueue queue;
  queue.Initialize();
  OOOS_CHECK(queue.Add(0, 100) == SleepQueueStatus::kInvalidProcess);
  OOOS_CHECK(queue.Add(1, 0) == SleepQueueStatus::kInvalidProcess);
  OOOS_CHECK(queue.Add(1, 100) == SleepQueueStatus::kOk);
  OOOS_CHECK(queue.Add(1, 200) == SleepQueueStatus::kDuplicateProcess);
  for (uint32_t index = 1; index < ProcessSleepQueue::kCapacity; ++index) {
    OOOS_CHECK(queue.Add(index + 1, index + 100) == SleepQueueStatus::kOk);
  }
  OOOS_CHECK(queue.Add(99, 999) == SleepQueueStatus::kFull);
  for (uint32_t index = 0; index < ProcessSleepQueue::kCapacity; ++index) {
    ProcessId process = 0;
    OOOS_CHECK(queue.PopExpired(1000, &process));
    OOOS_CHECK(process != 0);
  }
  ProcessId process = 0;
  OOOS_CHECK(!queue.PopExpired(1000, &process));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"sleep_queue.deadlines_and_removal", DeadlinesAndRemoval},
      {"sleep_queue.validation_and_capacity", ValidationAndCapacity},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
