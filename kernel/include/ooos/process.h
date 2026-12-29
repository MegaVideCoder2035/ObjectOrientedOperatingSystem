#ifndef OOOS_KERNEL_PROCESS_H_
#define OOOS_KERNEL_PROCESS_H_

#include <stdint.h>

#include "ooos/object.h"
#include "ooos/permissions.h"

namespace ooos {

using ProcessId = ObjectId;
using UserId = uint64_t;

// Bootstrap identity used until the account/session service exists.
constexpr UserId kSuperuserId = 1;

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
  kInvalidCredentials,
  kPermissionDenied,
};

// Saved ring-0 context for a kernel-level service process. Offsets are
// fixed and used by the assembly context switchers in kernel/boot.S.
struct KernelContext {
  uint64_t rsp = 0;     // offset 0
  uint64_t rip = 0;     // offset 8
  uint64_t rflags = 0;  // offset 16
  uint64_t rbx = 0;     // offset 24
  uint64_t rbp = 0;     // offset 32
  uint64_t r12 = 0;     // offset 40
  uint64_t r13 = 0;     // offset 48
  uint64_t r14 = 0;     // offset 56
  uint64_t r15 = 0;     // offset 64
  uint64_t rdi = 0;     // offset 72
  uint64_t cr3 = 0;     // offset 80
  bool valid = false;   // offset 88
  uint64_t stack_top = 0;  // offset 96
};

struct ProcessInfo {
  ProcessId id;
  ProcessId parent_id;
  Privilege privilege;
  ProcessState state;
  uint64_t address_space_root;
  uint64_t user_heap_end;
  uint64_t user_heap_limit;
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
  KernelContext kernel_context;
  // Assigned only by the kernel launcher for filesystem-driver processes.
  // A module cannot choose or modify its trusted wire protocol version.
  uint16_t trusted_filesystem_protocol_version = 0;
  uint32_t trusted_filesystem_endpoint = 0;
  uint64_t trusted_filesystem_binding_id = 0;
  uint32_t exit_status = 0;
  uint32_t discovery_endpoint = 0;
  // Kernel-owned identity inherited by children. Startup data cannot override
  // the identity under which a process runs.
  UserId user_id = 0;
  // Kernel-owned process authority, normalized against the configured order.
  PermissionTokenSet permission_tokens{};
};

struct ProcessCredentialSnapshot {
  ProcessId process_id = 0;
  UserId user_id = 0;
  PermissionTokenSet user_tokens{};
  PermissionTokenSet process_tokens{};
};

class ProcessTable {
 public:
  static constexpr uint32_t kMaximumProcesses = 16;

  void Initialize(const PermissionPolicy* policy = nullptr);
  ProcessStatus Create(ProcessId parent_id, Privilege privilege,
                       ProcessId* process_id);
  // Kernel-only credential assignment. Every requested token must be implied
  // by a token held by the parent. Ordinary ProcessCreate inherits the parent
  // set and does not accept a user-provided token list.
  ProcessStatus CreateWithTokens(ProcessId parent_id, Privilege privilege,
                                 const PermissionTokenId* tokens,
                                 uint32_t token_count,
                                 ProcessId* process_id);
  bool CanAccessObject(ProcessId process_id, const ObjectRecord& object,
                       PermissionKind operation) const;
  bool GetCredentialSnapshot(ProcessId process_id,
                             ProcessCredentialSnapshot* snapshot) const;
  bool GetLiveCredentialSnapshotAt(uint32_t slot_index,
                                   ProcessCredentialSnapshot* snapshot) const;
  ProcessStatus SetState(ProcessId process_id, ProcessState state);
  ProcessStatus SetExitStatus(ProcessId process_id, uint32_t exit_status);
  // Destroys an exited process's address space and releases its table slot.
  // The root kernel process and non-exited processes are rejected.
  ProcessStatus Destroy(ProcessId process_id);
  bool Get(ProcessId process_id, ProcessInfo* process) const;
  bool IsParent(ProcessId parent_id, ProcessId child_id) const;
  ProcessStatus SetUserContext(ProcessId process_id,
                               const ProcessInfo::UserContext& context);
  ProcessStatus SetUserHeap(ProcessId process_id, uint64_t heap_start,
                            uint64_t heap_limit);
  ProcessStatus AdvanceUserHeap(ProcessId process_id, uint64_t new_end);
  ProcessStatus SetTrustedFilesystemProtocolVersion(ProcessId process_id,
                                                     uint16_t version);
  ProcessStatus SetTrustedFilesystemBinding(ProcessId process_id,
                                             uint32_t endpoint,
                                             uint64_t binding_id);
  ProcessStatus SetDiscoveryEndpoint(ProcessId process_id,
                                     uint32_t endpoint);
  bool GetUserContext(ProcessId process_id,
                      ProcessInfo::UserContext* context) const;
  // Stores a message wake result in the saved user frame. Kernel processes
  // have no user frame, so the result is ignored for them.
  ProcessStatus SetWakeResult(ProcessId process_id, uint64_t result);
  ProcessStatus SetKernelContext(ProcessId process_id,
                                 const KernelContext& context);
  bool GetKernelContext(ProcessId process_id, KernelContext* context) const;
  ProcessId RootProcess() const { return root_process_id_; }

 private:
  struct Slot {
    ProcessInfo info;
    // Keep user credentials out of ProcessInfo, which is copied by value on
    // scheduler and syscall paths.
    PermissionTokenSet user_permission_tokens;
    bool occupied;
  };

  Slot slots_[kMaximumProcesses];
  ProcessId next_process_id_;
  ProcessId root_process_id_;
  PermissionTokenOrder permission_order_;
  PermissionTokenId superuser_token_;
  bool permission_policy_valid_;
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
