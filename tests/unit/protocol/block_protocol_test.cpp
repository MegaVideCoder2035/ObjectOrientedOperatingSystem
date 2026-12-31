#include <cstdint>

#include "ooos/block_protocol.h"
#include "test_harness.h"

namespace {

using ooos::module::BlockOperation;
using ooos::module::BlockProtocolStatus;
using ooos::module::BlockReply;
using ooos::module::BlockRequest;
using ooos::module::BlockStatus;
using ooos::module::DecodeBlockReply;
using ooos::module::DecodeBlockRequest;
using ooos::module::EncodeBlockReply;
using ooos::module::EncodeBlockRequest;
using ooos::module::kBlockMaximumMessageBytes;
using ooos::module::kBlockProtocolVersion;

int GeometryAndReadRoundTrip() {
  BlockRequest request{};
  request.version = kBlockProtocolVersion;
  request.request_id = 0x10203040;
  request.operation = BlockOperation::kRead;
  request.reply_endpoint = 9;
  request.first_block = 0x102030405ULL;
  request.block_count = 2;
  uint8_t wire[kBlockMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeBlockRequest(request, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kOk);
  BlockRequest decoded{};
  OOOS_CHECK(DecodeBlockRequest(wire, length, &decoded) ==
             BlockProtocolStatus::kOk);
  OOOS_CHECK(decoded.request_id == request.request_id &&
             decoded.first_block == request.first_block &&
             decoded.block_count == 2 && decoded.reply_endpoint == 9);

  request = BlockRequest{};
  request.version = kBlockProtocolVersion;
  request.request_id = 4;
  request.operation = BlockOperation::kGeometry;
  request.reply_endpoint = 9;
  OOOS_CHECK(EncodeBlockRequest(request, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kOk);
  OOOS_CHECK(DecodeBlockRequest(wire, length, &decoded) ==
             BlockProtocolStatus::kOk);
  OOOS_CHECK(decoded.operation == BlockOperation::kGeometry);
  return 0;
}

int WriteAndReplyRoundTrip() {
  BlockRequest request{};
  request.version = kBlockProtocolVersion;
  request.request_id = 8;
  request.operation = BlockOperation::kWrite;
  request.reply_endpoint = 3;
  request.first_block = 2;
  request.block_count = 1;
  request.data_length = 4;
  request.data[0] = 'd'; request.data[1] = 'a';
  request.data[2] = 't'; request.data[3] = 'a';
  uint8_t wire[kBlockMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeBlockRequest(request, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kOk);
  BlockRequest decoded_request{};
  OOOS_CHECK(DecodeBlockRequest(wire, length, &decoded_request) ==
             BlockProtocolStatus::kOk);
  OOOS_CHECK(decoded_request.data_length == 4 && decoded_request.data[3] == 'a');

  BlockReply reply{};
  reply.version = kBlockProtocolVersion;
  reply.request_id = 8;
  reply.status = BlockStatus::kOk;
  reply.block_size = 512;
  reply.total_blocks = 64;
  reply.transferred_bytes = 4;
  reply.data[0] = 1; reply.data[3] = 4;
  OOOS_CHECK(EncodeBlockReply(reply, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kOk);
  BlockReply decoded_reply{};
  OOOS_CHECK(DecodeBlockReply(wire, length, &decoded_reply) ==
             BlockProtocolStatus::kOk);
  OOOS_CHECK(decoded_reply.block_size == 512 && decoded_reply.total_blocks == 64 &&
             decoded_reply.transferred_bytes == 4 && decoded_reply.data[3] == 4);
  reply = BlockReply{};
  reply.version = kBlockProtocolVersion;
  reply.request_id = 9;
  reply.status = BlockStatus::kPermissionDenied;
  OOOS_CHECK(EncodeBlockReply(reply, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kOk);
  OOOS_CHECK(DecodeBlockReply(wire, length, &decoded_reply) ==
             BlockProtocolStatus::kOk);
  OOOS_CHECK(decoded_reply.request_id == 9 &&
             decoded_reply.status == BlockStatus::kPermissionDenied &&
             decoded_reply.transferred_bytes == 0);
  return 0;
}

int RejectInvalidAndMalformed() {
  BlockRequest request{};
  request.version = kBlockProtocolVersion;
  request.operation = BlockOperation::kRead;
  request.reply_endpoint = 1;
  request.block_count = 9;
  uint8_t wire[kBlockMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeBlockRequest(request, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kInvalidRequest);
  request.block_count = 1;
  request.data_length = 1;
  OOOS_CHECK(EncodeBlockRequest(request, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kInvalidRequest);
  request.operation = BlockOperation::kWrite;
  request.data_length = 0;
  OOOS_CHECK(EncodeBlockRequest(request, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kInvalidRequest);
  request.operation = BlockOperation::kGeometry;
  request.block_count = 0;
  OOOS_CHECK(EncodeBlockRequest(request, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kOk);
  BlockRequest decoded{};
  OOOS_CHECK(DecodeBlockRequest(wire, length - 1, &decoded) ==
             BlockProtocolStatus::kMalformed);
  BlockReply reply{};
  reply.version = kBlockProtocolVersion;
  reply.status = static_cast<BlockStatus>(9);
  OOOS_CHECK(EncodeBlockReply(reply, wire, sizeof(wire), &length) ==
             BlockProtocolStatus::kInvalidRequest);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"block_protocol.geometry_and_read_round_trip", GeometryAndReadRoundTrip},
      {"block_protocol.write_and_reply_round_trip", WriteAndReplyRoundTrip},
      {"block_protocol.reject_invalid_and_malformed", RejectInvalidAndMalformed},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
