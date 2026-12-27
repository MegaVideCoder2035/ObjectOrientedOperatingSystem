#include "ooos/virtual_terminal_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {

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
      (operation != VirtualTerminalOperation::kWrite &&
       operation != VirtualTerminalOperation::kClear)) {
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
          static_cast<uint8_t>(VirtualTerminalStatus::kIoError) ||
      capacity < kVirtualTerminalReplyBytes) {
    return false;
  }
  output[0] = kVirtualTerminalProtocolVersion;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  *length = kVirtualTerminalReplyBytes;
  return true;
}

bool DecodeVirtualTerminalReply(const uint8_t* input, uint32_t length,
                                VirtualTerminalReply* reply) {
  if (input == nullptr || reply == nullptr || length != kVirtualTerminalReplyBytes ||
      input[0] != kVirtualTerminalProtocolVersion ||
      input[5] > static_cast<uint8_t>(VirtualTerminalStatus::kIoError)) {
    return false;
  }
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<VirtualTerminalStatus>(input[5]);
  return true;
}

}  // namespace ooos::module
