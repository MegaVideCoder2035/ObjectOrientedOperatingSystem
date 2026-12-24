#include <stdint.h>

#include "ooos/module_smoke_protocol.h"
#include "test_harness.h"

namespace {

void Write32(uint8_t* bytes, uint32_t value) {
  ooos::module::WriteLittleEndian32(bytes, value);
}

int TestDecodeEchoRequest() {
  uint8_t input[] = {0x78, 0x56, 0x34, 0x12, 3, 0, 0, 0, 'e', 'c', 'o'};
  ooos::module::EchoRequestView request{};
  OOOS_CHECK(ooos::module::DecodeEchoRequest(input, sizeof(input), &request));
  OOOS_CHECK(request.reply_endpoint == 0x12345678);
  OOOS_CHECK(request.payload_length == 3);
  OOOS_CHECK(request.payload[0] == 'e');
  OOOS_CHECK(request.payload[1] == 'c');
  OOOS_CHECK(request.payload[2] == 'o');
  return 0;
}

int TestRejectInvalidEchoRequests() {
  uint8_t input[ooos::module::kEchoMaximumMessageBytes]{};
  ooos::module::EchoRequestView request{};

  OOOS_CHECK(!ooos::module::DecodeEchoRequest(nullptr, sizeof(input), &request));
  OOOS_CHECK(!ooos::module::DecodeEchoRequest(input, sizeof(input), nullptr));
  OOOS_CHECK(!ooos::module::DecodeEchoRequest(
      input, ooos::module::kEchoRequestHeaderBytes - 1, &request));

  Write32(input, 0);
  Write32(input + 4, 0);
  OOOS_CHECK(!ooos::module::DecodeEchoRequest(input,
                                         ooos::module::kEchoRequestHeaderBytes,
                                         &request));

  Write32(input, 1);
  Write32(input + 4, 1);
  OOOS_CHECK(!ooos::module::DecodeEchoRequest(input,
                                         ooos::module::kEchoRequestHeaderBytes,
                                         &request));

  Write32(input + 4, ooos::module::kEchoMaximumPayloadBytes + 1);
  OOOS_CHECK(!ooos::module::DecodeEchoRequest(input, sizeof(input), &request));
  OOOS_CHECK(!ooos::module::DecodeEchoRequest(
      input, ooos::module::kEchoMaximumMessageBytes + 1, &request));
  return 0;
}

int TestEncodeAndDecodeEchoReply() {
  const uint8_t payload[] = {'h', 'e', 'l', 'l', 'o'};
  uint8_t output[ooos::module::kEchoReplyHeaderBytes + sizeof(payload)]{};
  uint32_t output_length = 0;
  OOOS_CHECK(ooos::module::EncodeEchoReply(payload, sizeof(payload), output,
                                      sizeof(output), &output_length));
  OOOS_CHECK(output_length == sizeof(output));

  const uint8_t* decoded_payload = nullptr;
  uint32_t decoded_length = 0;
  OOOS_CHECK(ooos::module::DecodeEchoReply(output, output_length, &decoded_payload,
                                      &decoded_length));
  OOOS_CHECK(decoded_length == sizeof(payload));
  for (uint32_t index = 0; index < sizeof(payload); ++index)
    OOOS_CHECK(decoded_payload[index] == payload[index]);
  return 0;
}

int TestEchoReplyBounds() {
  uint8_t output[ooos::module::kEchoMaximumMessageBytes]{};
  uint32_t output_length = 99;
  OOOS_CHECK(!ooos::module::EncodeEchoReply(nullptr, 1, output, sizeof(output),
                                       &output_length));
  OOOS_CHECK(!ooos::module::EncodeEchoReply(nullptr, 0, nullptr, sizeof(output),
                                       &output_length));
  OOOS_CHECK(!ooos::module::EncodeEchoReply(nullptr, 0, output,
                                       ooos::module::kEchoReplyHeaderBytes - 1,
                                       &output_length));
  OOOS_CHECK(!ooos::module::EncodeEchoReply(
      output, ooos::module::kEchoMaximumPayloadBytes + 1, output,
      sizeof(output), &output_length));

  const uint8_t* payload = nullptr;
  uint32_t payload_length = 0;
  OOOS_CHECK(!ooos::module::DecodeEchoReply(nullptr, 4, &payload, &payload_length));
  OOOS_CHECK(!ooos::module::DecodeEchoReply(output, 3, &payload, &payload_length));
  OOOS_CHECK(!ooos::module::DecodeEchoReply(output, 4, nullptr, &payload_length));
  OOOS_CHECK(!ooos::module::DecodeEchoReply(output, 4, &payload, nullptr));

  Write32(output, 1);
  OOOS_CHECK(!ooos::module::DecodeEchoReply(output, 4, &payload, &payload_length));
  Write32(output, ooos::module::kEchoMaximumPayloadBytes + 1);
  OOOS_CHECK(!ooos::module::DecodeEchoReply(output, sizeof(output), &payload,
                                       &payload_length));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"module echo request decode", TestDecodeEchoRequest},
      {"module echo request validation", TestRejectInvalidEchoRequests},
      {"module echo reply round trip", TestEncodeAndDecodeEchoReply},
      {"module echo reply bounds", TestEchoReplyBounds},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
