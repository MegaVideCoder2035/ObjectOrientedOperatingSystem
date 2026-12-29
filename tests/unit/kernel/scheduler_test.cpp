#include <cstdint>

#include "ooos/process.h"
#include "test_harness.h"

namespace {

using ooos::Privilege;
using ooos::ProcessId;
using ooos::ProcessInfo;
using ooos::ProcessState;
using ooos::ProcessStatus;
using ooos::ProcessTable;
using ooos::Scheduler;
using ooos::ObjectRecord;

bool CreateUser(ProcessTable* processes, ProcessId* id) {
  return processes->Create(processes->RootProcess(), Privilege::kUser, id) ==
         ProcessStatus::kOk;
}

int RootAndCreate() {
  ProcessTable processes;
  processes.Initialize();
  const ProcessId root = processes.RootProcess();
  ProcessInfo info{};
  OOOS_CHECK(root != 0);
  OOOS_CHECK(processes.Get(root, &info));
  OOOS_CHECK(info.parent_id == 0);
  OOOS_CHECK(info.privilege == Privilege::kKernel);
  OOOS_CHECK(info.user_id == ooos::kSuperuserId);
  OOOS_CHECK(info.state == ProcessState::kRunning);
  OOOS_CHECK(processes.Get(root, nullptr) == false);
  OOOS_CHECK(!processes.Get(9999, &info));

  // A user parent cannot create a kernel process.
  ProcessId user = 0;
  OOOS_CHECK(CreateUser(&processes, &user));
  OOOS_CHECK(processes.Get(user, &info));
  OOOS_CHECK(info.user_id == ooos::kSuperuserId);
  ProcessId invalid = 0;
  OOOS_CHECK(processes.Create(user, Privilege::kKernel, &invalid) ==
             ProcessStatus::kPrivilegeViolation);
  // Unknown parent and null output are rejected.
  OOOS_CHECK(processes.Create(9999, Privilege::kUser, &invalid) ==
             ProcessStatus::kInvalidParent);
  OOOS_CHECK(processes.Create(root, Privilege::kUser, nullptr) ==
             ProcessStatus::kInvalidProcess);
  // Kernel children are allowed under the root kernel process.
  ProcessId kernel_child = 0;
  OOOS_CHECK(processes.Create(root, Privilege::kKernel, &kernel_child) ==
             ProcessStatus::kOk);
  OOOS_CHECK(processes.Get(kernel_child, &info));
  OOOS_CHECK(info.privilege == Privilege::kKernel);
  OOOS_CHECK(info.state == ProcessState::kRunnable);
  OOOS_CHECK(info.address_space_root != 0);
  OOOS_CHECK(processes.IsParent(root, user));
  OOOS_CHECK(!processes.IsParent(user, root));
  OOOS_CHECK(!processes.IsParent(root, 9999));
  OOOS_CHECK(user != kernel_child);
  return 0;
}

int ChildInheritsParentUserIdentity() {
  ProcessTable processes;
  processes.Initialize();
  ProcessId parent = 0;
  ProcessId child = 0;
  OOOS_CHECK(CreateUser(&processes, &parent));
  OOOS_CHECK(processes.Create(parent, Privilege::kUser, &child) ==
             ProcessStatus::kOk);
  ProcessInfo parent_info{};
  ProcessInfo child_info{};
  OOOS_CHECK(processes.Get(parent, &parent_info));
  OOOS_CHECK(processes.Get(child, &child_info));
  OOOS_CHECK(child_info.parent_id == parent);
  OOOS_CHECK(child_info.user_id == parent_info.user_id);
  return 0;
}

int ProcessTokenDelegation() {
  const ooos::PermissionTokenId tokens[] = {10, 20, 25, 30};
  const uint8_t dominance[] = {
      1, 0, 0, 0,
      1, 1, 0, 0,
      1, 0, 1, 0,
      1, 1, 1, 1,
  };
  ooos::PermissionPolicy policy{};
  OOOS_CHECK(policy.order.Initialize(tokens, 4, dominance, sizeof(dominance),
                                     10, 30));
  policy.superuser_token = 30;

  ProcessTable processes;
  processes.Initialize(&policy);
  ProcessInfo root{};
  OOOS_CHECK(processes.Get(processes.RootProcess(), &root));
  OOOS_CHECK(root.permission_tokens.count == 1);
  OOOS_CHECK(root.permission_tokens.tokens[0] == 30);

  const ooos::PermissionTokenId redundant_tokens[] = {10, 20, 20};
  ProcessId limited_child = 0;
  OOOS_CHECK(processes.CreateWithTokens(
                 processes.RootProcess(), Privilege::kUser,
                 redundant_tokens, 3, &limited_child) == ProcessStatus::kOk);
  ProcessInfo limited_info{};
  OOOS_CHECK(processes.Get(limited_child, &limited_info));
  OOOS_CHECK(limited_info.user_id == ooos::kSuperuserId);
  OOOS_CHECK(limited_info.permission_tokens.count == 1);
  OOOS_CHECK(limited_info.permission_tokens.tokens[0] == 20);
  ooos::ProcessCredentialSnapshot credentials{};
  OOOS_CHECK(processes.GetCredentialSnapshot(limited_child, &credentials));
  OOOS_CHECK(credentials.process_id == limited_child);
  OOOS_CHECK(credentials.user_id == ooos::kSuperuserId);
  OOOS_CHECK(credentials.user_tokens.count == 1 &&
             credentials.user_tokens.tokens[0] == 30);
  OOOS_CHECK(credentials.process_tokens.count == 1 &&
             credentials.process_tokens.tokens[0] == 20);

  ObjectRecord protected_object{100, 1, Privilege::kUser};
  protected_object.permissions.read.tokens[0] = 20;
  protected_object.permissions.read.count = 1;
  OOOS_CHECK(processes.CanAccessObject(limited_child, protected_object,
                                       ooos::PermissionKind::kRead));
  protected_object.permissions.read.tokens[0] = 30;
  OOOS_CHECK(!processes.CanAccessObject(limited_child, protected_object,
                                        ooos::PermissionKind::kRead));

  ProcessId inherited_child = 0;
  OOOS_CHECK(processes.Create(limited_child, Privilege::kUser,
                              &inherited_child) == ProcessStatus::kOk);
  ProcessInfo inherited_info{};
  OOOS_CHECK(processes.Get(inherited_child, &inherited_info));
  OOOS_CHECK(inherited_info.permission_tokens.count == 1);
  OOOS_CHECK(inherited_info.permission_tokens.tokens[0] == 20);

  ProcessId unauthorized = 0;
  const ooos::PermissionTokenId stronger[] = {30};
  OOOS_CHECK(processes.CreateWithTokens(limited_child, Privilege::kUser,
                                        stronger, 1, &unauthorized) ==
             ProcessStatus::kPermissionDenied);
  const ooos::PermissionTokenId incomparable[] = {25};
  OOOS_CHECK(processes.CreateWithTokens(limited_child, Privilege::kUser,
                                        incomparable, 1, &unauthorized) ==
             ProcessStatus::kPermissionDenied);
  const ooos::PermissionTokenId unknown[] = {999};
  OOOS_CHECK(processes.CreateWithTokens(limited_child, Privilege::kUser,
                                        unknown, 1, &unauthorized) ==
             ProcessStatus::kInvalidCredentials);
  OOOS_CHECK(processes.CreateWithTokens(limited_child, Privilege::kUser,
                                        nullptr, 1, &unauthorized) ==
             ProcessStatus::kInvalidCredentials);
  OOOS_CHECK(processes.CreateWithTokens(limited_child, Privilege::kUser,
                                        stronger, 0, &unauthorized) ==
             ProcessStatus::kInvalidCredentials);
  OOOS_CHECK(processes.CreateWithTokens(
                 limited_child, Privilege::kUser, stronger,
                 ooos::PermissionTokenOrder::kMaximumTokens + 1,
                 &unauthorized) == ProcessStatus::kInvalidCredentials);
  OOOS_CHECK(unauthorized == 0);

  OOOS_CHECK(processes.SetState(limited_child, ProcessState::kExited) ==
             ProcessStatus::kOk);
  OOOS_CHECK(!processes.GetCredentialSnapshot(limited_child, &credentials));
  OOOS_CHECK(processes.Create(limited_child, Privilege::kUser,
                              &unauthorized) == ProcessStatus::kInvalidParent);

  ooos::PermissionPolicy mismatched_policy = policy;
  mismatched_policy.superuser_token = 20;
  ProcessTable fail_closed;
  fail_closed.Initialize(&mismatched_policy);
  OOOS_CHECK(fail_closed.Create(fail_closed.RootProcess(), Privilege::kUser,
                                &unauthorized) ==
             ProcessStatus::kInvalidCredentials);
  return 0;
}

int TableFull() {
  ProcessTable processes;
  processes.Initialize();
  ProcessId last = 0;
  for (uint32_t index = 1; index < ProcessTable::kMaximumProcesses; ++index) {
    OOOS_CHECK(CreateUser(&processes, &last));
  }
  ProcessId overflow = 0;
  OOOS_CHECK(processes.Create(processes.RootProcess(), Privilege::kUser,
                              &overflow) == ProcessStatus::kTableFull);
  return 0;
}

int StateTransitions() {
  ProcessTable processes;
  processes.Initialize();
  ProcessId process = 0;
  OOOS_CHECK(CreateUser(&processes, &process));
  // Runnable to blocked and back.
  OOOS_CHECK(processes.SetState(process, ProcessState::kBlocked) ==
             ProcessStatus::kOk);
  OOOS_CHECK(processes.SetState(process, ProcessState::kRunning) ==
             ProcessStatus::kInvalidState);
  OOOS_CHECK(processes.SetState(process, ProcessState::kRunnable) ==
             ProcessStatus::kOk);
  // Runnable to running and back.
  OOOS_CHECK(processes.SetState(process, ProcessState::kRunning) ==
             ProcessStatus::kOk);
  OOOS_CHECK(processes.SetState(process, ProcessState::kBlocked) ==
             ProcessStatus::kOk);
  OOOS_CHECK(processes.SetState(process, ProcessState::kExited) ==
             ProcessStatus::kOk);
  // An exited process rejects every transition.
  OOOS_CHECK(processes.SetState(process, ProcessState::kRunnable) ==
             ProcessStatus::kInvalidState);
  OOOS_CHECK(processes.SetState(process, ProcessState::kExited) ==
             ProcessStatus::kInvalidState);
  OOOS_CHECK(processes.SetState(9999, ProcessState::kRunnable) ==
             ProcessStatus::kInvalidProcess);
  return 0;
}

int UserContext() {
  ProcessTable processes;
  processes.Initialize();
  ProcessId process = 0;
  OOOS_CHECK(CreateUser(&processes, &process));
  ProcessInfo::UserContext context{};
  OOOS_CHECK(!processes.GetUserContext(process, &context));
  OOOS_CHECK(!processes.GetUserContext(process, nullptr));
  ProcessInfo::UserContext value{};
  value.rip = 0x8000000000ULL;
  value.cs = 0x23;
  value.rflags = 0x202;
  value.rsp = 0x8000002000ULL;
  value.ss = 0x2B;
  value.registers[14] = 0x42;
  value.valid = true;
  OOOS_CHECK(processes.SetUserContext(process, value) == ProcessStatus::kOk);
  OOOS_CHECK(processes.GetUserContext(process, &context));
  OOOS_CHECK(context.rip == value.rip && context.rsp == value.rsp &&
             context.cs == value.cs && context.valid);
  OOOS_CHECK(context.registers[14] == 0x42);
  OOOS_CHECK(processes.SetUserContext(9999, value) ==
             ProcessStatus::kInvalidProcess);

  ooos::KernelContext kernel{};
  kernel.rsp = 0x200000;
  kernel.rip = 0x100000;
  kernel.cr3 = 0x300000;
  kernel.stack_top = 0x201000;
  kernel.valid = true;
  OOOS_CHECK(processes.SetKernelContext(process, kernel) == ProcessStatus::kOk);
  ooos::KernelContext read{};
  OOOS_CHECK(processes.GetKernelContext(process, &read));
  OOOS_CHECK(read.rsp == kernel.rsp && read.rip == kernel.rip &&
             read.cr3 == kernel.cr3 && read.stack_top == kernel.stack_top &&
             read.valid);
  OOOS_CHECK(processes.SetKernelContext(9999, kernel) ==
             ProcessStatus::kInvalidProcess);
  ooos::KernelContext invalid{};
  OOOS_CHECK(!processes.GetKernelContext(process, nullptr));
  // An unset context is not reported as valid.
  ProcessId fresh = 0;
  OOOS_CHECK(CreateUser(&processes, &fresh));
  OOOS_CHECK(!processes.GetKernelContext(fresh, &invalid));
  return 0;
}

int WakeResult() {
  ProcessTable processes;
  processes.Initialize();
  ProcessId user = 0;
  OOOS_CHECK(CreateUser(&processes, &user));
  // A user process without a saved context rejects a wake result.
  OOOS_CHECK(processes.SetWakeResult(user, 7) ==
             ProcessStatus::kInvalidState);
  ProcessInfo::UserContext context{};
  context.registers[14] = 0;
  context.valid = true;
  OOOS_CHECK(processes.SetUserContext(user, context) == ProcessStatus::kOk);
  OOOS_CHECK(processes.SetWakeResult(user, 0x99) == ProcessStatus::kOk);
  OOOS_CHECK(processes.GetUserContext(user, &context));
  OOOS_CHECK(context.registers[14] == 0x99);
  // Kernel processes ignore wake results and need no user context.
  ProcessId kernel = 0;
  OOOS_CHECK(processes.Create(processes.RootProcess(), Privilege::kKernel,
                              &kernel) == ProcessStatus::kOk);
  OOOS_CHECK(processes.SetWakeResult(kernel, 5) == ProcessStatus::kOk);
  OOOS_CHECK(processes.SetWakeResult(9999, 5) ==
             ProcessStatus::kInvalidProcess);
  return 0;
}

int RoundRobin() {
  ProcessTable processes;
  processes.Initialize();
  Scheduler scheduler;
  scheduler.Initialize(&processes);
  ProcessId first = 0;
  ProcessId second = 0;
  OOOS_CHECK(CreateUser(&processes, &first));
  OOOS_CHECK(CreateUser(&processes, &second));
  OOOS_CHECK(scheduler.Enqueue(first) == ProcessStatus::kOk);
  OOOS_CHECK(scheduler.Enqueue(second) == ProcessStatus::kOk);
  // Enqueue is idempotent.
  OOOS_CHECK(scheduler.Enqueue(first) == ProcessStatus::kOk);

  OOOS_CHECK(scheduler.ScheduleNext() == first);
  OOOS_CHECK(scheduler.CurrentProcess() == first);
  ProcessInfo info{};
  OOOS_CHECK(processes.Get(first, &info));
  OOOS_CHECK(info.state == ProcessState::kRunning);

  // The running process is skipped until it becomes runnable again.
  OOOS_CHECK(scheduler.ScheduleNext() == second);
  OOOS_CHECK(processes.SetState(first, ProcessState::kRunnable) ==
             ProcessStatus::kOk);
  OOOS_CHECK(scheduler.ScheduleNext() == first);
  return 0;
}

int BlockWakeAndExit() {
  ProcessTable processes;
  processes.Initialize();
  Scheduler scheduler;
  scheduler.Initialize(&processes);
  ProcessId first = 0;
  ProcessId second = 0;
  OOOS_CHECK(CreateUser(&processes, &first));
  OOOS_CHECK(CreateUser(&processes, &second));
  OOOS_CHECK(scheduler.Enqueue(first) == ProcessStatus::kOk);
  OOOS_CHECK(scheduler.Enqueue(second) == ProcessStatus::kOk);
  OOOS_CHECK(scheduler.ScheduleNext() == first);

  // Block removes the running process from the queue.
  OOOS_CHECK(scheduler.Block(first) == ProcessStatus::kOk);
  ProcessInfo info{};
  OOOS_CHECK(processes.Get(first, &info));
  OOOS_CHECK(info.state == ProcessState::kBlocked);
  OOOS_CHECK(scheduler.Enqueue(first) == ProcessStatus::kInvalidState);
  OOOS_CHECK(scheduler.ScheduleNext() == second);

  // Wake reinserts the blocked process as runnable.
  OOOS_CHECK(scheduler.Wake(first) == ProcessStatus::kOk);
  OOOS_CHECK(processes.Get(first, &info));
  OOOS_CHECK(info.state == ProcessState::kRunnable);
  OOOS_CHECK(scheduler.Wake(first) == ProcessStatus::kInvalidState);
  OOOS_CHECK(scheduler.Wake(9999) == ProcessStatus::kInvalidProcess);

  // Exit removes the process from the queue and sets it exited.
  OOOS_CHECK(scheduler.Exit(second) == ProcessStatus::kOk);
  OOOS_CHECK(processes.Get(second, &info));
  OOOS_CHECK(info.state == ProcessState::kExited);
  OOOS_CHECK(scheduler.Enqueue(second) == ProcessStatus::kInvalidState);
  OOOS_CHECK(scheduler.Exit(second) == ProcessStatus::kInvalidState);
  OOOS_CHECK(scheduler.Block(second) == ProcessStatus::kInvalidState);

  // Only the woken, runnable process remains schedulable.
  OOOS_CHECK(scheduler.ScheduleNext() == first);
  return 0;
}

int Destroy() {
  ProcessTable processes;
  processes.Initialize();
  ProcessId process = 0;
  OOOS_CHECK(CreateUser(&processes, &process));
  // A live process cannot be destroyed.
  OOOS_CHECK(processes.Destroy(process) == ProcessStatus::kInvalidState);
  // The root process cannot be destroyed.
  OOOS_CHECK(processes.Destroy(processes.RootProcess()) ==
             ProcessStatus::kPrivilegeViolation);
  OOOS_CHECK(processes.SetState(process, ProcessState::kExited) ==
             ProcessStatus::kOk);
  OOOS_CHECK(processes.Destroy(process) == ProcessStatus::kOk);
  ProcessInfo info{};
  OOOS_CHECK(!processes.Get(process, &info));
  OOOS_CHECK(processes.Destroy(process) == ProcessStatus::kInvalidProcess);
  OOOS_CHECK(processes.Destroy(9999) == ProcessStatus::kInvalidProcess);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"scheduler.root_and_create", RootAndCreate},
      {"scheduler.child_inherits_parent_user_identity",
       ChildInheritsParentUserIdentity},
      {"scheduler.process_token_delegation", ProcessTokenDelegation},
      {"scheduler.table_full", TableFull},
      {"scheduler.state_transitions", StateTransitions},
      {"scheduler.user_context", UserContext},
      {"scheduler.wake_result", WakeResult},
      {"scheduler.round_robin", RoundRobin},
      {"scheduler.block_wake_and_exit", BlockWakeAndExit},
      {"scheduler.destroy", Destroy},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
