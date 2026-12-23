#include "ooos/mount_table.h"

namespace ooos {

void MountTable::Initialize() {
  for (uint32_t index = 0; index < FolderTree::kMaximumFolders; ++index) {
    entries_[index].folder = 0;
    entries_[index].service = 0;
    entries_[index].available = false;
  }
  count_ = 0;
}

ServiceStatus MountTable::Mount(FolderId folder, ServiceId service) {
  if (folder == 0 || folder > FolderTree::kMaximumFolders || service == 0 ||
      count_ >= FolderTree::kMaximumFolders)
    return ServiceStatus::kInvalidMount;
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].folder == folder)
      return ServiceStatus::kAlreadyMounted;
  }
  entries_[count_].folder = folder;
  entries_[count_].service = service;
  entries_[count_].available = true;
  ++count_;
  return ServiceStatus::kOk;
}

ServiceStatus MountTable::GetMount(FolderId folder, ServiceId* service) const {
  if (service == nullptr || folder == 0 ||
      folder > FolderTree::kMaximumFolders)
    return ServiceStatus::kInvalidMount;
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].folder == folder) {
      if (!entries_[index].available) return ServiceStatus::kInvalidMount;
      *service = entries_[index].service;
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus MountTable::Unmount(FolderId folder) {
  if (folder == 0 || folder > FolderTree::kMaximumFolders)
    return ServiceStatus::kInvalidMount;
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].folder == folder) {
      for (uint32_t move = index + 1; move < count_; ++move)
        entries_[move - 1] = entries_[move];
      --count_;
      entries_[count_] = Entry{};
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus MountTable::SetMountAvailable(ServiceId service,
                                            bool available) {
  if (service == 0) return ServiceStatus::kInvalidMount;
  bool found = false;
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].service == service) {
      entries_[index].available = available;
      found = true;
    }
  }
  return found ? ServiceStatus::kOk : ServiceStatus::kNotFound;
}

ServiceStatus MountTable::RebindMount(ServiceId previous_service,
                                      ServiceId new_service) {
  if (previous_service == 0 || new_service == 0)
    return ServiceStatus::kInvalidMount;
  bool found = false;
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].service == previous_service) {
      entries_[index].service = new_service;
      found = true;
    }
  }
  return found ? ServiceStatus::kOk : ServiceStatus::kNotFound;
}

}  // namespace ooos
