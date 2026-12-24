#include "ooos/service_process.h"

namespace ooos {
namespace {

bool ValidServiceName(const char* name) {
  if (name == nullptr || name[0] == '\0') return false;
  for (uint32_t index = 0; index < kMaximumServiceName; ++index) {
    if (name[index] == '\0') return true;
  }
  return false;
}

bool SameName(const char* left, const char* right) {
  for (uint32_t index = 0;; ++index) {
    if (left[index] != right[index]) return false;
    if (left[index] == '\0') return true;
  }
}

void CopyName(char* destination, const char* source) {
  uint32_t index = 0;
  for (; index < kMaximumServiceName && source[index] != '\0'; ++index)
    destination[index] = source[index];
  destination[index] = '\0';
}

}  // namespace

void ServiceProcessManager::Initialize(const ServiceClock& clock) {
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    entries_[index] = Entry{};
    entries_[index].state = ServiceProcessState::kStopped;
    entries_[index].next_delay_ms = kInitialRestartDelayMs;
  }
  clock_ = clock;
}

uint64_t ServiceProcessManager::Now() const {
  if (clock_.now_ms == nullptr) return 0;
  return clock_.now_ms(clock_.context);
}

ServiceProcessStatus ServiceProcessManager::Register(
    const char* name, bool ensure_alive, const ServiceCallbacks& callbacks,
    ServiceProcessId* service) {
  if (!ValidServiceName(name) || service == nullptr ||
      callbacks.step == nullptr) {
    return ServiceProcessStatus::kInvalidService;
  }
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name))
      return ServiceProcessStatus::kAlreadyRegistered;
  }
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (!entries_[index].occupied) {
      Entry& entry = entries_[index];
      entry = Entry{};
      entry.occupied = true;
      CopyName(entry.name, name);
      entry.ensure_alive = ensure_alive;
      entry.callbacks = callbacks;
      entry.state = ServiceProcessState::kStopped;
      entry.next_delay_ms = kInitialRestartDelayMs;
      *service = index + 1;
      return ServiceProcessStatus::kOk;
    }
  }
  return ServiceProcessStatus::kTableFull;
}

void ServiceProcessManager::Fail(Entry* entry) {
  if (entry->ensure_alive) {
    entry->state = ServiceProcessState::kFailed;
    entry->next_restart_at_ms = Now() + entry->next_delay_ms;
    const uint64_t doubled = entry->next_delay_ms * 2;
    entry->next_delay_ms = doubled > kMaximumRestartDelayMs
                               ? kMaximumRestartDelayMs
                               : doubled;
    if (entry->callbacks.on_failure != nullptr)
      entry->callbacks.on_failure(entry->callbacks.context);
  } else {
    entry->state = ServiceProcessState::kDisabled;
    if (entry->callbacks.on_failure != nullptr)
      entry->callbacks.on_failure(entry->callbacks.context);
    if (entry->callbacks.on_disabled != nullptr)
      entry->callbacks.on_disabled(entry->callbacks.context);
  }
}

uint32_t ServiceProcessManager::Restart(Entry* entry) {
  ++entry->restart_count;
  bool started = true;
  if (entry->callbacks.start != nullptr)
    started = entry->callbacks.start(entry->callbacks.context);
  if (!started) {
    Fail(entry);
    return 0;
  }
  entry->state = ServiceProcessState::kRunning;
  entry->next_delay_ms = kInitialRestartDelayMs;
  entry->next_restart_at_ms = 0;
  return 1;
}

ServiceProcessStatus ServiceProcessManager::Start(ServiceProcessId service) {
  if (service == 0 || service > kMaximumServices) {
    return ServiceProcessStatus::kInvalidService;
  }
  Entry& entry = entries_[service - 1];
  if (!entry.occupied) return ServiceProcessStatus::kInvalidService;
  if (entry.state != ServiceProcessState::kStopped &&
      entry.state != ServiceProcessState::kDisabled) {
    return ServiceProcessStatus::kInvalidState;
  }
  bool started = true;
  if (entry.callbacks.start != nullptr)
    started = entry.callbacks.start(entry.callbacks.context);
  if (!started) {
    entry.state = ServiceProcessState::kStopped;
    Fail(&entry);
    return ServiceProcessStatus::kStartupFailed;
  }
  entry.state = ServiceProcessState::kRunning;
  entry.next_delay_ms = kInitialRestartDelayMs;
  entry.restart_count = 0;
  entry.next_restart_at_ms = 0;
  return ServiceProcessStatus::kOk;
}

ServiceProcessStatus ServiceProcessManager::Step(ServiceProcessId service) {
  if (service == 0 || service > kMaximumServices) {
    return ServiceProcessStatus::kInvalidService;
  }
  Entry& entry = entries_[service - 1];
  if (!entry.occupied) return ServiceProcessStatus::kInvalidService;
  if (entry.state != ServiceProcessState::kRunning) {
    return ServiceProcessStatus::kInvalidState;
  }
  if (!entry.callbacks.step(entry.callbacks.context)) {
    Fail(&entry);
    return ServiceProcessStatus::kStepFailed;
  }
  return ServiceProcessStatus::kOk;
}

ServiceProcessStatus ServiceProcessManager::Stop(ServiceProcessId service) {
  if (service == 0 || service > kMaximumServices) {
    return ServiceProcessStatus::kInvalidService;
  }
  Entry& entry = entries_[service - 1];
  if (!entry.occupied) return ServiceProcessStatus::kInvalidService;
  if (entry.state != ServiceProcessState::kRunning &&
      entry.state != ServiceProcessState::kFailed &&
      entry.state != ServiceProcessState::kDisabled) {
    return ServiceProcessStatus::kInvalidState;
  }
  if (entry.callbacks.stop != nullptr)
    entry.callbacks.stop(entry.callbacks.context);
  entry.state = ServiceProcessState::kStopped;
  entry.restart_count = 0;
  entry.next_restart_at_ms = 0;
  entry.next_delay_ms = kInitialRestartDelayMs;
  return ServiceProcessStatus::kOk;
}

ServiceProcessStatus ServiceProcessManager::Remove(ServiceProcessId service) {
  if (service == 0 || service > kMaximumServices) {
    return ServiceProcessStatus::kInvalidService;
  }
  Entry& entry = entries_[service - 1];
  if (!entry.occupied) return ServiceProcessStatus::kInvalidService;
  if (entry.state == ServiceProcessState::kRunning &&
      entry.callbacks.stop != nullptr) {
    entry.callbacks.stop(entry.callbacks.context);
  }
  entry = Entry{};
  entry.state = ServiceProcessState::kStopped;
  return ServiceProcessStatus::kOk;
}

ServiceProcessStatus ServiceProcessManager::ReportFailure(
    ServiceProcessId service) {
  if (service == 0 || service > kMaximumServices) {
    return ServiceProcessStatus::kInvalidService;
  }
  Entry& entry = entries_[service - 1];
  if (!entry.occupied) return ServiceProcessStatus::kInvalidService;
  if (entry.state != ServiceProcessState::kRunning) {
    return ServiceProcessStatus::kInvalidState;
  }
  Fail(&entry);
  return ServiceProcessStatus::kOk;
}

uint32_t ServiceProcessManager::Poll() {
  const uint64_t now = Now();
  uint32_t restarted = 0;
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    Entry& entry = entries_[index];
    if (!entry.occupied || entry.state != ServiceProcessState::kFailed)
      continue;
    if (now < entry.next_restart_at_ms) continue;
    restarted += Restart(&entry);
  }
  return restarted;
}

bool ServiceProcessManager::Get(ServiceProcessId service,
                                ServiceProcessInfo* info) const {
  if (info == nullptr || service == 0 || service > kMaximumServices)
    return false;
  const Entry& entry = entries_[service - 1];
  if (!entry.occupied) return false;
  info->id = service;
  CopyName(info->name, entry.name);
  info->ensure_alive = entry.ensure_alive;
  info->state = entry.state;
  info->restart_count = entry.restart_count;
  info->next_restart_at_ms = entry.next_restart_at_ms;
  info->next_delay_ms = entry.next_delay_ms;
  return true;
}

bool ServiceProcessManager::LookupName(const char* name,
                                       ServiceProcessId* service) const {
  if (name == nullptr || service == nullptr) return false;
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name)) {
      *service = index + 1;
      return true;
    }
  }
  return false;
}

}  // namespace ooos
