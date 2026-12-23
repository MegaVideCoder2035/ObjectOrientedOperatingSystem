#ifndef OOOS_KERNEL_MOUNT_TABLE_H_
#define OOOS_KERNEL_MOUNT_TABLE_H_

#include <stdint.h>

#include "ooos/service.h"
#include "ooos/vfs_namespace.h"

namespace ooos {

// Mount table maps a folder in the namespace to a filesystem service.
class MountTable {
 public:
  void Initialize();
  ServiceStatus Mount(FolderId folder, ServiceId service);
  // Returns kNotFound when the folder has no mount and kInvalidMount when the
  // mounted service is marked unavailable.
  ServiceStatus GetMount(FolderId folder, ServiceId* service) const;
  ServiceStatus Unmount(FolderId folder);
  // Marks every mount of `service` available or unavailable.
  ServiceStatus SetMountAvailable(ServiceId service, bool available);
  // Moves every mount from `previous_service` to `new_service` without
  // changing availability, for a restarted service that re-registered.
  ServiceStatus RebindMount(ServiceId previous_service,
                            ServiceId new_service);

 private:
  struct Entry {
    FolderId folder;
    ServiceId service;
    bool available;
  };

  Entry entries_[FolderTree::kMaximumFolders];
  uint32_t count_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_MOUNT_TABLE_H_
