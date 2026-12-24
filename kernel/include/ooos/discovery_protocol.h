#ifndef OOOS_KERNEL_DISCOVERY_PROTOCOL_H_
#define OOOS_KERNEL_DISCOVERY_PROTOCOL_H_

#include <stdint.h>

#include "ooos/service.h"

namespace ooos {

// Service-name discovery wire format. See docs/protocols/service_discovery.md.
constexpr uint32_t kMaximumDiscoveryMessageSize = 64;
constexpr uint8_t kDiscoveryProtocolVersion = 1;

enum class DiscoveryRequest : uint8_t {
  kLookup = 1,
  kRegister = 2,
  kUnregister = 3,
};

struct DiscoveryRequestMessage {
  DiscoveryRequest request;
  uint32_t reply_endpoint;
  // Required for kRegister and zero for lookup/unregister.
  uint32_t service_endpoint;
  uint32_t name_length;
  char name[kMaximumServiceName + 1];
  uint8_t version;
  uint32_t request_id;
};

struct DiscoveryReplyMessage {
  ServiceStatus status;
  uint32_t endpoint;
  uint8_t version;
  uint32_t request_id;
};

enum class DiscoveryProtocolStatus {
  kOk,
  kBufferTooSmall,
  kMalformed,
  kInvalidRequest,
};

DiscoveryProtocolStatus EncodeDiscoveryRequest(
    const DiscoveryRequestMessage& request, uint8_t* output, uint32_t capacity,
    uint32_t* length);
DiscoveryProtocolStatus DecodeDiscoveryRequest(
    const uint8_t* input, uint32_t length, DiscoveryRequestMessage* request);
DiscoveryProtocolStatus EncodeDiscoveryReply(
    const DiscoveryReplyMessage& reply, uint8_t* output, uint32_t capacity,
    uint32_t* length);
DiscoveryProtocolStatus DecodeDiscoveryReply(const uint8_t* input,
                                             uint32_t length,
                                             DiscoveryReplyMessage* reply);

}  // namespace ooos

#endif  // OOOS_KERNEL_DISCOVERY_PROTOCOL_H_
