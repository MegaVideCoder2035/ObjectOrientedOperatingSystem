#ifndef OOOS_KERNEL_MOUNT_TABLE_H_
#define OOOS_KERNEL_MOUNT_TABLE_H_

#include <stdint.h>

#include "ooos/service.h"
#include "ooos/vfs_namespace.h"

namespace ooos {

constexpr uint32_t kMaximumMountParameterBytes = 48;
constexpr uint16_t kFilesystemProtocolVersion1 = 1;
constexpr uint16_t kFilesystemProtocolVersion2 = 2;

struct MountInfo {
  FolderId folder;
  ServiceId filesystem_service;
  uint16_t protocol_version;
  uint32_t instance_id;
  uint64_t device_identity;
  uint32_t parameter_length;
  uint8_t parameters[kMaximumMountParameterBytes];
};

// Mount table maps VFS folders to filesystem-type services. A service ID can
// appear in multiple entries, so one driver process can serve many mounts.
class MountTable {
 public:
  void Initialize();
  ServiceStatus Mount(FolderId folder, ServiceId service,
                      const uint8_t* parameters, uint32_t parameter_length,
                      uint32_t* instance_id, uint16_t protocol_version,
                      uint64_t device_identity = 0);
  // Returns kNotFound when the folder has no mount and kInvalidMount when the
  // mounted service is marked unavailable.
  ServiceStatus GetMount(FolderId folder, ServiceId* service) const;
  ServiceStatus GetMountInfo(FolderId folder, MountInfo* info) const;
  ServiceStatus Unmount(FolderId folder);
  // Marks every mount of `service` available or unavailable.
  ServiceStatus SetMountAvailable(ServiceId service, bool available);
  // Marks v2 mounts unavailable when their bound block endpoint exits.
  ServiceStatus SetBlockServiceAvailable(ServiceId block_service,
                                         bool available);
  // Moves every mount from `previous_service` to `new_service` without
  // changing availability, for a restarted service that re-registered.
  ServiceStatus RebindMount(ServiceId previous_service,
                            ServiceId new_service);

 private:
  struct Entry {
    FolderId folder;
    ServiceId service;
    uint16_t protocol_version;
    uint32_t instance_id;
    uint64_t device_identity;
    uint32_t parameter_length;
    uint8_t parameters[kMaximumMountParameterBytes];
    bool available;
  };

  Entry entries_[FolderTree::kMaximumFolders];
  uint32_t count_;
  uint32_t next_instance_id_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_MOUNT_TABLE_H_
