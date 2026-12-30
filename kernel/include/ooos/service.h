#ifndef OOOS_KERNEL_SERVICE_H_
#define OOOS_KERNEL_SERVICE_H_

#include <stdint.h>

#include "ooos/message.h"

namespace ooos {

using ServiceId = uint32_t;
using FolderId = uint32_t;

constexpr uint32_t kMaximumServiceName = 31;
constexpr uint32_t kMaximumFolderName = 31;
constexpr uint32_t kMaximumFolderPath = 44;

enum class ServiceStatus {
  kOk,
  kInvalidName,
  kNotFound,
  kAlreadyRegistered,
  kTableFull,
  kPermissionDenied,
  kAlreadyMounted,
  kInvalidMount,
  kDirectoryNotEmpty,
};

enum class FolderRequest : uint8_t {
  kCreate = 1,
  kLookup = 2,
  kMount = 3,
  kLookupPath = 4,
};

class ServiceRegistry {
 public:
  static constexpr uint32_t kMaximumServices = 8;

  void Initialize();
  ServiceStatus Register(const char* name, ObjectId owner, EndpointId endpoint,
                         ServiceId* service);
  ServiceStatus Lookup(const char* name, ServiceId* service) const;
  // Returns the listening endpoint for a registered service name. This is the
  // registry query used by the kernel discovery service; clients still need
  // the public endpoint flag to open a send handle.
  ServiceStatus LookupEndpoint(const char* name, EndpointId* endpoint) const;
  // Returns the listening endpoint for a service ID. This is a kernel-internal
  // query used by the folder service to report a mounted service endpoint.
  ServiceStatus LookupEndpointForService(ServiceId service,
                                         EndpointId* endpoint) const;
  ServiceStatus Get(ServiceId service, ObjectId requester,
                    ObjectId* owner, EndpointId* endpoint) const;
  ServiceStatus Unregister(ServiceId service, ObjectId owner);
  // Removes every registration owned by a process and returns their IDs in
  // `services`, which must have room for kMaximumServices entries.
  uint32_t UnregisterOwner(ObjectId owner, ServiceId* services,
                           uint32_t capacity);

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

}  // namespace ooos

#endif  // OOOS_KERNEL_SERVICE_H_
