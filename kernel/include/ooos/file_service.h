#ifndef OOOS_KERNEL_FILE_SERVICE_H_
#define OOOS_KERNEL_FILE_SERVICE_H_

#include <stdint.h>

#include "ooos/file_protocol.h"
#include "ooos/message.h"
#include "ooos/vfs.h"

namespace ooos {

class FileService {
 public:
  void Initialize(VirtualFileSystem* filesystem, ServiceId service_id = 0);
  void SetServiceId(ServiceId service_id) { service_id_ = service_id; }
  FileProtocolStatus Handle(ObjectId requester, const uint8_t* input,
                            uint32_t input_length, uint8_t* output,
                            uint32_t output_capacity, uint32_t* output_length);
  // Receives one request from service_endpoint, handles it, and sends the
  // encoded reply to the request's reply_endpoint. Returns kInvalidRequest when
  // no request is available or routing fails.
  FileProtocolStatus Dispatch(EndpointTable* endpoints, EndpointId service_endpoint,
                              ObjectId owner, WakeList* wakes = nullptr);

 private:
  VirtualFileSystem* filesystem_;
  ServiceId service_id_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_FILE_SERVICE_H_
