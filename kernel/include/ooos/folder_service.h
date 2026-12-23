#ifndef OOOS_KERNEL_FOLDER_SERVICE_H_
#define OOOS_KERNEL_FOLDER_SERVICE_H_

#include <stdint.h>

#include "ooos/folder_protocol.h"
#include "ooos/message.h"
#include "ooos/service.h"
#include "ooos/vfs.h"

namespace ooos {

class FolderService {
 public:
  void Initialize(VirtualFileSystem* filesystem,
                  ServiceRegistry* registry = nullptr);
  FolderProtocolStatus Handle(const uint8_t* input, uint32_t input_length,
                              uint8_t* output, uint32_t output_capacity,
                              uint32_t* output_length);
  FolderProtocolStatus Dispatch(EndpointTable* endpoints,
                                EndpointId service_endpoint, ObjectId owner,
                                WakeList* wakes = nullptr);

 private:
  void FillRoute(ServiceId service, FolderReplyMessage* reply) const;

  VirtualFileSystem* filesystem_;
  ServiceRegistry* registry_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_FOLDER_SERVICE_H_
