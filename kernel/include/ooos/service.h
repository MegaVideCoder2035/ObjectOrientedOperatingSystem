#ifndef OOOS_KERNEL_SERVICE_H_
#define OOOS_KERNEL_SERVICE_H_

#include <stdint.h>

#include "ooos/message.h"

namespace ooos {

using ServiceId = uint32_t;
using FolderId = uint32_t;

constexpr uint32_t kMaximumServiceName = 31;
constexpr uint32_t kMaximumFolderName = 31;

enum class ServiceStatus {
  kOk,
  kInvalidName,
  kNotFound,
  kAlreadyRegistered,
  kTableFull,
  kPermissionDenied,
  kAlreadyMounted,
  kInvalidMount,
};

enum class FolderRequest : uint8_t { kCreate = 1, kLookup = 2, kMount = 3 };

class ServiceRegistry {
 public:
  static constexpr uint32_t kMaximumServices = 8;

  void Initialize();
  ServiceStatus Register(const char* name, ObjectId owner, EndpointId endpoint,
                         ServiceId* service);
  ServiceStatus Lookup(const char* name, ServiceId* service) const;
  ServiceStatus Get(ServiceId service, ObjectId requester,
                    ObjectId* owner, EndpointId* endpoint) const;
  ServiceStatus Unregister(ServiceId service, ObjectId owner);

 private:
  struct Entry {
    bool occupied;
    ServiceId id;
    ObjectId owner;
    EndpointId endpoint;
    char name[kMaximumServiceName + 1];
  };

  Entry entries_[kMaximumServices];
};

class FolderTree {
 public:
  static constexpr uint32_t kMaximumFolders = 16;
  static constexpr uint32_t kMaximumChildren = 8;

  void Initialize();
  FolderId Root() const { return 1; }
  ServiceStatus Create(FolderId parent, const char* name, FolderId* folder);
  ServiceStatus Lookup(FolderId parent, const char* name,
                        FolderId* folder) const;
  ServiceStatus LookupPath(FolderId start, const char* path,
                           FolderId* folder) const;
  ServiceStatus Mount(FolderId folder, ServiceId service);
  ServiceStatus GetMount(FolderId folder, ServiceId* service) const;
  ServiceStatus Unmount(FolderId folder);

 private:
  struct Child {
    bool occupied;
    FolderId id;
    char name[kMaximumFolderName + 1];
  };
  struct Folder {
    bool occupied;
    FolderId id;
    FolderId parent;
    ServiceId mounted_service;
    Child children[kMaximumChildren];
  };

  Folder folders_[kMaximumFolders];
  FolderId next_id_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_SERVICE_H_
