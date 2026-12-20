#ifndef OOOS_KERNEL_SERVICE_MANAGER_H_
#define OOOS_KERNEL_SERVICE_MANAGER_H_

#include "ooos/message.h"
#include "ooos/service.h"
#include "ooos/vfs.h"

namespace ooos {

class BootServiceManager {
 public:
  void Initialize();
  ServiceStatus Start(ObjectId owner, EndpointId folder_endpoint,
                      EndpointId filesystem_endpoint);
  ServiceStatus Start(ObjectId owner, EndpointTable* endpoints);
  ServiceStatus LookupService(const char* name, ServiceId* service) const;
  ServiceStatus LookupMount(const char* path, ServiceId* service) const;
  ServiceStatus ServiceEndpoint(const char* name, EndpointId* endpoint) const;
  const VirtualFileSystem& FileSystem() const { return filesystem_; }

 private:
  static constexpr EndpointId kNoEndpoint = static_cast<EndpointId>(-1);

  ServiceRegistry registry_;
  VirtualFileSystem filesystem_;
  EndpointId folder_endpoint_ = kNoEndpoint;
  EndpointId filesystem_endpoint_ = kNoEndpoint;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_SERVICE_MANAGER_H_
