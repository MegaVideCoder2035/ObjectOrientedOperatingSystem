#include "ooos/process.h"

#include <stdint.h>

#include "ooos/memory.h"

extern "C" uint64_t kernel_pml4[];

namespace ooos {
namespace {

bool IsLive(const ProcessInfo& process) {
  return process.state != ProcessState::kEmpty &&
         process.state != ProcessState::kExited;
}

bool ValidTransition(ProcessState from, ProcessState to) {
  switch (from) {
    case ProcessState::kRunnable:
      return to == ProcessState::kRunning || to == ProcessState::kBlocked ||
             to == ProcessState::kExited;
    case ProcessState::kRunning:
      return to == ProcessState::kRunnable || to == ProcessState::kBlocked ||
             to == ProcessState::kExited;
    case ProcessState::kBlocked:
      return to == ProcessState::kRunnable || to == ProcessState::kExited;
    case ProcessState::kEmpty:
    case ProcessState::kExited:
      return false;
  }
  return false;
}

}  // namespace

void ProcessTable::Initialize(const PermissionPolicy* policy) {
  static constexpr PermissionTokenId kDefaultToken[] = {1};
  static constexpr uint8_t kDefaultDominance[] = {1};
  permission_policy_valid_ = false;
  superuser_token_ = 0;
  if (policy == nullptr) {
    permission_policy_valid_ = permission_order_.Initialize(
        kDefaultToken, 1, kDefaultDominance, sizeof(kDefaultDominance), 1, 1);
    superuser_token_ = 1;
  } else if (policy->superuser_token == policy->order.Strongest() &&
             policy->superuser_token != 0 &&
             policy->order.Contains(policy->superuser_token)) {
    permission_order_ = policy->order;
    superuser_token_ = policy->superuser_token;
    permission_policy_valid_ = true;
  }
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    slots_[index].occupied = false;
    slots_[index].info = ProcessInfo{};
    slots_[index].user_permission_tokens = PermissionTokenSet{};
  }
  next_process_id_ = 2;
  root_process_id_ = 1;
  slots_[0].occupied = true;
  slots_[0].info = ProcessInfo{
      root_process_id_, 0, Privilege::kKernel, ProcessState::kRunning,
      reinterpret_cast<uint64_t>(kernel_pml4), 0, 0, {}, {}};
  slots_[0].info.user_id = kSuperuserId;
  if (permission_policy_valid_) {
    slots_[0].info.permission_tokens.tokens[0] = superuser_token_;
    slots_[0].info.permission_tokens.count = 1;
    slots_[0].user_permission_tokens.tokens[0] = superuser_token_;
    slots_[0].user_permission_tokens.count = 1;
  }
}

ProcessStatus ProcessTable::Create(ProcessId parent_id, Privilege privilege,
                                    ProcessId* process_id) {
  if (process_id == nullptr) return ProcessStatus::kInvalidProcess;
  ProcessInfo parent{};
  if (!Get(parent_id, &parent) || !IsLive(parent))
    return ProcessStatus::kInvalidParent;
  return CreateWithTokens(parent_id, privilege,
                          parent.permission_tokens.tokens,
                          parent.permission_tokens.count, process_id);
}

ProcessStatus ProcessTable::CreateWithTokens(
    ProcessId parent_id, Privilege privilege,
    const PermissionTokenId* tokens, uint32_t token_count,
    ProcessId* process_id) {
  if (process_id == nullptr) return ProcessStatus::kInvalidProcess;
  ProcessInfo parent{};
  if (!Get(parent_id, &parent) || !IsLive(parent)) {
    return ProcessStatus::kInvalidParent;
  }
  if (!permission_policy_valid_ || tokens == nullptr || token_count == 0 ||
      token_count > PermissionTokenOrder::kMaximumTokens) {
    return ProcessStatus::kInvalidCredentials;
  }
  if (privilege == Privilege::kKernel && parent.privilege != Privilege::kKernel) {
    return ProcessStatus::kPrivilegeViolation;
  }
  PermissionTokenSet child_tokens{};
  for (uint32_t index = 0; index < token_count; ++index) {
    if (!permission_order_.Contains(tokens[index]))
      return ProcessStatus::kInvalidCredentials;
    if (!HasPermission(permission_order_, parent.permission_tokens.tokens,
                       parent.permission_tokens.count, &tokens[index], 1)) {
      return ProcessStatus::kPermissionDenied;
    }
    child_tokens.tokens[index] = tokens[index];
  }
  if (!NormalizePermissionTokens(permission_order_, child_tokens.tokens,
                                 token_count, &child_tokens.count)) {
    return ProcessStatus::kInvalidCredentials;
  }
  uint32_t free_slot = kMaximumProcesses;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied) {
      free_slot = index;
      break;
    }
  }
  if (free_slot == kMaximumProcesses) return ProcessStatus::kTableFull;

  const uint64_t address_space_root = AllocateAddressSpace();
  if (address_space_root == 0) return ProcessStatus::kOutOfMemory;

  ProcessInfo info{next_process_id_++, parent_id, privilege,
                   ProcessState::kRunnable, address_space_root, 0, 0, {}, {}};
  info.user_id = parent.user_id;
  info.permission_tokens = child_tokens;
  PermissionTokenSet user_tokens{};
  for (const Slot& candidate : slots_) {
    if (candidate.occupied && candidate.info.id == parent_id) {
      user_tokens = candidate.user_permission_tokens;
      break;
    }
  }
  slots_[free_slot] = Slot{info, user_tokens, true};
  *process_id = info.id;
  return ProcessStatus::kOk;
}

bool ProcessTable::CanAccessObject(ProcessId process_id,
                                   const ObjectRecord& object,
                                   PermissionKind operation) const {
  const Slot* caller = nullptr;
  for (const Slot& candidate : slots_) {
    if (candidate.occupied && candidate.info.id == process_id) {
      caller = &candidate;
      break;
    }
  }
  if (caller == nullptr || !IsLive(caller->info)) return false;
  return ooos::CanAccessObject(
      permission_order_, object, caller->user_permission_tokens.tokens,
      caller->user_permission_tokens.count,
      caller->info.permission_tokens.tokens,
      caller->info.permission_tokens.count, operation);
}

bool ProcessTable::GetCredentialSnapshot(
    ProcessId process_id, ProcessCredentialSnapshot* snapshot) const {
  if (snapshot == nullptr) return false;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    const Slot& slot = slots_[index];
    if (!slot.occupied || slot.info.id != process_id ||
        !IsLive(slot.info) || slot.info.privilege != Privilege::kUser) {
      continue;
    }
    *snapshot = ProcessCredentialSnapshot{
        slot.info.id, slot.info.user_id, slot.user_permission_tokens,
        slot.info.permission_tokens};
    return true;
  }
  return false;
}

bool ProcessTable::GetLiveCredentialSnapshotAt(
    uint32_t slot_index, ProcessCredentialSnapshot* snapshot) const {
  if (snapshot == nullptr || slot_index >= kMaximumProcesses) return false;
  const Slot& slot = slots_[slot_index];
  if (!slot.occupied || !IsLive(slot.info) ||
      slot.info.privilege != Privilege::kUser) {
    return false;
  }
  *snapshot = ProcessCredentialSnapshot{
      slot.info.id, slot.info.user_id, slot.user_permission_tokens,
      slot.info.permission_tokens};
  return true;
}

ProcessStatus ProcessTable::SetState(ProcessId process_id, ProcessState state) {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (slots_[index].occupied && slots_[index].info.id == process_id) {
      if (!ValidTransition(slots_[index].info.state, state))
        return ProcessStatus::kInvalidState;
      slots_[index].info.state = state;
      return ProcessStatus::kOk;
    }
  }
  return ProcessStatus::kInvalidProcess;
}

ProcessStatus ProcessTable::SetExitStatus(ProcessId process_id,
                                           uint32_t exit_status) {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].info.id != process_id)
      continue;
    if (slots_[index].info.state == ProcessState::kEmpty ||
        slots_[index].info.state == ProcessState::kExited) {
      return ProcessStatus::kInvalidState;
    }
    slots_[index].info.exit_status = exit_status;
    return ProcessStatus::kOk;
  }
  return ProcessStatus::kInvalidProcess;
}

ProcessStatus ProcessTable::SetDiscoveryEndpoint(ProcessId process_id,
                                                  uint32_t endpoint) {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].info.id != process_id)
      continue;
    slots_[index].info.discovery_endpoint = endpoint;
    return ProcessStatus::kOk;
  }
  return ProcessStatus::kInvalidProcess;
}

ProcessStatus ProcessTable::Destroy(ProcessId process_id) {
  if (process_id == root_process_id_) return ProcessStatus::kPrivilegeViolation;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].info.id != process_id) continue;
    if (slots_[index].info.state != ProcessState::kExited)
      return ProcessStatus::kInvalidState;
    if (DestroyAddressSpace(slots_[index].info.address_space_root) !=
        MemoryStatus::kOk) {
      return ProcessStatus::kTeardownFailed;
    }
    slots_[index] = Slot{ProcessInfo{}, PermissionTokenSet{}, false};
    return ProcessStatus::kOk;
  }
  return ProcessStatus::kInvalidProcess;
}

bool ProcessTable::Get(ProcessId process_id, ProcessInfo* process) const {
  if (process == nullptr) return false;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (slots_[index].occupied && slots_[index].info.id == process_id) {
      *process = slots_[index].info;
      return true;
    }
  }
  return false;
}

bool ProcessTable::IsParent(ProcessId parent_id, ProcessId child_id) const {
  ProcessInfo child{};
  return Get(child_id, &child) && child.parent_id == parent_id;
}

ProcessStatus ProcessTable::SetUserContext(
    ProcessId process_id, const ProcessInfo::UserContext& context) {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (slots_[index].occupied && slots_[index].info.id == process_id) {
      slots_[index].info.user_context = context;
      return ProcessStatus::kOk;
    }
  }
  return ProcessStatus::kInvalidProcess;
}

bool ProcessTable::GetUserContext(
    ProcessId process_id, ProcessInfo::UserContext* context) const {
  if (context == nullptr) return false;
  ProcessInfo process{};
  if (!Get(process_id, &process) || !process.user_context.valid) return false;
  *context = process.user_context;
  return true;
}

ProcessStatus ProcessTable::SetUserHeap(ProcessId process_id,
                                        uint64_t heap_start,
                                        uint64_t heap_limit) {
  if (heap_start == 0 || heap_start > heap_limit ||
      heap_start % kPageSize != 0 || heap_limit % kPageSize != 0) {
    return ProcessStatus::kInvalidStartupInfo;
  }
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].info.id != process_id)
      continue;
    ProcessInfo& info = slots_[index].info;
    if (info.privilege != Privilege::kUser ||
        info.state == ProcessState::kExited) {
      return ProcessStatus::kPrivilegeViolation;
    }
    info.user_heap_end = heap_start;
    info.user_heap_limit = heap_limit;
    return ProcessStatus::kOk;
  }
  return ProcessStatus::kInvalidProcess;
}

ProcessStatus ProcessTable::AdvanceUserHeap(ProcessId process_id,
                                            uint64_t new_end) {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].info.id != process_id)
      continue;
    ProcessInfo& info = slots_[index].info;
    if (info.privilege != Privilege::kUser || info.user_heap_end == 0 ||
        new_end <= info.user_heap_end || new_end > info.user_heap_limit ||
        new_end % kPageSize != 0) {
      return ProcessStatus::kInvalidState;
    }
    info.user_heap_end = new_end;
    return ProcessStatus::kOk;
  }
  return ProcessStatus::kInvalidProcess;
}

ProcessStatus ProcessTable::SetTrustedFilesystemProtocolVersion(
    ProcessId process_id, uint16_t version) {
  if (version != 1 && version != 2)
    return ProcessStatus::kInvalidStartupInfo;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].info.id != process_id)
      continue;
    ProcessInfo& info = slots_[index].info;
    if (info.privilege != Privilege::kUser ||
        info.state == ProcessState::kExited ||
        info.trusted_filesystem_protocol_version != 0) {
      return ProcessStatus::kPrivilegeViolation;
    }
    info.trusted_filesystem_protocol_version = version;
    return ProcessStatus::kOk;
  }
  return ProcessStatus::kInvalidProcess;
}

ProcessStatus ProcessTable::SetTrustedFilesystemBinding(ProcessId process_id,
                                                         uint32_t endpoint,
                                                         uint64_t binding_id) {
  if (endpoint == 0 || binding_id == 0)
    return ProcessStatus::kInvalidStartupInfo;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].info.id != process_id)
      continue;
    ProcessInfo& info = slots_[index].info;
    if (info.privilege != Privilege::kUser ||
        info.state == ProcessState::kExited ||
        info.trusted_filesystem_protocol_version == 0) {
      return ProcessStatus::kPrivilegeViolation;
    }
    if (info.trusted_filesystem_endpoint != 0) {
      return info.trusted_filesystem_endpoint == endpoint &&
                     info.trusted_filesystem_binding_id == binding_id
                 ? ProcessStatus::kOk
                 : ProcessStatus::kInvalidState;
    }
    info.trusted_filesystem_endpoint = endpoint;
    info.trusted_filesystem_binding_id = binding_id;
    return ProcessStatus::kOk;
  }
  return ProcessStatus::kInvalidProcess;
}

ProcessStatus ProcessTable::SetWakeResult(ProcessId process_id,
                                           uint64_t result) {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].info.id != process_id)
      continue;
    ProcessInfo& info = slots_[index].info;
    if (info.privilege == Privilege::kKernel) return ProcessStatus::kOk;
    if (!info.user_context.valid) return ProcessStatus::kInvalidState;
    info.user_context.registers[14] = result;
    return ProcessStatus::kOk;
  }
  return ProcessStatus::kInvalidProcess;
}

ProcessStatus ProcessTable::SetKernelContext(
    ProcessId process_id, const KernelContext& context) {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (slots_[index].occupied && slots_[index].info.id == process_id) {
      slots_[index].info.kernel_context = context;
      return ProcessStatus::kOk;
    }
  }
  return ProcessStatus::kInvalidProcess;
}

bool ProcessTable::GetKernelContext(ProcessId process_id,
                                    KernelContext* context) const {
  if (context == nullptr) return false;
  ProcessInfo process{};
  if (!Get(process_id, &process) || !process.kernel_context.valid) return false;
  *context = process.kernel_context;
  return true;
}

void Scheduler::Initialize(ProcessTable* process_table) {
  process_table_ = process_table;
  queue_size_ = 0;
  next_index_ = 0;
  current_process_id_ = 0;
}

ProcessStatus Scheduler::Enqueue(ProcessId process_id) {
  ProcessInfo process{};
  if (process_table_ == nullptr || !process_table_->Get(process_id, &process))
    return ProcessStatus::kInvalidProcess;
  if (queue_size_ == kQueueCapacity) return ProcessStatus::kTableFull;
  if (process.state == ProcessState::kExited ||
      process.state == ProcessState::kBlocked) return ProcessStatus::kInvalidState;
  for (uint32_t index = 0; index < queue_size_; ++index) {
    if (queue_[index] == process_id) return ProcessStatus::kOk;
  }
  queue_[queue_size_++] = process_id;
  if (process.state == ProcessState::kRunnable) return ProcessStatus::kOk;
  const ProcessStatus status =
      process_table_->SetState(process_id, ProcessState::kRunnable);
  if (status != ProcessStatus::kOk) --queue_size_;
  return status;
}

ProcessStatus Scheduler::Block(ProcessId process_id) {
  ProcessInfo process{};
  if (process_table_ == nullptr || !process_table_->Get(process_id, &process))
    return ProcessStatus::kInvalidProcess;
  if (process.state != ProcessState::kRunning &&
      process.state != ProcessState::kRunnable) {
    return ProcessStatus::kInvalidState;
  }

  for (uint32_t index = 0; index < queue_size_; ++index) {
    if (queue_[index] != process_id) continue;
    for (uint32_t move = index + 1; move < queue_size_; ++move)
      queue_[move - 1] = queue_[move];
    --queue_size_;
    if (queue_size_ == 0) {
      next_index_ = 0;
    } else if (index < next_index_) {
      --next_index_;
    } else if (next_index_ >= queue_size_) {
      next_index_ = 0;
    }
    break;
  }
  return process_table_->SetState(process_id, ProcessState::kBlocked);
}

ProcessStatus Scheduler::Wake(ProcessId process_id) {
  ProcessInfo process{};
  if (process_table_ == nullptr || !process_table_->Get(process_id, &process))
    return ProcessStatus::kInvalidProcess;
  if (process.state != ProcessState::kBlocked)
    return ProcessStatus::kInvalidState;
  if (queue_size_ == kQueueCapacity) return ProcessStatus::kTableFull;
  queue_[queue_size_++] = process_id;
  const ProcessStatus status =
      process_table_->SetState(process_id, ProcessState::kRunnable);
  if (status != ProcessStatus::kOk) --queue_size_;
  return status;
}

ProcessStatus Scheduler::Exit(ProcessId process_id) {
  ProcessInfo process{};
  if (process_table_ == nullptr || !process_table_->Get(process_id, &process))
    return ProcessStatus::kInvalidProcess;
  if (process.state == ProcessState::kExited ||
      process.state == ProcessState::kEmpty) {
    return ProcessStatus::kInvalidState;
  }
  for (uint32_t index = 0; index < queue_size_; ++index) {
    if (queue_[index] != process_id) continue;
    for (uint32_t move = index + 1; move < queue_size_; ++move)
      queue_[move - 1] = queue_[move];
    --queue_size_;
    if (queue_size_ == 0) {
      next_index_ = 0;
    } else if (index < next_index_) {
      --next_index_;
    } else if (next_index_ >= queue_size_) {
      next_index_ = 0;
    }
    break;
  }
  return process_table_->SetState(process_id, ProcessState::kExited);
}

ProcessId Scheduler::ScheduleNext() {
  if (process_table_ == nullptr || queue_size_ == 0) return 0;
  for (uint32_t offset = 0; offset < queue_size_; ++offset) {
    const uint32_t index = (next_index_ + offset) % queue_size_;
    ProcessInfo process{};
    if (process_table_->Get(queue_[index], &process) &&
        process.state == ProcessState::kRunnable) {
      next_index_ = (index + 1) % queue_size_;
      current_process_id_ = process.id;
      process_table_->SetState(process.id, ProcessState::kRunning);
      return process.id;
    }
  }
  return 0;
}

}  // namespace ooos
