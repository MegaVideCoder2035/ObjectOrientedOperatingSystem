#include <cstdint>

#include "ooos/discovery_protocol.h"
#include "test_harness.h"

namespace {

using ooos::DecodeDiscoveryReply;
using ooos::DecodeDiscoveryRequest;
using ooos::DiscoveryProtocolStatus;
using ooos::DiscoveryReplyMessage;
using ooos::DiscoveryRequest;
using ooos::DiscoveryRequestMessage;
using ooos::EncodeDiscoveryReply;
using ooos::EncodeDiscoveryRequest;
using ooos::ServiceStatus;
using ooos::kDiscoveryProtocolVersion;
using ooos::kMaximumDiscoveryMessageSize;
using ooos::kMaximumServiceName;

int RequestRoundTrip() {
  DiscoveryRequestMessage request{};
  request.version = kDiscoveryProtocolVersion;
  request.request_id = 0x11223344;
  request.request = DiscoveryRequest::kLookup;
  request.reply_endpoint = 0x55667788;
  request.name_length = 6;
  const char name[] = "folder";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = name[index];

  uint8_t encoded[kMaximumDiscoveryMessageSize] = {};
  uint32_t length = 0;
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, sizeof(encoded),
                                    &length) == DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(length == 17);
  OOOS_CHECK(encoded[0] == kDiscoveryProtocolVersion);
  OOOS_CHECK(encoded[1] == 0x44 && encoded[2] == 0x33 &&
             encoded[3] == 0x22 && encoded[4] == 0x11);
  OOOS_CHECK(encoded[5] == static_cast<uint8_t>(DiscoveryRequest::kLookup));
  OOOS_CHECK(encoded[6] == 0x88 && encoded[7] == 0x77 &&
             encoded[8] == 0x66 && encoded[9] == 0x55);
  OOOS_CHECK(encoded[10] == 6);
  OOOS_CHECK(encoded[11] == 'f' && encoded[16] == 'r');

  DiscoveryRequestMessage decoded{};
  OOOS_CHECK(DecodeDiscoveryRequest(encoded, length, &decoded) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(decoded.version == kDiscoveryProtocolVersion);
  OOOS_CHECK(decoded.request_id == request.request_id);
  OOOS_CHECK(decoded.request == DiscoveryRequest::kLookup);
  OOOS_CHECK(decoded.reply_endpoint == request.reply_endpoint);
  OOOS_CHECK(decoded.name_length == 6);
  OOOS_CHECK(decoded.name[0] == 'f' && decoded.name[5] == 'r' &&
             decoded.name[6] == '\0');

  // Maximum name length fills the request within the message limit.
  request.name_length = kMaximumServiceName;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = 'a';
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, sizeof(encoded),
                                    &length) == DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(length == 11 + kMaximumServiceName);
  OOOS_CHECK(DecodeDiscoveryRequest(encoded, length, &decoded) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(decoded.name_length == kMaximumServiceName);
  return 0;
}

int RequestValidation() {
  DiscoveryRequestMessage request{};
  request.version = kDiscoveryProtocolVersion;
  request.request = DiscoveryRequest::kLookup;
  request.name_length = 1;
  request.name[0] = 'x';
  uint8_t encoded[kMaximumDiscoveryMessageSize] = {};
  uint32_t length = 0;

  // Bad version, unknown opcode, and bad name lengths are rejected.
  request.version = 2;
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, sizeof(encoded),
                                    &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  request.version = kDiscoveryProtocolVersion;
  request.request = static_cast<DiscoveryRequest>(9);
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, sizeof(encoded),
                                    &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  request.request = DiscoveryRequest::kLookup;
  request.name_length = 0;
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, sizeof(encoded),
                                    &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  request.name_length = kMaximumServiceName + 1;
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, sizeof(encoded),
                                    &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  request.name_length = 1;
  OOOS_CHECK(EncodeDiscoveryRequest(request, nullptr, sizeof(encoded),
                                    &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, sizeof(encoded),
                                    nullptr) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, 4, &length) ==
             DiscoveryProtocolStatus::kBufferTooSmall);

  request.name_length = 1;
  OOOS_CHECK(EncodeDiscoveryRequest(request, encoded, sizeof(encoded),
                                    &length) == DiscoveryProtocolStatus::kOk);
  DiscoveryRequestMessage decoded{};
  encoded[0] = 2;
  OOOS_CHECK(DecodeDiscoveryRequest(encoded, length, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  encoded[0] = kDiscoveryProtocolVersion;
  OOOS_CHECK(DecodeDiscoveryRequest(encoded, length - 1, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeDiscoveryRequest(encoded, length + 1, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  encoded[5] = 9;
  OOOS_CHECK(DecodeDiscoveryRequest(encoded, length, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  encoded[5] = static_cast<uint8_t>(DiscoveryRequest::kLookup);
  OOOS_CHECK(DecodeDiscoveryRequest(nullptr, length, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeDiscoveryRequest(encoded, length, nullptr) ==
             DiscoveryProtocolStatus::kMalformed);
  return 0;
}

int ReplyRoundTripAndValidation() {
  DiscoveryReplyMessage reply{};
  reply.version = kDiscoveryProtocolVersion;
  reply.request_id = 0xA1B2C3D4;
  reply.status = ServiceStatus::kOk;
  reply.endpoint = 0x01020304;
  uint8_t encoded[kMaximumDiscoveryMessageSize] = {};
  uint32_t length = 0;
  OOOS_CHECK(EncodeDiscoveryReply(reply, encoded, sizeof(encoded), &length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(length == 10);
  OOOS_CHECK(encoded[0] == kDiscoveryProtocolVersion);
  OOOS_CHECK(encoded[1] == 0xD4 && encoded[2] == 0xC3 &&
             encoded[3] == 0xB2 && encoded[4] == 0xA1);
  OOOS_CHECK(encoded[5] == static_cast<uint8_t>(ServiceStatus::kOk));
  OOOS_CHECK(encoded[6] == 0x04 && encoded[9] == 0x01);

  DiscoveryReplyMessage decoded{};
  OOOS_CHECK(DecodeDiscoveryReply(encoded, length, &decoded) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(decoded.version == kDiscoveryProtocolVersion);
  OOOS_CHECK(decoded.request_id == reply.request_id);
  OOOS_CHECK(decoded.status == ServiceStatus::kOk);
  OOOS_CHECK(decoded.endpoint == reply.endpoint);

  // Errors may carry a zero endpoint, but kOk requires a non-zero endpoint.
  reply.status = ServiceStatus::kNotFound;
  reply.endpoint = 0;
  OOOS_CHECK(EncodeDiscoveryReply(reply, encoded, sizeof(encoded), &length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(DecodeDiscoveryReply(encoded, length, &decoded) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(decoded.status == ServiceStatus::kNotFound &&
             decoded.endpoint == 0);
  reply.status = ServiceStatus::kOk;
  reply.endpoint = 0;
  OOOS_CHECK(EncodeDiscoveryReply(reply, encoded, sizeof(encoded), &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  reply.endpoint = 1;
  reply.version = 3;
  OOOS_CHECK(EncodeDiscoveryReply(reply, encoded, sizeof(encoded), &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  reply.version = kDiscoveryProtocolVersion;
  reply.status = static_cast<ServiceStatus>(200);
  OOOS_CHECK(EncodeDiscoveryReply(reply, encoded, sizeof(encoded), &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  reply.status = ServiceStatus::kOk;
  OOOS_CHECK(EncodeDiscoveryReply(reply, encoded, 4, &length) ==
             DiscoveryProtocolStatus::kBufferTooSmall);
  OOOS_CHECK(EncodeDiscoveryReply(reply, nullptr, sizeof(encoded), &length) ==
             DiscoveryProtocolStatus::kInvalidRequest);
  OOOS_CHECK(EncodeDiscoveryReply(reply, encoded, sizeof(encoded), nullptr) ==
             DiscoveryProtocolStatus::kInvalidRequest);

  OOOS_CHECK(EncodeDiscoveryReply(reply, encoded, sizeof(encoded), &length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(DecodeDiscoveryReply(encoded, length - 1, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  encoded[0] = 2;
  OOOS_CHECK(DecodeDiscoveryReply(encoded, length, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  encoded[0] = kDiscoveryProtocolVersion;
  encoded[5] = 200;
  OOOS_CHECK(DecodeDiscoveryReply(encoded, length, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeDiscoveryReply(nullptr, length, &decoded) ==
             DiscoveryProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeDiscoveryReply(encoded, length, nullptr) ==
             DiscoveryProtocolStatus::kMalformed);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"discovery_protocol.request_round_trip", RequestRoundTrip},
      {"discovery_protocol.request_validation", RequestValidation},
      {"discovery_protocol.reply_round_trip_and_validation",
       ReplyRoundTripAndValidation},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
