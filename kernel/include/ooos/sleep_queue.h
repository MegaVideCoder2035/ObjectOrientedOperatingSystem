#ifndef OOOS_KERNEL_SLEEP_QUEUE_H_
#define OOOS_KERNEL_SLEEP_QUEUE_H_

#include <stdint.h>

#include "ooos/process.h"

namespace ooos {

enum class SleepQueueStatus { kOk, kInvalidProcess, kDuplicateProcess, kFull };

class ProcessSleepQueue {
 public:
  static constexpr uint32_t kCapacity = ProcessTable::kMaximumProcesses;

  void Initialize();
  SleepQueueStatus Add(ProcessId process, uint64_t deadline_ms);
  bool Remove(ProcessId process);
  bool PopExpired(uint64_t now_ms, ProcessId* process);

 private:
  struct Entry {
    ProcessId process;
    uint64_t deadline_ms;
    bool occupied;
  };

  Entry entries_[kCapacity]{};
};

}  // namespace ooos

#endif  // OOOS_KERNEL_SLEEP_QUEUE_H_
