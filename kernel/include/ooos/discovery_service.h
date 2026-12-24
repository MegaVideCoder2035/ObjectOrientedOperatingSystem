#ifndef OOOS_KERNEL_DISCOVERY_SERVICE_H_
#define OOOS_KERNEL_DISCOVERY_SERVICE_H_

#include <stdint.h>

#include "ooos/discovery_protocol.h"
#include "ooos/message.h"
#include "ooos/service.h"

namespace ooos {

// Kernel-level discovery service. It answers service-name lookups from the
// global registry. See docs/protocols/service_discovery.md.
class DiscoveryService {
 public:
  void Initialize(ServiceRegistry* registry, EndpointTable* endpoints);
  DiscoveryProtocolStatus Handle(const uint8_t* input, uint32_t input_length,
                                 uint8_t* output, uint32_t output_capacity,
                                 uint32_t* output_length,
                                 ObjectId caller = 0);
  DiscoveryProtocolStatus Dispatch(EndpointTable* endpoints,
                                   EndpointId service_endpoint,
                                   ObjectId owner, WakeList* wakes = nullptr);

 private:
  ServiceRegistry* registry_;
  EndpointTable* endpoints_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_DISCOVERY_SERVICE_H_
