#include "ooos/boot_image_protocol.h"
#include "test_harness.h"

namespace {

int RequestRoundTrip() {
  uint8_t wire[ooos::module::kBootImageRequestBytes]{};
  const ooos::module::BootImageReadRequest request{0x12345678, 9, 0x10203040,
                                                    512};
  OOOS_CHECK(ooos::module::EncodeBootImageReadRequest(request, wire,
                                                      sizeof(wire)));
  ooos::module::BootImageReadRequest decoded{};
  OOOS_CHECK(ooos::module::DecodeBootImageReadRequest(wire, sizeof(wire),
                                                      &decoded));
  OOOS_CHECK(decoded.request_id == request.request_id &&
             decoded.reply_endpoint == request.reply_endpoint &&
             decoded.offset == request.offset &&
             decoded.capacity == request.capacity);
  return 0;
}

int ReplyRoundTrip() {
  const uint8_t data[] = {1, 2, 3, 4};
  uint8_t wire[ooos::module::kBootImageReplyHeaderBytes + sizeof(data)]{};
  uint32_t length = 0;
  OOOS_CHECK(ooos::module::EncodeBootImageReadReply(
      17, ooos::module::BootImageStatus::kOk, 4096, data, sizeof(data), wire,
      sizeof(wire), &length));
  ooos::module::BootImageReadReply reply{};
  OOOS_CHECK(ooos::module::DecodeBootImageReadReply(wire, length, &reply));
  OOOS_CHECK(reply.request_id == 17 && reply.image_size == 4096 &&
             reply.length == sizeof(data) && reply.bytes[3] == 4);
  return 0;
}

int RejectsMalformedRequestsAndReplies() {
  uint8_t wire[ooos::module::kBootImageRequestBytes]{};
  ooos::module::BootImageReadRequest request{};
  OOOS_CHECK(!ooos::module::DecodeBootImageReadRequest(wire, sizeof(wire),
                                                       &request));
  OOOS_CHECK(!ooos::module::EncodeBootImageReadRequest(
      ooos::module::BootImageReadRequest{1, 2, 0, 0}, wire, sizeof(wire)));
  uint8_t reply[ooos::module::kBootImageReplyHeaderBytes]{};
  OOOS_CHECK(!ooos::module::DecodeBootImageReadReply(reply, sizeof(reply),
                                                     nullptr));
  return 0;
}

int RejectsUnsupportedReplyStatus() {
  uint8_t wire[ooos::module::kBootImageReplyHeaderBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(!ooos::module::EncodeBootImageReadReply(
      1, static_cast<ooos::module::BootImageStatus>(1), 8, nullptr, 0, wire,
      sizeof(wire), &length));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"boot_image_protocol.request_round_trip", RequestRoundTrip},
      {"boot_image_protocol.reply_round_trip", ReplyRoundTrip},
      {"boot_image_protocol.malformed_validation",
       RejectsMalformedRequestsAndReplies},
      {"boot_image_protocol.unsupported_reply_status",
       RejectsUnsupportedReplyStatus},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
