#include "ooos/keyboard_protocol.h"

#include <cassert>
#include <cstdint>

namespace {

void TestDriverByteRequestRoundTrip() {
  const ooos::module::KeyboardRequest request{
      0x10203040, ooos::module::KeyboardOperation::kSubmitSet1Byte, 17, 0xE0};
  uint8_t bytes[ooos::module::kKeyboardMaximumMessageBytes]{};
  uint32_t length = 0;
  assert(ooos::module::EncodeKeyboardRequest(request, bytes, sizeof(bytes),
                                              &length));
  ooos::module::KeyboardRequest decoded{};
  assert(ooos::module::DecodeKeyboardRequest(bytes, length, &decoded));
  assert(decoded.request_id == request.request_id && decoded.byte == 0xE0 &&
         decoded.reply_endpoint == 17 &&
         decoded.operation == request.operation);
}

void TestClientReadRequestAndMalformedLengths() {
  const ooos::module::KeyboardRequest request{
      19, ooos::module::KeyboardOperation::kReadEvent, 4, 0};
  uint8_t bytes[ooos::module::kKeyboardMaximumMessageBytes]{};
  uint32_t length = 0;
  assert(ooos::module::EncodeKeyboardRequest(request, bytes, sizeof(bytes),
                                              &length));
  assert(length == ooos::module::kKeyboardRequestHeaderBytes);
  ooos::module::KeyboardRequest decoded{};
  assert(ooos::module::DecodeKeyboardRequest(bytes, length, &decoded));
  bytes[10] = 1;
  assert(!ooos::module::DecodeKeyboardRequest(bytes, length, &decoded));
}

void TestRepliesWithAndWithoutEvent() {
  uint8_t bytes[ooos::module::kKeyboardReplyHeaderBytes +
                ooos::module::kKeyboardEventBytes]{};
  uint32_t length = 0;
  ooos::module::KeyboardReply reply{};
  reply.request_id = 7;
  reply.status = ooos::module::KeyboardStatus::kOk;
  assert(ooos::module::EncodeKeyboardReply(reply, bytes, sizeof(bytes),
                                             &length));
  ooos::module::KeyboardReply decoded{};
  assert(ooos::module::DecodeKeyboardReply(bytes, length, &decoded));
  assert(decoded.status == ooos::module::KeyboardStatus::kOk &&
         !decoded.has_event);

  reply.has_event = true;
  reply.event = ooos::module::KeyboardKeyEvent{30, false, true, 'a'};
  assert(ooos::module::EncodeKeyboardReply(reply, bytes, sizeof(bytes),
                                             &length));
  assert(ooos::module::DecodeKeyboardReply(bytes, length, &decoded));
  assert(decoded.has_event && decoded.event.codepoint == 'a' &&
         decoded.event.pressed);
  bytes[10] = 0x80;
  assert(!ooos::module::DecodeKeyboardReply(bytes, length, &decoded));
}

}  // namespace

int main() {
  TestDriverByteRequestRoundTrip();
  TestClientReadRequestAndMalformedLengths();
  TestRepliesWithAndWithoutEvent();
}
