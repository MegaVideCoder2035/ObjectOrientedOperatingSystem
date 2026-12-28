#include "ooos/sleep_queue.h"

namespace ooos {

void ProcessSleepQueue::Initialize() {
  for (Entry& entry : entries_) entry = Entry{0, 0, false};
}

SleepQueueStatus ProcessSleepQueue::Add(ProcessId process,
                                        uint64_t deadline_ms) {
  if (process == 0 || deadline_ms == 0)
    return SleepQueueStatus::kInvalidProcess;
  Entry* available = nullptr;
  for (Entry& entry : entries_) {
    if (entry.occupied && entry.process == process)
      return SleepQueueStatus::kDuplicateProcess;
    if (!entry.occupied && available == nullptr) available = &entry;
  }
  if (available == nullptr) return SleepQueueStatus::kFull;
  *available = Entry{process, deadline_ms, true};
  return SleepQueueStatus::kOk;
}

bool ProcessSleepQueue::Remove(ProcessId process) {
  for (Entry& entry : entries_) {
    if (!entry.occupied || entry.process != process) continue;
    entry = Entry{0, 0, false};
    return true;
  }
  return false;
}

bool ProcessSleepQueue::PopExpired(uint64_t now_ms, ProcessId* process) {
  if (process == nullptr) return false;
  for (Entry& entry : entries_) {
    if (!entry.occupied || entry.deadline_ms > now_ms) continue;
    *process = entry.process;
    entry = Entry{0, 0, false};
    return true;
  }
  return false;
}

}  // namespace ooos
