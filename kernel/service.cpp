#include "ooos/service.h"

namespace ooos {
namespace {

bool ValidName(const char* name, uint32_t maximum) {
  if (name == nullptr || name[0] == '\0') return false;
  for (uint32_t index = 0; index < maximum; ++index) {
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

void CopyName(char* destination, const char* source, uint32_t maximum) {
  uint32_t index = 0;
  for (; index < maximum && source[index] != '\0'; ++index)
    destination[index] = source[index];
  destination[index] = '\0';
}

}  // namespace

void ServiceRegistry::Initialize() {
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    entries_[index].occupied = false;
    entries_[index].id = 0;
    entries_[index].owner = 0;
    entries_[index].endpoint = 0;
    entries_[index].name[0] = '\0';
  }
}

ServiceStatus ServiceRegistry::Register(const char* name, ObjectId owner,
                                         EndpointId endpoint,
                                         ServiceId* service) {
  if (!ValidName(name, kMaximumServiceName + 1) || owner == 0 ||
      service == nullptr)
    return ServiceStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name))
      return ServiceStatus::kAlreadyRegistered;
  }
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (!entries_[index].occupied) {
      entries_[index].occupied = true;
      entries_[index].id = index + 1;
      entries_[index].owner = owner;
      entries_[index].endpoint = endpoint;
      CopyName(entries_[index].name, name, kMaximumServiceName);
      *service = entries_[index].id;
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kTableFull;
}

ServiceStatus ServiceRegistry::Lookup(const char* name, ServiceId* service) const {
  if (!ValidName(name, kMaximumServiceName + 1) || service == nullptr)
    return ServiceStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name)) {
      *service = entries_[index].id;
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus ServiceRegistry::Get(ServiceId service, ObjectId requester,
                                    ObjectId* owner, EndpointId* endpoint) const {
  if (service == 0 || service > kMaximumServices || owner == nullptr ||
      endpoint == nullptr || !entries_[service - 1].occupied)
    return ServiceStatus::kNotFound;
  const Entry& entry = entries_[service - 1];
  if (requester != entry.owner && requester != 1)
    return ServiceStatus::kPermissionDenied;
  *owner = entry.owner;
  *endpoint = entry.endpoint;
  return ServiceStatus::kOk;
}

ServiceStatus ServiceRegistry::Unregister(ServiceId service, ObjectId owner) {
  if (service == 0 || service > kMaximumServices ||
      !entries_[service - 1].occupied)
    return ServiceStatus::kNotFound;
  Entry& entry = entries_[service - 1];
  if (entry.owner != owner && owner != 1) return ServiceStatus::kPermissionDenied;
  entry.occupied = false;
  entry.name[0] = '\0';
  return ServiceStatus::kOk;
}

void FolderTree::Initialize() {
  for (uint32_t index = 0; index < kMaximumFolders; ++index) {
    folders_[index].occupied = false;
    folders_[index].id = 0;
    folders_[index].parent = 0;
    folders_[index].mounted_service = 0;
    for (uint32_t child = 0; child < kMaximumChildren; ++child) {
      folders_[index].children[child].occupied = false;
      folders_[index].children[child].id = 0;
      folders_[index].children[child].name[0] = '\0';
    }
  }
  folders_[0].occupied = true;
  folders_[0].id = 1;
  folders_[0].mounted_service = 0;
  next_id_ = 2;
}

ServiceStatus FolderTree::Create(FolderId parent, const char* name,
                                 FolderId* folder) {
  if (!ValidName(name, kMaximumFolderName + 1) || folder == nullptr)
    return ServiceStatus::kInvalidName;
  if (parent == 0 || parent > kMaximumFolders || !folders_[parent - 1].occupied)
    return ServiceStatus::kNotFound;
  Folder& target = folders_[parent - 1];
  for (uint32_t index = 0; index < kMaximumChildren; ++index) {
    if (target.children[index].occupied &&
        SameName(target.children[index].name, name))
      return ServiceStatus::kAlreadyRegistered;
  }
  if (next_id_ > kMaximumFolders) return ServiceStatus::kTableFull;
  uint32_t child_slot = kMaximumChildren;
  for (uint32_t index = 0; index < kMaximumChildren; ++index) {
    if (!target.children[index].occupied) {
      child_slot = index;
      break;
    }
  }
  if (child_slot == kMaximumChildren) return ServiceStatus::kTableFull;
  const FolderId id = next_id_++;
  Folder& created = folders_[id - 1];
  created.occupied = true;
  created.id = id;
  created.parent = parent;
  created.mounted_service = 0;
  target.children[child_slot].occupied = true;
  target.children[child_slot].id = id;
  CopyName(target.children[child_slot].name, name, kMaximumFolderName);
  *folder = id;
  return ServiceStatus::kOk;
}

ServiceStatus FolderTree::Lookup(FolderId parent, const char* name,
                                  FolderId* folder) const {
  if (!ValidName(name, kMaximumFolderName + 1) || folder == nullptr)
    return ServiceStatus::kInvalidName;
  if (parent == 0 || parent > kMaximumFolders || !folders_[parent - 1].occupied)
    return ServiceStatus::kNotFound;
  const Folder& source = folders_[parent - 1];
  for (uint32_t index = 0; index < kMaximumChildren; ++index) {
    if (source.children[index].occupied &&
        SameName(source.children[index].name, name)) {
      *folder = source.children[index].id;
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus FolderTree::LookupPath(FolderId start, const char* path,
                                     FolderId* folder) const {
  if (path == nullptr || folder == nullptr || start == 0 ||
      start > kMaximumFolders || !folders_[start - 1].occupied)
    return ServiceStatus::kNotFound;
  if (path[0] == '\0') return ServiceStatus::kInvalidName;

  FolderId current = start;
  uint32_t index = 0;
  if (path[0] == '/') ++index;
  if (path[index] == '\0') {
    *folder = current;
    return ServiceStatus::kOk;
  }
  while (path[index] != '\0') {
    char component[kMaximumFolderName + 1]{};
    uint32_t length = 0;
    while (path[index] != '\0' && path[index] != '/') {
      if (length == kMaximumFolderName) return ServiceStatus::kInvalidName;
      component[length++] = path[index++];
    }
    if (length == 0) return ServiceStatus::kInvalidName;
    component[length] = '\0';
    FolderId next = 0;
    const ServiceStatus status = Lookup(current, component, &next);
    if (status != ServiceStatus::kOk) return status;
    current = next;
    if (path[index] == '/') {
      ++index;
      if (path[index] == '\0') break;
    }
  }
  *folder = current;
  return ServiceStatus::kOk;
}

ServiceStatus FolderTree::Mount(FolderId folder, ServiceId service) {
  if (folder == 0 || folder > kMaximumFolders || service == 0 ||
      !folders_[folder - 1].occupied)
    return ServiceStatus::kInvalidMount;
  Folder& target = folders_[folder - 1];
  if (target.mounted_service != 0) return ServiceStatus::kAlreadyMounted;
  target.mounted_service = service;
  return ServiceStatus::kOk;
}

ServiceStatus FolderTree::GetMount(FolderId folder, ServiceId* service) const {
  if (service == nullptr || folder == 0 || folder > kMaximumFolders ||
      !folders_[folder - 1].occupied)
    return ServiceStatus::kInvalidMount;
  const ServiceId mounted = folders_[folder - 1].mounted_service;
  if (mounted == 0) return ServiceStatus::kNotFound;
  *service = mounted;
  return ServiceStatus::kOk;
}

ServiceStatus FolderTree::Unmount(FolderId folder) {
  if (folder == 0 || folder > kMaximumFolders ||
      !folders_[folder - 1].occupied)
    return ServiceStatus::kInvalidMount;
  if (folders_[folder - 1].mounted_service == 0)
    return ServiceStatus::kNotFound;
  folders_[folder - 1].mounted_service = 0;
  return ServiceStatus::kOk;
}

}  // namespace ooos
