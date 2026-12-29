#include "ooos/keyboard_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool ValidOperation(KeyboardOperation operation) {
  return operation == KeyboardOperation::kSubmitSet1Byte ||
         operation == KeyboardOperation::kReadEvent;
}

bool ValidStatus(KeyboardStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(KeyboardStatus::kUnavailable);
}

}  // namespace

bool EncodeKeyboardRequest(const KeyboardRequest& request, uint8_t* output,
                           uint32_t capacity, uint32_t* length) {
  if (output == nullptr || length == nullptr || request.reply_endpoint == 0 ||
      !ValidOperation(request.operation) || capacity < kKeyboardRequestHeaderBytes)
    return false;
  const uint16_t payload_bytes =
      request.operation == KeyboardOperation::kSubmitSet1Byte ? 1 : 0;
  if (capacity < kKeyboardRequestHeaderBytes + payload_bytes) return false;
  output[0] = kKeyboardProtocolVersion;
  output[1] = static_cast<uint8_t>(request.operation);
  wire::Write32(output + 2, request.request_id);
  wire::Write32(output + 6, request.reply_endpoint);
  wire::Write16(output + 10, payload_bytes);
  if (payload_bytes != 0) output[kKeyboardRequestHeaderBytes] = request.byte;
  *length = kKeyboardRequestHeaderBytes + payload_bytes;
  return true;
}

bool DecodeKeyboardRequest(const uint8_t* input, uint32_t length,
                           KeyboardRequest* request) {
  if (input == nullptr || request == nullptr ||
      length < kKeyboardRequestHeaderBytes ||
      input[0] != kKeyboardProtocolVersion || input[1] < 1 || input[1] > 2)
    return false;
  const auto operation = static_cast<KeyboardOperation>(input[1]);
  const uint16_t payload_bytes = wire::Read16(input + 10);
  const uint16_t expected =
      operation == KeyboardOperation::kSubmitSet1Byte ? 1 : 0;
  const uint32_t reply_endpoint = wire::Read32(input + 6);
  if (reply_endpoint == 0 || payload_bytes != expected ||
      length != kKeyboardRequestHeaderBytes + payload_bytes)
    return false;
  request->request_id = wire::Read32(input + 2);
  request->operation = operation;
  request->reply_endpoint = reply_endpoint;
  request->byte = payload_bytes == 0 ? 0 : input[kKeyboardRequestHeaderBytes];
  return true;
}

bool EncodeKeyboardReply(const KeyboardReply& reply, uint8_t* output,
                         uint32_t capacity, uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidStatus(reply.status))
    return false;
  const bool has_event = reply.status == KeyboardStatus::kOk && reply.has_event;
  const uint32_t payload_bytes = has_event ? kKeyboardEventBytes : 0;
  if (capacity < kKeyboardReplyHeaderBytes + payload_bytes) return false;
  output[0] = kKeyboardProtocolVersion;
  output[1] = static_cast<uint8_t>(reply.status);
  wire::Write32(output + 2, reply.request_id);
  wire::Write16(output + 6, static_cast<uint16_t>(payload_bytes));
  output[8] = 0;
  if (has_event) {
    output[9] = reply.event.scancode;
    output[10] = static_cast<uint8_t>((reply.event.extended ? 1 : 0) |
                                      (reply.event.pressed ? 2 : 0));
    wire::Write32(output + 11, reply.event.codepoint);
  }
  *length = kKeyboardReplyHeaderBytes + payload_bytes;
  return true;
}

bool DecodeKeyboardReply(const uint8_t* input, uint32_t length,
                         KeyboardReply* reply) {
  if (input == nullptr || reply == nullptr ||
      length < kKeyboardReplyHeaderBytes ||
      input[0] != kKeyboardProtocolVersion ||
      input[1] > static_cast<uint8_t>(KeyboardStatus::kUnavailable) ||
      input[8] != 0)
    return false;
  const auto status = static_cast<KeyboardStatus>(input[1]);
  const uint16_t payload_bytes = wire::Read16(input + 6);
  const bool has_event = payload_bytes == kKeyboardEventBytes;
  if ((payload_bytes != 0 && !has_event) ||
      (has_event && status != KeyboardStatus::kOk) ||
      length != kKeyboardReplyHeaderBytes + payload_bytes)
    return false;
  KeyboardKeyEvent event{};
  if (has_event) {
    if ((input[10] & ~3u) != 0 || input[9] > 127) return false;
    event.scancode = input[9];
    event.extended = (input[10] & 1) != 0;
    event.pressed = (input[10] & 2) != 0;
    event.codepoint = wire::Read32(input + 11);
    if ((event.codepoint >= 0xD800 && event.codepoint <= 0xDFFF) ||
        event.codepoint > 0x10FFFF || (!event.pressed && event.codepoint != 0))
      return false;
  }
  reply->request_id = wire::Read32(input + 2);
  reply->status = status;
  reply->has_event = has_event;
  reply->event = event;
  return true;
}

}  // namespace ooos::module
