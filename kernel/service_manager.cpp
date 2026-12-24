#include "ooos/service_manager.h"

#include "ooos/process_event_protocol.h"

namespace ooos {

void BootServiceManager::Initialize() {
  ResetStartupState();
  erofs_image_ = nullptr;
  erofs_image_size_ = 0;
  log_ = ServiceLogSink{};
  wake_ = ServiceWakeSink{};
  thread_ = ServiceThreadSink{};
}

uint32_t BootServiceManager::ProcessExited(ObjectId owner) {
  uint8_t event[ooos::module::kProcessExitEventBytes]{};
  if (endpoints_ != nullptr && processes_ != nullptr && owner != 0 &&
      ooos::module::EncodeProcessExitEvent(owner, event, sizeof(event))) {
    const EndpointId targets[] = {folder_endpoint_, filesystem_endpoint_,
                                  discovery_endpoint_};
    WakeList wakes;
    for (const EndpointId target : targets) {
      if (target == kNoEndpoint) continue;
      const MessageStatus status = endpoints_->Send(
          target, processes_->RootProcess(), event, sizeof(event), &wakes);
      if (status != MessageStatus::kOk)
        EmitLog("process-exit", "notification-failed");
    }
    ApplyWakes(wakes);
  }
  ServiceId services[ServiceRegistry::kMaximumServices]{};
  const uint32_t count = registry_.UnregisterOwner(
      owner, services, ServiceRegistry::kMaximumServices);
  for (uint32_t index = 0; index < count; ++index)
    (void)filesystem_.SetMountAvailable(services[index], false);
  return count;
}

void BootServiceManager::ResetStartupState() {
  registry_.Initialize();
  filesystem_.Initialize();
  folder_service_.Initialize(&filesystem_, &registry_);
  file_service_.Initialize(&filesystem_, 0);
  discovery_service_.Initialize(nullptr, nullptr);
  folder_endpoint_ = kNoEndpoint;
  filesystem_endpoint_ = kNoEndpoint;
  discovery_endpoint_ = kNoEndpoint;
  folder_service_id_ = 0;
  filesystem_service_id_ = 0;
  discovery_service_id_ = 0;
  processes_ = nullptr;
  endpoints_ = nullptr;
  lifecycle_ = nullptr;
  folder_process_ = 0;
  filesystem_process_ = 0;
  discovery_process_ = 0;
  folder_service_process_ = 0;
  filesystem_service_process_ = 0;
  discovery_service_process_ = 0;
}

ServiceStatus BootServiceManager::MountSystemTree(ServiceId folder_service,
                                                   ServiceId filesystem_service) {
  FolderId system = 0;
  FolderId services = 0;
  FolderId erofs = 0;
  if (filesystem_.CreateFolder(filesystem_.Root(), "system", &system) !=
          ServiceStatus::kOk ||
      filesystem_.CreateFolder(system, "services", &services) !=
          ServiceStatus::kOk ||
      filesystem_.CreateFolder(filesystem_.Root(), "erofs", &erofs) !=
          ServiceStatus::kOk ||
      erofs_image_ == nullptr || erofs_image_size_ == 0 ||
      filesystem_.MountErofs(erofs, erofs_image_, erofs_image_size_,
                             filesystem_service) != ServiceStatus::kOk ||
      filesystem_.Mount("/system", folder_service) != ServiceStatus::kOk) {
    return ServiceStatus::kInvalidMount;
  }
  return ServiceStatus::kOk;
}

ServiceStatus BootServiceManager::Start(ObjectId owner,
                                         EndpointId folder_endpoint,
                                         EndpointId filesystem_endpoint) {
  if (owner == 0) return ServiceStatus::kPermissionDenied;
  ServiceId folder_service = 0;
  ServiceId filesystem_service = 0;
  if (registry_.Register("folder", owner, folder_endpoint, &folder_service) !=
      ServiceStatus::kOk) {
    return ServiceStatus::kTableFull;
  }
  if (registry_.Register("file", owner, filesystem_endpoint,
                         &filesystem_service) != ServiceStatus::kOk) {
    registry_.Unregister(folder_service, owner);
    return ServiceStatus::kTableFull;
  }
  if (MountSystemTree(folder_service, filesystem_service) !=
      ServiceStatus::kOk) {
    registry_.Unregister(folder_service, owner);
    registry_.Unregister(filesystem_service, owner);
    filesystem_.Initialize();
    return ServiceStatus::kInvalidMount;
  }
  folder_service_id_ = folder_service;
  filesystem_service_id_ = filesystem_service;
  folder_endpoint_ = folder_endpoint;
  filesystem_endpoint_ = filesystem_endpoint;
  file_service_.SetServiceId(filesystem_service_id_);
  return ServiceStatus::kOk;
}

ServiceStatus BootServiceManager::Start(ObjectId owner, EndpointTable* endpoints) {
  if (endpoints == nullptr) return ServiceStatus::kInvalidMount;
  EndpointId folder_endpoint = 0;
  EndpointId filesystem_endpoint = 0;
  // Boot service endpoints are public to userspace so clients can open send
  // handles for them.
  if (endpoints->Create(owner, true, &folder_endpoint) != MessageStatus::kOk) {
    return ServiceStatus::kTableFull;
  }
  if (endpoints->Create(owner, true, &filesystem_endpoint) !=
      MessageStatus::kOk) {
    WakeList wakes;
    endpoints->Close(folder_endpoint, owner, &wakes);
    ApplyWakes(wakes);
    return ServiceStatus::kTableFull;
  }
  const ServiceStatus status =
      Start(owner, folder_endpoint, filesystem_endpoint);
  if (status != ServiceStatus::kOk) {
    WakeList wakes;
    endpoints->Close(folder_endpoint, owner, &wakes);
    endpoints->Close(filesystem_endpoint, owner, &wakes);
    ApplyWakes(wakes);
  }
  return status;
}

bool BootServiceManager::FolderStep(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr || manager->endpoints_ == nullptr ||
      manager->processes_ == nullptr) {
    return false;
  }
  bool ready = false;
  if (manager->endpoints_->Poll(manager->folder_endpoint_, &ready) !=
      MessageStatus::kOk) {
    return false;
  }
  if (!ready) return true;
  WakeList wakes;
  // A malformed, oversized, or undeliverable client request is not a service
  // failure; only a broken listening endpoint fails the step.
  (void)manager->folder_service_.Dispatch(manager->endpoints_,
                                          manager->folder_endpoint_,
                                          manager->folder_process_, &wakes);
  manager->ApplyWakes(wakes);
  return true;
}

bool BootServiceManager::FileStep(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr || manager->endpoints_ == nullptr ||
      manager->processes_ == nullptr) {
    return false;
  }
  bool ready = false;
  if (manager->endpoints_->Poll(manager->filesystem_endpoint_, &ready) !=
      MessageStatus::kOk) {
    return false;
  }
  if (!ready) return true;
  WakeList wakes;
  // A malformed, oversized, or undeliverable client request is not a service
  // failure; only a broken listening endpoint fails the step.
  (void)manager->file_service_.Dispatch(manager->endpoints_,
                                        manager->filesystem_endpoint_,
                                        manager->filesystem_process_, &wakes);
  manager->ApplyWakes(wakes);
  return true;
}

bool BootServiceManager::DiscoveryStep(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr || manager->endpoints_ == nullptr ||
      manager->processes_ == nullptr) {
    return false;
  }
  bool ready = false;
  if (manager->endpoints_->Poll(manager->discovery_endpoint_, &ready) !=
      MessageStatus::kOk) {
    return false;
  }
  if (!ready) return true;
  WakeList wakes;
  // A malformed, oversized, or undeliverable client request is not a service
  // failure; only a broken listening endpoint fails the step.
  (void)manager->discovery_service_.Dispatch(manager->endpoints_,
                                             manager->discovery_endpoint_,
                                             manager->discovery_process_,
                                             &wakes);
  manager->ApplyWakes(wakes);
  return true;
}

bool BootServiceManager::FolderStart(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return false;
  if (!manager->BringUpService("folder", &manager->folder_process_,
                               &manager->folder_endpoint_,
                               &manager->folder_service_id_)) {
    return false;
  }
  if (manager->thread_.ensure_running == nullptr) return true;
  return manager->thread_.ensure_running(manager->thread_.context,
                                        manager->folder_process_,
                                        FolderThreadEntry, manager);
}

bool BootServiceManager::FileStart(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return false;
  if (!manager->BringUpService("file", &manager->filesystem_process_,
                               &manager->filesystem_endpoint_,
                               &manager->filesystem_service_id_)) {
    return false;
  }
  manager->file_service_.SetServiceId(manager->filesystem_service_id_);
  if (manager->thread_.ensure_running == nullptr) return true;
  return manager->thread_.ensure_running(manager->thread_.context,
                                        manager->filesystem_process_,
                                        FileThreadEntry, manager);
}

bool BootServiceManager::DiscoveryStart(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return false;
  if (!manager->BringUpService("discovery", &manager->discovery_process_,
                               &manager->discovery_endpoint_,
                               &manager->discovery_service_id_)) {
    return false;
  }
  if (manager->thread_.ensure_running == nullptr) return true;
  return manager->thread_.ensure_running(manager->thread_.context,
                                        manager->discovery_process_,
                                        DiscoveryThreadEntry, manager);
}

void BootServiceManager::FolderFailed(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService("folder", "failed", &manager->folder_process_,
                           &manager->folder_endpoint_,
                           &manager->folder_service_id_);
}

void BootServiceManager::FileFailed(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService("file", "failed",
                           &manager->filesystem_process_,
                           &manager->filesystem_endpoint_,
                           &manager->filesystem_service_id_);
}

void BootServiceManager::DiscoveryFailed(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService("discovery", "failed", &manager->discovery_process_,
                           &manager->discovery_endpoint_,
                           &manager->discovery_service_id_);
}

void BootServiceManager::FolderStop(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService("folder", "stopped", &manager->folder_process_,
                           &manager->folder_endpoint_,
                           &manager->folder_service_id_);
}

void BootServiceManager::FileStop(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService("file", "stopped",
                           &manager->filesystem_process_,
                           &manager->filesystem_endpoint_,
                           &manager->filesystem_service_id_);
}

void BootServiceManager::DiscoveryStop(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService("discovery", "stopped",
                           &manager->discovery_process_,
                           &manager->discovery_endpoint_,
                           &manager->discovery_service_id_);
}

void BootServiceManager::FolderThreadEntry(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager != nullptr) manager->RunServiceThread(0);
}

void BootServiceManager::FileThreadEntry(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager != nullptr) manager->RunServiceThread(1);
}

void BootServiceManager::DiscoveryThreadEntry(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager != nullptr) manager->RunServiceThread(2);
}

void BootServiceManager::RunServiceThread(uint32_t role) {
  while (true) {
    ServiceProcessStatus status = ServiceProcessStatus::kInvalidService;
    if (lifecycle_ != nullptr) {
      if (role == 0) {
        status = lifecycle_->Step(folder_service_process_);
      } else if (role == 1) {
        status = lifecycle_->Step(filesystem_service_process_);
      } else if (role == 2) {
        status = lifecycle_->Step(discovery_service_process_);
      }
    }
    if (status != ServiceProcessStatus::kOk) {
      if (thread_.block != nullptr) thread_.block(thread_.context);
      return;
    }
    if (thread_.yield != nullptr) thread_.yield(thread_.context);
    else return;
  }
}

bool BootServiceManager::BringUpService(const char* name, ProcessId* process,
                                        EndpointId* endpoint,
                                        ServiceId* service) {
  if (name == nullptr || process == nullptr || endpoint == nullptr ||
      service == nullptr || endpoints_ == nullptr || processes_ == nullptr) {
    return false;
  }
  if (*process == 0) {
    ProcessId created_process = 0;
    if (processes_->Create(processes_->RootProcess(), Privilege::kKernel,
                           &created_process) != ProcessStatus::kOk) {
      return false;
    }
    *process = created_process;
  }
  if (*endpoint != kNoEndpoint) return true;
  EndpointId created = 0;
  if (endpoints_->Create(*process, true, &created) != MessageStatus::kOk)
    return false;
  ServiceId registered = 0;
  if (registry_.Register(name, *process, created, &registered) !=
      ServiceStatus::kOk) {
    WakeList wakes;
    endpoints_->Close(created, *process, &wakes);
    ApplyWakes(wakes);
    return false;
  }
  const ServiceId previous = *service;
  if (previous != 0 && previous != registered) {
    filesystem_.RebindMount(previous, registered);
  }
  filesystem_.SetMountAvailable(registered, true);
  *endpoint = created;
  *service = registered;
  return true;
}

void BootServiceManager::TearDownService(const char* name, const char* reason,
                                         ProcessId* process,
                                         EndpointId* endpoint,
                                         ServiceId* service) {
  const ProcessId owner = process != nullptr ? *process : 0;
  if (endpoints_ != nullptr && endpoint != nullptr &&
      *endpoint != kNoEndpoint) {
    WakeList wakes;
    endpoints_->Close(*endpoint, owner, &wakes);
    ApplyWakes(wakes);
    *endpoint = kNoEndpoint;
  }
  if (service != nullptr && *service != 0) {
    registry_.Unregister(*service, owner);
    filesystem_.SetMountAvailable(*service, false);
  }
  EmitLog(name, reason);
  if (process != nullptr && *process != 0) {
    const ProcessId released = *process;
    *process = 0;
    if (thread_.release != nullptr)
      thread_.release(thread_.context, released);
    if (processes_ != nullptr) {
      ProcessInfo info{};
      if (processes_->Get(released, &info)) {
        if (info.state != ProcessState::kExited &&
            processes_->SetState(released, ProcessState::kExited) !=
                ProcessStatus::kOk) {
          return;
        }
        processes_->Destroy(released);
      }
    }
  }
}

void BootServiceManager::EmitLog(const char* name, const char* reason) {
  if (log_.write_line == nullptr) return;
  char line[64]{};
  uint32_t position = 0;
  const char prefix[] = "service ";
  for (uint32_t index = 0; prefix[index] != '\0' && position < 63; ++index)
    line[position++] = prefix[index];
  if (name != nullptr) {
    for (uint32_t index = 0; name[index] != '\0' && position < 63; ++index)
      line[position++] = name[index];
  }
  if (reason != nullptr && position < 63) {
    line[position++] = ' ';
    for (uint32_t index = 0; reason[index] != '\0' && position < 63; ++index)
      line[position++] = reason[index];
  }
  line[position] = '\0';
  log_.write_line(log_.context, line);
}

void BootServiceManager::ApplyWakes(const WakeList& wakes) {
  if (wakes.Count() == 0 || wake_.apply == nullptr) return;
  wake_.apply(wake_.context, wakes);
}

ServiceStatus BootServiceManager::StartProcesses(
    ProcessTable* processes, EndpointTable* endpoints,
    ServiceProcessManager* lifecycle, ObjectId* folder_process,
    ObjectId* filesystem_process) {
  if (processes == nullptr || endpoints == nullptr || lifecycle == nullptr)
    return ServiceStatus::kInvalidMount;
  if (folder_process_ != 0 || filesystem_process_ != 0)
    return ServiceStatus::kInvalidMount;

  ProcessId created[3] = {0, 0, 0};
  auto destroy_created = [&created, processes]() {
    for (uint32_t index = 0; index < 3; ++index) {
      const ProcessId id = created[index];
      if (id == 0) continue;
      ProcessInfo info{};
      if (!processes->Get(id, &info)) continue;
      if (info.state != ProcessState::kExited &&
          processes->SetState(id, ProcessState::kExited) !=
              ProcessStatus::kOk) {
        continue;
      }
      processes->Destroy(id);
    }
  };
  if (processes->Create(processes->RootProcess(), Privilege::kKernel,
                        &created[0]) != ProcessStatus::kOk ||
      processes->Create(processes->RootProcess(), Privilege::kKernel,
                        &created[1]) != ProcessStatus::kOk ||
      processes->Create(processes->RootProcess(), Privilege::kKernel,
                        &created[2]) != ProcessStatus::kOk) {
    destroy_created();
    return ServiceStatus::kTableFull;
  }

  processes_ = processes;
  endpoints_ = endpoints;
  lifecycle_ = lifecycle;
  folder_process_ = created[0];
  filesystem_process_ = created[1];
  discovery_process_ = created[2];
  discovery_service_.Initialize(&registry_, endpoints);

  ServiceProcessId registered[3] = {0, 0, 0};
  auto rollback = [&]() {
    for (uint32_t index = 0; index < 3; ++index) {
      if (registered[index] != 0) lifecycle->Remove(registered[index]);
    }
    destroy_created();
    ResetStartupState();
  };

  ServiceCallbacks folder_callbacks{};
  folder_callbacks.context = this;
  folder_callbacks.start = FolderStart;
  folder_callbacks.step = FolderStep;
  folder_callbacks.stop = FolderStop;
  folder_callbacks.on_failure = FolderFailed;
  ServiceCallbacks file_callbacks{};
  file_callbacks.context = this;
  file_callbacks.start = FileStart;
  file_callbacks.step = FileStep;
  file_callbacks.stop = FileStop;
  file_callbacks.on_failure = FileFailed;
  ServiceCallbacks discovery_callbacks{};
  discovery_callbacks.context = this;
  discovery_callbacks.start = DiscoveryStart;
  discovery_callbacks.step = DiscoveryStep;
  discovery_callbacks.stop = DiscoveryStop;
  discovery_callbacks.on_failure = DiscoveryFailed;
  if (lifecycle->Register("folder", true, folder_callbacks, &registered[0]) !=
          ServiceProcessStatus::kOk ||
      lifecycle->Register("file", true, file_callbacks, &registered[1]) !=
          ServiceProcessStatus::kOk ||
      lifecycle->Register("discovery", true, discovery_callbacks,
                          &registered[2]) !=
          ServiceProcessStatus::kOk) {
    rollback();
    return ServiceStatus::kTableFull;
  }
  folder_service_process_ = registered[0];
  filesystem_service_process_ = registered[1];
  discovery_service_process_ = registered[2];
  if (lifecycle->Start(folder_service_process_) !=
          ServiceProcessStatus::kOk ||
      lifecycle->Start(filesystem_service_process_) !=
          ServiceProcessStatus::kOk ||
      lifecycle->Start(discovery_service_process_) !=
          ServiceProcessStatus::kOk) {
    rollback();
    return ServiceStatus::kTableFull;
  }
  if (MountSystemTree(folder_service_id_, filesystem_service_id_) !=
      ServiceStatus::kOk) {
    rollback();
    return ServiceStatus::kInvalidMount;
  }

  if (folder_process != nullptr) *folder_process = created[0];
  if (filesystem_process != nullptr) *filesystem_process = created[1];
  return ServiceStatus::kOk;
}

ServiceStatus BootServiceManager::LookupService(const char* name,
                                                ServiceId* service) const {
  return registry_.Lookup(name, service);
}

ServiceStatus BootServiceManager::LookupMount(const char* path,
                                              ServiceId* service) const {
  return filesystem_.MountedService(path, service);
}

ServiceStatus BootServiceManager::ResolvePath(FolderId start, const char* path,
                                              FolderId* folder,
                                              ServiceId* service) const {
  return filesystem_.ResolvePath(start, path, folder, service);
}

ServiceStatus BootServiceManager::ServiceEndpoint(const char* name,
                                                  EndpointId* endpoint) const {
  return registry_.LookupEndpoint(name, endpoint);
}

}  // namespace ooos
