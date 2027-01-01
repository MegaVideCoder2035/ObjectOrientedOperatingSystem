#include "ooos/vfs_object_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool ValidOperation(VfsObjectOperation operation) {
  const uint8_t value = static_cast<uint8_t>(operation);
  return value >= static_cast<uint8_t>(VfsObjectOperation::kLookup) &&
         value <= static_cast<uint8_t>(VfsObjectOperation::kSetPermissions);
}

bool ValidStatus(VfsObjectStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(VfsObjectStatus::kDirectoryNotEmpty);
}

bool ValidRequest(const VfsObjectRequest& request) {
  return request.version == kVfsObjectProtocolVersion &&
         ValidOperation(request.operation) && request.reply_endpoint != 0 &&
         request.payload_length <= kVfsObjectMaximumPayloadBytes &&
         (request.payload_length == 0 || request.payload != nullptr);
}

bool ValidReply(const VfsObjectReply& reply) {
  return reply.version == kVfsObjectProtocolVersion &&
         ValidStatus(reply.status) &&
         reply.payload_length <=
             kVfsObjectMaximumMessageBytes - kVfsObjectReplyHeaderBytes &&
         (reply.payload_length == 0 || reply.payload != nullptr);
}

}  // namespace

VfsObjectProtocolStatus EncodeVfsObjectRequest(
    const VfsObjectRequest& request, uint8_t* output, uint32_t capacity,
    uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidRequest(request))
    return VfsObjectProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length =
      kVfsObjectRequestHeaderBytes + request.payload_length;
  if (capacity < encoded_length)
    return VfsObjectProtocolStatus::kBufferTooSmall;
  output[0] = request.version;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.operation);
  wire::Write32(output + 6, request.reply_endpoint);
  wire::Write64(output + 10, request.transaction_id);
  wire::Write16(output + 18, static_cast<uint16_t>(request.payload_length));
  for (uint32_t index = 0; index < request.payload_length; ++index)
    output[kVfsObjectRequestHeaderBytes + index] = request.payload[index];
  *length = encoded_length;
  return VfsObjectProtocolStatus::kOk;
}

VfsObjectProtocolStatus DecodeVfsObjectRequest(const uint8_t* input,
                                               uint32_t length,
                                               VfsObjectRequest* request) {
  if (input == nullptr || request == nullptr ||
      length < kVfsObjectRequestHeaderBytes ||
      length > kVfsObjectMaximumMessageBytes ||
      input[0] != kVfsObjectProtocolVersion) {
    return VfsObjectProtocolStatus::kMalformed;
  }
  const uint32_t payload_length = wire::Read16(input + 18);
  if (payload_length > kVfsObjectMaximumPayloadBytes ||
      length != kVfsObjectRequestHeaderBytes + payload_length) {
    return VfsObjectProtocolStatus::kMalformed;
  }
  *request = VfsObjectRequest{};
  request->version = input[0];
  request->request_id = wire::Read32(input + 1);
  request->operation = static_cast<VfsObjectOperation>(input[5]);
  request->reply_endpoint = wire::Read32(input + 6);
  request->transaction_id = wire::Read64(input + 10);
  request->payload_length = payload_length;
  request->payload = input + kVfsObjectRequestHeaderBytes;
  return ValidRequest(*request) ? VfsObjectProtocolStatus::kOk
                                : VfsObjectProtocolStatus::kMalformed;
}

VfsObjectProtocolStatus EncodeVfsObjectReply(const VfsObjectReply& reply,
                                             uint8_t* output,
                                             uint32_t capacity,
                                             uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidReply(reply))
    return VfsObjectProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length =
      kVfsObjectReplyHeaderBytes + reply.payload_length;
  if (capacity < encoded_length)
    return VfsObjectProtocolStatus::kBufferTooSmall;
  output[0] = reply.version;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  wire::Write16(output + 6, static_cast<uint16_t>(reply.payload_length));
  for (uint32_t index = 0; index < reply.payload_length; ++index)
    output[kVfsObjectReplyHeaderBytes + index] = reply.payload[index];
  *length = encoded_length;
  return VfsObjectProtocolStatus::kOk;
}

VfsObjectProtocolStatus DecodeVfsObjectReply(const uint8_t* input,
                                             uint32_t length,
                                             VfsObjectReply* reply) {
  if (input == nullptr || reply == nullptr ||
      length < kVfsObjectReplyHeaderBytes ||
      length > kVfsObjectMaximumMessageBytes ||
      input[0] != kVfsObjectProtocolVersion) {
    return VfsObjectProtocolStatus::kMalformed;
  }
  const uint32_t payload_length = wire::Read16(input + 6);
  if (length != kVfsObjectReplyHeaderBytes + payload_length) {
    return VfsObjectProtocolStatus::kMalformed;
  }
  *reply = VfsObjectReply{};
  reply->version = input[0];
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<VfsObjectStatus>(input[5]);
  reply->payload_length = payload_length;
  reply->payload = input + kVfsObjectReplyHeaderBytes;
  return ValidReply(*reply) ? VfsObjectProtocolStatus::kOk
                            : VfsObjectProtocolStatus::kMalformed;
}

}  // namespace ooos::module
