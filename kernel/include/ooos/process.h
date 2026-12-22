#ifndef OOOS_KERNEL_PROCESS_H_
#define OOOS_KERNEL_PROCESS_H_

#include <stdint.h>

#include "ooos/object.h"

namespace ooos {

using ProcessId = ObjectId;

enum class ProcessState { kEmpty, kRunnable, kRunning, kBlocked, kExited };
enum class ProcessStatus {
  kOk,
  kInvalidParent,
  kPrivilegeViolation,
  kTableFull,
  kOutOfMemory,
  kInvalidProcess,
  kInvalidState,
  kTeardownFailed,
  kInvalidStartupInfo,
};

struct ProcessInfo {
  ProcessId id;
  ProcessId parent_id;
  Privilege privilege;
  ProcessState state;
  uint64_t address_space_root;
  struct UserContext {
    // General registers in the syscall and timer frame order (r15 at index 0
    // through rax at index 14).
    uint64_t registers[15];
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
    bool valid;
  } user_context;
};

class ProcessTable {
 public:
  static constexpr uint32_t kMaximumProcesses = 16;

  void Initialize();
  ProcessStatus Create(ProcessId parent_id, Privilege privilege,
                       ProcessId* process_id);
  ProcessStatus SetState(ProcessId process_id, ProcessState state);
  // Destroys an exited process's address space and releases its table slot.
  // The root kernel process and non-exited processes are rejected.
  ProcessStatus Destroy(ProcessId process_id);
  bool Get(ProcessId process_id, ProcessInfo* process) const;
  bool IsParent(ProcessId parent_id, ProcessId child_id) const;
  ProcessStatus SetUserContext(ProcessId process_id,
                               const ProcessInfo::UserContext& context);
  bool GetUserContext(ProcessId process_id,
                      ProcessInfo::UserContext* context) const;
  ProcessId RootProcess() const { return root_process_id_; }

 private:
  struct Slot {
    ProcessInfo info;
    bool occupied;
  };

  Slot slots_[kMaximumProcesses];
  ProcessId next_process_id_;
  ProcessId root_process_id_;
};

class Scheduler {
 public:
  void Initialize(ProcessTable* process_table);
  ProcessStatus Enqueue(ProcessId process_id);
  ProcessStatus Wake(ProcessId process_id);
  ProcessStatus Block(ProcessId process_id);
  ProcessStatus Exit(ProcessId process_id);
  ProcessId ScheduleNext();
  ProcessId CurrentProcess() const { return current_process_id_; }

 private:
  static constexpr uint32_t kQueueCapacity = ProcessTable::kMaximumProcesses;
  ProcessTable* process_table_;
  ProcessId queue_[kQueueCapacity];
  uint32_t queue_size_;
  uint32_t next_index_;
  ProcessId current_process_id_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_PROCESS_H_
