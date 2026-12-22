#include "ooos/service_manager.h"

namespace ooos {

void BootServiceManager::Initialize() {
  registry_.Initialize();
  filesystem_.Initialize();
  folder_endpoint_ = kNoEndpoint;
  filesystem_endpoint_ = kNoEndpoint;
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
  folder_endpoint_ = folder_endpoint;
  filesystem_endpoint_ = filesystem_endpoint;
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

ServiceStatus BootServiceManager::LookupService(const char* name,
                                                ServiceId* service) const {
  return registry_.Lookup(name, service);
}

ServiceStatus BootServiceManager::LookupMount(const char* path,
                                              ServiceId* service) const {
  return filesystem_.MountedService(path, service);
}

ServiceStatus BootServiceManager::ServiceEndpoint(const char* name,
                                                  EndpointId* endpoint) const {
  if (endpoint == nullptr) return ServiceStatus::kInvalidName;
  if (name != nullptr && name[0] == 'f' && name[1] == 'o' && name[2] == 'l' &&
      name[3] == 'd' && name[4] == 'e' && name[5] == 'r' && name[6] == '\0') {
    *endpoint = folder_endpoint_;
    return folder_endpoint_ == kNoEndpoint ? ServiceStatus::kNotFound
                                           : ServiceStatus::kOk;
  }
  if (name != nullptr && name[0] == 'n' && name[1] == 'a' && name[2] == 't' &&
      name[3] == 'i' && name[4] == 'v' && name[5] == 'e' && name[6] == '-' &&
      name[7] == 'f' && name[8] == 's' && name[9] == '\0') {
    *endpoint = filesystem_endpoint_;
    return filesystem_endpoint_ == kNoEndpoint ? ServiceStatus::kNotFound
                                               : ServiceStatus::kOk;
  }
  return ServiceStatus::kNotFound;
}

}  // namespace ooos
