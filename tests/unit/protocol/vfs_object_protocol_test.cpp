#include <cstdint>

#include "ooos/vfs_object_dispatcher.h"
#include "test_harness.h"

namespace {

using namespace ooos::module;

struct MockStore {
  uint64_t last_sender = 0;
  uint32_t calls = 0;
  uint32_t token = 0;
};

VfsObjectStatus MockHandle(uint64_t sender, const VfsObjectRequest& request,
                           VfsObjectReply* reply, void* context) {
  auto* store = static_cast<MockStore*>(context);
  store->last_sender = sender;
  ++store->calls;
  if (request.operation == VfsObjectOperation::kOpen) {
    if (request.payload_length != sizeof(uint32_t))
      return VfsObjectStatus::kInvalidRequest;
    uint32_t token = static_cast<uint32_t>(request.payload[0]) |
                     (static_cast<uint32_t>(request.payload[1]) << 8) |
                     (static_cast<uint32_t>(request.payload[2]) << 16) |
                     (static_cast<uint32_t>(request.payload[3]) << 24);
    return token == store->token ? VfsObjectStatus::kOk
                                 : VfsObjectStatus::kStaleToken;
  }
  reply->payload_length = request.payload_length;
  reply->payload = request.payload;
  return VfsObjectStatus::kOk;
}

int RequestAndReplyRoundTrip() {
  VfsObjectRequest request{};
  request.version = kVfsObjectProtocolVersion;
  request.request_id = 0x10203040;
  request.operation = VfsObjectOperation::kWriteRange;
  request.reply_endpoint = 19;
  const uint8_t payload[] = {0xAA, 0xBB, 0xCC};
  request.payload_length = 3;
  request.payload = payload;

  uint8_t request_wire[kVfsObjectMaximumMessageBytes]{};
  uint32_t request_length = 0;
  OOOS_CHECK(EncodeVfsObjectRequest(request, request_wire,
                                    sizeof(request_wire), &request_length) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(request_length == kVfsObjectRequestHeaderBytes + 3);
  VfsObjectRequest decoded_request{};
  OOOS_CHECK(DecodeVfsObjectRequest(request_wire, request_length,
                                    &decoded_request) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(decoded_request.request_id == request.request_id &&
             decoded_request.operation == request.operation &&
             decoded_request.reply_endpoint == request.reply_endpoint &&
             decoded_request.payload_length == 3 &&
             decoded_request.payload[2] == 0xCC);

  VfsObjectReply reply{};
  reply.version = kVfsObjectProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = VfsObjectStatus::kOk;
  const uint8_t reply_payload[] = {0x12, 0x34};
  reply.payload_length = 2;
  reply.payload = reply_payload;
  uint8_t reply_wire[kVfsObjectMaximumMessageBytes]{};
  uint32_t reply_length = 0;
  OOOS_CHECK(EncodeVfsObjectReply(reply, reply_wire, sizeof(reply_wire),
                                  &reply_length) ==
             VfsObjectProtocolStatus::kOk);
  VfsObjectReply decoded_reply{};
  OOOS_CHECK(DecodeVfsObjectReply(reply_wire, reply_length, &decoded_reply) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(decoded_reply.request_id == request.request_id &&
             decoded_reply.status == VfsObjectStatus::kOk &&
             decoded_reply.payload_length == 2 &&
             decoded_reply.payload[1] == 0x34);
  return 0;
}

int RejectMalformedFrames() {
  VfsObjectRequest request{};
  request.version = kVfsObjectProtocolVersion;
  request.request_id = 1;
  request.operation = VfsObjectOperation::kLookup;
  request.reply_endpoint = 1;
  const uint8_t payload[] = {7};
  request.payload_length = 1;
  request.payload = payload;
  uint8_t wire[kVfsObjectMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeVfsObjectRequest(request, wire, sizeof(wire), &length) ==
             VfsObjectProtocolStatus::kOk);
  VfsObjectRequest decoded{};
  OOOS_CHECK(DecodeVfsObjectRequest(wire, length - 1, &decoded) ==
             VfsObjectProtocolStatus::kMalformed);
  wire[5] = 0xFF;
  OOOS_CHECK(DecodeVfsObjectRequest(wire, length, &decoded) ==
             VfsObjectProtocolStatus::kMalformed);
  wire[5] = static_cast<uint8_t>(VfsObjectOperation::kLookup);
  wire[0] = 3;
  OOOS_CHECK(DecodeVfsObjectRequest(wire, length, &decoded) ==
             VfsObjectProtocolStatus::kMalformed);
  wire[0] = kVfsObjectProtocolVersion;
  wire[10] = 2;
  wire[11] = 0;
  OOOS_CHECK(DecodeVfsObjectRequest(wire, length, &decoded) ==
             VfsObjectProtocolStatus::kMalformed);

  VfsObjectReply reply{};
  reply.version = kVfsObjectProtocolVersion;
  reply.status = VfsObjectStatus::kOk;
  reply.payload_length = kVfsObjectMaximumMessageBytes;
  reply.payload = wire;
  OOOS_CHECK(EncodeVfsObjectReply(reply, wire, sizeof(wire), &length) ==
             VfsObjectProtocolStatus::kInvalidRequest);
  return 0;
}

int AcceptMaximumBoundedFrames() {
  uint8_t payload[kVfsObjectMaximumMessageBytes]{};
  VfsObjectRequest request{};
  request.version = kVfsObjectProtocolVersion;
  request.request_id = 0xFFFFFFFF;
  request.operation = VfsObjectOperation::kReadRange;
  request.reply_endpoint = 1;
  request.payload_length = kVfsObjectMaximumPayloadBytes;
  request.payload = payload;
  payload[0] = 0x5A;
  payload[request.payload_length - 1] = 0xA5;

  uint8_t wire[kVfsObjectMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeVfsObjectRequest(request, wire, sizeof(wire), &length) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(length == kVfsObjectMaximumMessageBytes);
  VfsObjectRequest decoded{};
  OOOS_CHECK(DecodeVfsObjectRequest(wire, length, &decoded) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(decoded.payload_length == kVfsObjectMaximumPayloadBytes &&
             decoded.payload[0] == 0x5A &&
             decoded.payload[decoded.payload_length - 1] == 0xA5);
  return 0;
}

int DispatcherScopesSenderAndRequestIds() {
  MockStore store{};
  VfsObjectRequest request{};
  request.version = kVfsObjectProtocolVersion;
  request.request_id = 7;
  request.operation = VfsObjectOperation::kLookup;
  request.reply_endpoint = 40;
  const uint8_t payload[] = {0xA1};
  request.payload_length = 1;
  request.payload = payload;
  uint8_t wire[kVfsObjectMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeVfsObjectRequest(request, wire, sizeof(wire), &length) ==
             VfsObjectProtocolStatus::kOk);

  VfsObjectReply first{};
  OOOS_CHECK(DispatchVfsObjectRequest(wire, length, 101, 101, MockHandle,
                                      &store, &first) ==
             VfsObjectDispatchStatus::kOk);
  OOOS_CHECK(first.request_id == 7 && store.last_sender == 101 &&
             store.calls == 1);
  VfsObjectReply second{};
  OOOS_CHECK(DispatchVfsObjectRequest(wire, length, 202, 202, MockHandle,
                                      &store, &second) ==
             VfsObjectDispatchStatus::kOk);
  OOOS_CHECK(second.request_id == first.request_id && store.last_sender == 202 &&
             store.calls == 2);

  OOOS_CHECK(DispatchVfsObjectRequest(wire, length, 303, 404, MockHandle,
                                      &store, &second) ==
             VfsObjectDispatchStatus::kReplyOwnerMismatch);
  OOOS_CHECK(store.calls == 2);
  return 0;
}

int BackendCanRejectStaleToken() {
  MockStore store{};
  store.token = 10;
  VfsObjectRequest request{};
  request.version = kVfsObjectProtocolVersion;
  request.request_id = 9;
  request.operation = VfsObjectOperation::kOpen;
  request.reply_endpoint = 1;
  const uint8_t token_payload[] = {11, 0, 0, 0};
  request.payload_length = sizeof(uint32_t);
  request.payload = token_payload;
  uint8_t wire[kVfsObjectMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeVfsObjectRequest(request, wire, sizeof(wire), &length) ==
             VfsObjectProtocolStatus::kOk);
  VfsObjectReply reply{};
  OOOS_CHECK(DispatchVfsObjectRequest(wire, length, 17, 17, MockHandle,
                                      &store, &reply) ==
             VfsObjectDispatchStatus::kOk);
  OOOS_CHECK(reply.status == VfsObjectStatus::kStaleToken);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"vfs_object.request_reply_round_trip", RequestAndReplyRoundTrip},
      {"vfs_object.reject_malformed_frames", RejectMalformedFrames},
      {"vfs_object.accept_maximum_frame", AcceptMaximumBoundedFrames},
      {"vfs_object.dispatch_sender_and_request_ids",
       DispatcherScopesSenderAndRequestIds},
      {"vfs_object.backend_stale_token", BackendCanRejectStaleToken},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
