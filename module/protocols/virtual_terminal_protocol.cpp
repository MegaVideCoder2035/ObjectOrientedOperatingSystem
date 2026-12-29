#include "ooos/virtual_terminal_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {

bool EncodeVirtualTerminalRequest(const VirtualTerminalRequest& request,
                                  uint8_t* output, uint32_t capacity,
                                  uint32_t* length) {
  if (output == nullptr || length == nullptr || request.reply_endpoint == 0 ||
      request.payload_length > kVirtualTerminalMaximumWriteBytes ||
      (request.payload_length != 0 && request.payload == nullptr) ||
      capacity < kVirtualTerminalRequestHeaderBytes + request.payload_length ||
      (request.operation == VirtualTerminalOperation::kWrite &&
       request.payload_length == 0) ||
      (request.operation == VirtualTerminalOperation::kClear &&
       request.payload_length != 0) ||
      (request.operation == VirtualTerminalOperation::kReadLine &&
       (request.payload_length != 2 || request.payload == nullptr ||
        wire::Read16(request.payload) == 0 ||
        wire::Read16(request.payload) > kVirtualTerminalMaximumReadBytes)) ||
      (request.operation != VirtualTerminalOperation::kWrite &&
       request.operation != VirtualTerminalOperation::kClear &&
       request.operation != VirtualTerminalOperation::kReadLine)) {
    return false;
  }
  output[0] = kVirtualTerminalProtocolVersion;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.operation);
  wire::Write32(output + 6, request.reply_endpoint);
  wire::Write16(output + 10, request.payload_length);
  for (uint32_t index = 0; index < request.payload_length; ++index)
    output[kVirtualTerminalRequestHeaderBytes + index] = request.payload[index];
  *length = kVirtualTerminalRequestHeaderBytes + request.payload_length;
  return true;
}

bool DecodeVirtualTerminalRequest(const uint8_t* input, uint32_t length,
                                  VirtualTerminalRequest* request) {
  if (input == nullptr || request == nullptr ||
      length < kVirtualTerminalRequestHeaderBytes ||
      input[0] != kVirtualTerminalProtocolVersion) {
    return false;
  }
  const uint32_t payload_length = wire::Read16(input + 10);
  const auto operation = static_cast<VirtualTerminalOperation>(input[5]);
  const uint32_t reply_endpoint = wire::Read32(input + 6);
  if (reply_endpoint == 0 ||
      length != kVirtualTerminalRequestHeaderBytes + payload_length) {
    return false;
  }
  if ((operation == VirtualTerminalOperation::kWrite &&
       (payload_length == 0 ||
        payload_length > kVirtualTerminalMaximumWriteBytes)) ||
      (operation == VirtualTerminalOperation::kClear && payload_length != 0) ||
      (operation == VirtualTerminalOperation::kReadLine &&
       (payload_length != 2 || wire::Read16(input + 12) == 0 ||
        wire::Read16(input + 12) > kVirtualTerminalMaximumReadBytes)) ||
      (operation != VirtualTerminalOperation::kWrite &&
       operation != VirtualTerminalOperation::kClear &&
       operation != VirtualTerminalOperation::kReadLine)) {
    return false;
  }
  request->request_id = wire::Read32(input + 1);
  request->operation = operation;
  request->reply_endpoint = reply_endpoint;
  request->payload_length = static_cast<uint16_t>(payload_length);
  request->payload = input + kVirtualTerminalRequestHeaderBytes;
  return true;
}

bool EncodeVirtualTerminalReply(const VirtualTerminalReply& reply,
                                uint8_t* output, uint32_t capacity,
                                uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      static_cast<uint8_t>(reply.status) >
          static_cast<uint8_t>(VirtualTerminalStatus::kNoInput) ||
      reply.payload_length > kVirtualTerminalMaximumReadBytes ||
      (reply.payload_length != 0 &&
       reply.status != VirtualTerminalStatus::kOk) ||
      (reply.payload_length != 0 && reply.payload == nullptr) ||
      capacity < kVirtualTerminalReplyBytes + reply.payload_length) {
    return false;
  }
  output[0] = kVirtualTerminalProtocolVersion;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  for (uint32_t index = 0; index < reply.payload_length; ++index)
    output[kVirtualTerminalReplyBytes + index] = reply.payload[index];
  *length = kVirtualTerminalReplyBytes + reply.payload_length;
  return true;
}

bool DecodeVirtualTerminalReply(const uint8_t* input, uint32_t length,
                                VirtualTerminalReply* reply) {
  if (input == nullptr || reply == nullptr ||
      length < kVirtualTerminalReplyBytes ||
      length > kVirtualTerminalMaximumReplyBytes ||
      input[0] != kVirtualTerminalProtocolVersion ||
      input[5] > static_cast<uint8_t>(VirtualTerminalStatus::kNoInput)) {
    return false;
  }
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<VirtualTerminalStatus>(input[5]);
  reply->payload_length = static_cast<uint16_t>(length - kVirtualTerminalReplyBytes);
  if (reply->payload_length != 0 &&
      reply->status != VirtualTerminalStatus::kOk)
    return false;
  reply->payload = input + kVirtualTerminalReplyBytes;
  return true;
}

}  // namespace ooos::module
