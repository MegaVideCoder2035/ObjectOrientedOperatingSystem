#include "ooos/discovery_protocol.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

constexpr uint32_t kRequestHeaderSize = 11;
constexpr uint32_t kReplySize = 10;

bool ValidDiscoveryRequest(DiscoveryRequest request) {
  return request == DiscoveryRequest::kLookup;
}

bool ValidServiceStatus(ServiceStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(ServiceStatus::kInvalidMount);
}

}  // namespace

DiscoveryProtocolStatus EncodeDiscoveryRequest(
    const DiscoveryRequestMessage& request, uint8_t* output, uint32_t capacity,
    uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      request.version != kDiscoveryProtocolVersion ||
      !ValidDiscoveryRequest(request.request) || request.name_length == 0 ||
      request.name_length > kMaximumServiceName) {
    return DiscoveryProtocolStatus::kInvalidRequest;
  }
  const uint32_t encoded_length = kRequestHeaderSize + request.name_length;
  if (capacity < encoded_length ||
      encoded_length > kMaximumDiscoveryMessageSize) {
    return DiscoveryProtocolStatus::kBufferTooSmall;
  }
  output[0] = request.version;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.request);
  wire::Write32(output + 6, request.reply_endpoint);
  output[10] = static_cast<uint8_t>(request.name_length);
  for (uint32_t index = 0; index < request.name_length; ++index) {
    output[kRequestHeaderSize + index] =
        static_cast<uint8_t>(request.name[index]);
  }
  *length = encoded_length;
  return DiscoveryProtocolStatus::kOk;
}

DiscoveryProtocolStatus DecodeDiscoveryRequest(
    const uint8_t* input, uint32_t length, DiscoveryRequestMessage* request) {
  if (input == nullptr || request == nullptr || length < kRequestHeaderSize ||
      length > kMaximumDiscoveryMessageSize ||
      input[0] != kDiscoveryProtocolVersion ||
      !ValidDiscoveryRequest(static_cast<DiscoveryRequest>(input[5]))) {
    return DiscoveryProtocolStatus::kMalformed;
  }
  const uint32_t name_length = input[10];
  if (name_length == 0 || name_length > kMaximumServiceName ||
      length != kRequestHeaderSize + name_length) {
    return DiscoveryProtocolStatus::kMalformed;
  }
  *request = DiscoveryRequestMessage{};
  request->version = input[0];
  request->request_id = wire::Read32(input + 1);
  request->request = static_cast<DiscoveryRequest>(input[5]);
  request->reply_endpoint = wire::Read32(input + 6);
  request->name_length = name_length;
  for (uint32_t index = 0; index < name_length; ++index) {
    request->name[index] =
        static_cast<char>(input[kRequestHeaderSize + index]);
  }
  request->name[name_length] = '\0';
  return DiscoveryProtocolStatus::kOk;
}

DiscoveryProtocolStatus EncodeDiscoveryReply(
    const DiscoveryReplyMessage& reply, uint8_t* output, uint32_t capacity,
    uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      reply.version != kDiscoveryProtocolVersion ||
      !ValidServiceStatus(reply.status) ||
      (reply.status == ServiceStatus::kOk && reply.endpoint == 0)) {
    return DiscoveryProtocolStatus::kInvalidRequest;
  }
  if (capacity < kReplySize) return DiscoveryProtocolStatus::kBufferTooSmall;
  output[0] = reply.version;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  wire::Write32(output + 6, reply.endpoint);
  *length = kReplySize;
  return DiscoveryProtocolStatus::kOk;
}

DiscoveryProtocolStatus DecodeDiscoveryReply(const uint8_t* input,
                                             uint32_t length,
                                             DiscoveryReplyMessage* reply) {
  if (input == nullptr || reply == nullptr || length != kReplySize ||
      input[0] != kDiscoveryProtocolVersion ||
      !ValidServiceStatus(static_cast<ServiceStatus>(input[5]))) {
    return DiscoveryProtocolStatus::kMalformed;
  }
  const uint32_t endpoint = wire::Read32(input + 6);
  if (static_cast<ServiceStatus>(input[5]) == ServiceStatus::kOk &&
      endpoint == 0) {
    return DiscoveryProtocolStatus::kMalformed;
  }
  *reply = DiscoveryReplyMessage{};
  reply->version = input[0];
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<ServiceStatus>(input[5]);
  reply->endpoint = endpoint;
  return DiscoveryProtocolStatus::kOk;
}

}  // namespace ooos
