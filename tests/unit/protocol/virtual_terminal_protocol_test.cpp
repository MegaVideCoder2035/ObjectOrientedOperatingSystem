#include "ooos/virtual_terminal_protocol.h"

#include <cassert>
#include <cstdint>

int main() {
  uint8_t count[2]{8, 0};
  ooos::module::VirtualTerminalRequest request{
      12, ooos::module::VirtualTerminalOperation::kReadLine, 41, 2, count};
  uint8_t request_wire[ooos::module::kVirtualTerminalRequestHeaderBytes + 2]{};
  uint32_t request_length = 0;
  assert(ooos::module::EncodeVirtualTerminalRequest(
      request, request_wire, sizeof(request_wire), &request_length));
  ooos::module::VirtualTerminalRequest decoded_request{};
  assert(ooos::module::DecodeVirtualTerminalRequest(
      request_wire, request_length, &decoded_request));
  assert(decoded_request.operation ==
             ooos::module::VirtualTerminalOperation::kReadLine &&
         decoded_request.payload_length == 2 &&
         decoded_request.reply_endpoint == 41);

  const uint8_t line[] = {'h', 'i', '\n'};
  ooos::module::VirtualTerminalReply reply{
      12, ooos::module::VirtualTerminalStatus::kOk, sizeof(line), line};
  uint8_t reply_wire[ooos::module::kVirtualTerminalMaximumReplyBytes]{};
  uint32_t reply_length = 0;
  assert(ooos::module::EncodeVirtualTerminalReply(
      reply, reply_wire, sizeof(reply_wire), &reply_length));
  ooos::module::VirtualTerminalReply decoded_reply{};
  assert(ooos::module::DecodeVirtualTerminalReply(
      reply_wire, reply_length, &decoded_reply));
  assert(decoded_reply.request_id == 12 && decoded_reply.payload_length == 3 &&
         decoded_reply.payload[0] == 'h' && decoded_reply.payload[2] == '\n');

  reply.status = ooos::module::VirtualTerminalStatus::kNoInput;
  reply.payload_length = 0;
  reply.payload = nullptr;
  assert(ooos::module::EncodeVirtualTerminalReply(
      reply, reply_wire, sizeof(reply_wire), &reply_length));
  assert(ooos::module::DecodeVirtualTerminalReply(
      reply_wire, reply_length, &decoded_reply));
  assert(decoded_reply.status == ooos::module::VirtualTerminalStatus::kNoInput);
}
