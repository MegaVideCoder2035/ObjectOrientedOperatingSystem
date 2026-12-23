#include "ooos/service_manager.h"

namespace ooos {

void BootServiceManager::Initialize() {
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
  log_ = ServiceLogSink{};
  wake_ = ServiceWakeSink{};
  thread_ = ServiceThreadSink{};
}

ServiceStatus BootServiceManager::MountSystemTree(ServiceId folder_service,
                                                   ServiceId filesystem_service) {
  FolderId system = 0;
  FolderId services = 0;
  FolderId storage = 0;
  if (filesystem_.CreateFolder(filesystem_.Root(), "system", &system) !=
          ServiceStatus::kOk ||
      filesystem_.CreateFolder(system, "services", &services) !=
          ServiceStatus::kOk ||
      filesystem_.CreateFolder(system, "storage", &storage) !=
          ServiceStatus::kOk ||
      filesystem_.Mount("/system", folder_service) != ServiceStatus::kOk ||
      filesystem_.Mount("/system/storage", filesystem_service) !=
          ServiceStatus::kOk) {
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
          ServiceStatus::kOk ||
      registry_.Register("native-fs", owner, filesystem_endpoint,
                         &filesystem_service) != ServiceStatus::kOk) {
    return ServiceStatus::kTableFull;
  }
  if (MountSystemTree(folder_service, filesystem_service) !=
      ServiceStatus::kOk) {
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
  if (endpoints->Create(owner, true, &folder_endpoint) != MessageStatus::kOk ||
      endpoints->Create(owner, true, &filesystem_endpoint) !=
          MessageStatus::kOk) {
    return ServiceStatus::kTableFull;
  }
  return Start(owner, folder_endpoint, filesystem_endpoint);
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
  const bool ok =
      manager->folder_service_.Dispatch(manager->endpoints_,
                                        manager->folder_endpoint_,
                                        manager->folder_process_, &wakes) ==
      FolderProtocolStatus::kOk;
  manager->ApplyWakes(wakes);
  return ok;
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
  const bool ok =
      manager->file_service_.Dispatch(manager->endpoints_,
                                      manager->filesystem_endpoint_,
                                      manager->filesystem_process_, &wakes) ==
      FileProtocolStatus::kOk;
  manager->ApplyWakes(wakes);
  return ok;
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
  const bool ok =
      manager->discovery_service_.Dispatch(manager->endpoints_,
                                           manager->discovery_endpoint_,
                                           manager->discovery_process_,
                                           &wakes) ==
      DiscoveryProtocolStatus::kOk;
  manager->ApplyWakes(wakes);
  return ok;
}

bool BootServiceManager::FolderStart(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return false;
  if (!manager->BringUpService("folder", manager->folder_process_,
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
  if (!manager->BringUpService("native-fs", manager->filesystem_process_,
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
  if (!manager->BringUpService("discovery", manager->discovery_process_,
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
  manager->TearDownService(manager->folder_process_,
                           &manager->folder_endpoint_,
                           &manager->folder_service_id_);
  manager->EmitLog("folder", "failed");
}

void BootServiceManager::FileFailed(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService(manager->filesystem_process_,
                           &manager->filesystem_endpoint_,
                           &manager->filesystem_service_id_);
  manager->EmitLog("native-fs", "failed");
}

void BootServiceManager::DiscoveryFailed(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService(manager->discovery_process_,
                           &manager->discovery_endpoint_,
                           &manager->discovery_service_id_);
  manager->EmitLog("discovery", "failed");
}

void BootServiceManager::FolderStop(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService(manager->folder_process_,
                           &manager->folder_endpoint_,
                           &manager->folder_service_id_);
  manager->EmitLog("folder", "stopped");
}

void BootServiceManager::FileStop(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService(manager->filesystem_process_,
                           &manager->filesystem_endpoint_,
                           &manager->filesystem_service_id_);
  manager->EmitLog("native-fs", "stopped");
}

void BootServiceManager::DiscoveryStop(void* context) {
  BootServiceManager* manager = static_cast<BootServiceManager*>(context);
  if (manager == nullptr) return;
  manager->TearDownService(manager->discovery_process_,
                           &manager->discovery_endpoint_,
                           &manager->discovery_service_id_);
  manager->EmitLog("discovery", "stopped");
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

bool BootServiceManager::BringUpService(const char* name, ProcessId process,
                                        EndpointId* endpoint,
                                        ServiceId* service) {
  if (name == nullptr || process == 0 || endpoint == nullptr ||
      service == nullptr || endpoints_ == nullptr) {
    return false;
  }
  if (*endpoint != kNoEndpoint) return true;
  EndpointId created = 0;
  if (endpoints_->Create(process, true, &created) != MessageStatus::kOk)
    return false;
  ServiceId registered = 0;
  if (registry_.Register(name, process, created, &registered) !=
      ServiceStatus::kOk) {
    WakeList wakes;
    endpoints_->Close(created, process, &wakes);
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

void BootServiceManager::TearDownService(ProcessId process,
                                         EndpointId* endpoint,
                                         ServiceId* service) {
  if (endpoints_ != nullptr && endpoint != nullptr &&
      *endpoint != kNoEndpoint) {
    WakeList wakes;
    endpoints_->Close(*endpoint, process, &wakes);
    ApplyWakes(wakes);
    *endpoint = kNoEndpoint;
  }
  if (service != nullptr && *service != 0) {
    registry_.Unregister(*service, process);
    filesystem_.SetMountAvailable(*service, false);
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

  ProcessId folder = 0;
  ProcessId filesystem = 0;
  ProcessId discovery = 0;
  if (processes->Create(processes->RootProcess(), Privilege::kKernel,
                        &folder) != ProcessStatus::kOk ||
      processes->Create(processes->RootProcess(), Privilege::kKernel,
                        &filesystem) != ProcessStatus::kOk ||
      processes->Create(processes->RootProcess(), Privilege::kKernel,
                        &discovery) != ProcessStatus::kOk) {
    return ServiceStatus::kTableFull;
  }

  processes_ = processes;
  endpoints_ = endpoints;
  lifecycle_ = lifecycle;
  folder_process_ = folder;
  filesystem_process_ = filesystem;
  discovery_process_ = discovery;
  discovery_service_.Initialize(&registry_, endpoints);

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
  if (lifecycle->Register("folder", true, folder_callbacks,
                          &folder_service_process_) !=
          ServiceProcessStatus::kOk ||
      lifecycle->Register("native-fs", true, file_callbacks,
                          &filesystem_service_process_) !=
          ServiceProcessStatus::kOk ||
      lifecycle->Register("discovery", true, discovery_callbacks,
                          &discovery_service_process_) !=
          ServiceProcessStatus::kOk) {
    return ServiceStatus::kTableFull;
  }
  if (lifecycle->Start(folder_service_process_) !=
          ServiceProcessStatus::kOk ||
      lifecycle->Start(filesystem_service_process_) !=
          ServiceProcessStatus::kOk ||
      lifecycle->Start(discovery_service_process_) !=
          ServiceProcessStatus::kOk) {
    return ServiceStatus::kTableFull;
  }
  if (MountSystemTree(folder_service_id_, filesystem_service_id_) !=
      ServiceStatus::kOk) {
    return ServiceStatus::kInvalidMount;
  }

  if (folder_process != nullptr) *folder_process = folder;
  if (filesystem_process != nullptr) *filesystem_process = filesystem;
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
