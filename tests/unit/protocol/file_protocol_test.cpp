#include <cstdint>

#include "ooos/file_protocol.h"
#include "test_harness.h"

namespace {

using ooos::DecodeFileReply;
using ooos::DecodeFileRequest;
using ooos::EncodeFileReply;
using ooos::EncodeFileRequest;
using ooos::FileProtocolStatus;
using ooos::FileReplyMessage;
using ooos::FileRequest;
using ooos::FileRequestMessage;
using ooos::FileStatus;
using ooos::kFileProtocolVersion;
using ooos::kMaximumFileMessageSize;
using ooos::kMaximumFileProtocolPayload;

int RequestRoundTrip() {
  FileRequestMessage request{};
  request.version = kFileProtocolVersion;
  request.request_id = 0x11223344;
  request.request = FileRequest::kWrite;
  request.object = 0x55667788;
  request.reply_endpoint = 0x99AABBCC;
  request.payload_length = 3;
  request.payload[0] = 'a';
  request.payload[1] = 0x00;
  request.payload[2] = 0xFF;

  uint8_t encoded[kMaximumFileMessageSize] = {};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(length == 18);
  OOOS_CHECK(encoded[0] == kFileProtocolVersion);
  OOOS_CHECK(encoded[1] == 0x44 && encoded[2] == 0x33 &&
             encoded[3] == 0x22 && encoded[4] == 0x11);
  OOOS_CHECK(encoded[5] == static_cast<uint8_t>(FileRequest::kWrite));
  OOOS_CHECK(encoded[6] == 0x88 && encoded[7] == 0x77 &&
             encoded[8] == 0x66 && encoded[9] == 0x55);
  OOOS_CHECK(encoded[10] == 0xCC && encoded[11] == 0xBB &&
             encoded[12] == 0xAA && encoded[13] == 0x99);
  OOOS_CHECK(encoded[14] == 3);
  OOOS_CHECK(encoded[15] == 'a' && encoded[16] == 0x00 &&
             encoded[17] == 0xFF);

  FileRequestMessage decoded{};
  OOOS_CHECK(DecodeFileRequest(encoded, length, &decoded) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(decoded.version == kFileProtocolVersion);
  OOOS_CHECK(decoded.request_id == request.request_id);
  OOOS_CHECK(decoded.request == FileRequest::kWrite);
  OOOS_CHECK(decoded.object == request.object);
  OOOS_CHECK(decoded.reply_endpoint == request.reply_endpoint);
  OOOS_CHECK(decoded.payload_length == 3);
  OOOS_CHECK(decoded.payload[0] == 'a' && decoded.payload[1] == 0x00 &&
             decoded.payload[2] == 0xFF);

  // Every opcode round trips with an empty payload.
  request.payload_length = 0;
  for (uint8_t opcode = static_cast<uint8_t>(FileRequest::kCreate);
       opcode <= static_cast<uint8_t>(FileRequest::kWrite); ++opcode) {
    request.request = static_cast<FileRequest>(opcode);
    OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), &length) ==
               FileProtocolStatus::kOk);
    OOOS_CHECK(length == 15);
    OOOS_CHECK(DecodeFileRequest(encoded, length, &decoded) ==
               FileProtocolStatus::kOk);
    OOOS_CHECK(decoded.request == request.request);
    OOOS_CHECK(decoded.request_id == request.request_id);
  }

  // Maximum payload length fits the message limit.
  request.request = FileRequest::kRead;
  request.request_id = 5;
  request.payload_length = kMaximumFileProtocolPayload;
  for (uint32_t index = 0; index < kMaximumFileProtocolPayload; ++index)
    request.payload[index] = static_cast<uint8_t>(index);
  OOOS_CHECK(EncodeFileRequest(request, encoded, kMaximumFileMessageSize,
                               &length) == FileProtocolStatus::kOk);
  OOOS_CHECK(length == 15 + kMaximumFileProtocolPayload);
  OOOS_CHECK(DecodeFileRequest(encoded, length, &decoded) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(decoded.request_id == 5);
  OOOS_CHECK(decoded.payload_length == kMaximumFileProtocolPayload);
  OOOS_CHECK(decoded.payload[kMaximumFileProtocolPayload - 1] ==
             static_cast<uint8_t>(kMaximumFileProtocolPayload - 1));
  return 0;
}

int ReplyRoundTrip() {
  FileReplyMessage reply{};
  reply.version = kFileProtocolVersion;
  reply.request_id = 0x11223344;
  reply.status = FileStatus::kOk;
  reply.file = 0x55667788;
  reply.content_length = 2;
  reply.content[0] = 'o';
  reply.content[1] = 'k';

  uint8_t encoded[kMaximumFileMessageSize] = {};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFileReply(reply, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(length == 13);
  OOOS_CHECK(encoded[0] == kFileProtocolVersion);
  OOOS_CHECK(encoded[1] == 0x44 && encoded[2] == 0x33 &&
             encoded[3] == 0x22 && encoded[4] == 0x11);
  OOOS_CHECK(encoded[5] == static_cast<uint8_t>(FileStatus::kOk));
  OOOS_CHECK(encoded[6] == 0x88 && encoded[7] == 0x77 &&
             encoded[8] == 0x66 && encoded[9] == 0x55);
  OOOS_CHECK(encoded[10] == 2);
  OOOS_CHECK(encoded[11] == 'o' && encoded[12] == 'k');

  FileReplyMessage decoded{};
  OOOS_CHECK(DecodeFileReply(encoded, length, &decoded) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(decoded.version == kFileProtocolVersion);
  OOOS_CHECK(decoded.request_id == reply.request_id);
  OOOS_CHECK(decoded.status == FileStatus::kOk);
  OOOS_CHECK(decoded.file == reply.file);
  OOOS_CHECK(decoded.content_length == 2);
  OOOS_CHECK(decoded.content[0] == 'o' && decoded.content[1] == 'k');

  // Every defined status encodes.
  for (uint8_t status = 0;
       status <= static_cast<uint8_t>(FileStatus::kInvalidContent); ++status) {
    reply.status = static_cast<FileStatus>(status);
    reply.content_length = 0;
    OOOS_CHECK(EncodeFileReply(reply, encoded, sizeof(encoded), &length) ==
               FileProtocolStatus::kOk);
    OOOS_CHECK(length == 11);
    OOOS_CHECK(DecodeFileReply(encoded, length, &decoded) ==
               FileProtocolStatus::kOk);
    OOOS_CHECK(decoded.status == reply.status);
  }

  // Maximum content length fits the message limit.
  reply.status = FileStatus::kOk;
  reply.content_length = kMaximumFileProtocolPayload;
  for (uint32_t index = 0; index < kMaximumFileProtocolPayload; ++index)
    reply.content[index] = static_cast<uint8_t>(0x80 + index);
  OOOS_CHECK(EncodeFileReply(reply, encoded, kMaximumFileMessageSize,
                             &length) == FileProtocolStatus::kOk);
  OOOS_CHECK(length == 11 + kMaximumFileProtocolPayload);
  OOOS_CHECK(DecodeFileReply(encoded, length, &decoded) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(decoded.content_length == kMaximumFileProtocolPayload);
  OOOS_CHECK(decoded.content[kMaximumFileProtocolPayload - 1] ==
             static_cast<uint8_t>(0x80 + kMaximumFileProtocolPayload - 1));
  return 0;
}

int InvalidEncode() {
  FileRequestMessage request{};
  request.version = kFileProtocolVersion;
  request.request = FileRequest::kCreate;
  uint8_t encoded[kMaximumFileMessageSize] = {};
  uint32_t length = 0;

  OOOS_CHECK(EncodeFileRequest(request, nullptr, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), nullptr) ==
             FileProtocolStatus::kInvalidRequest);
  request.version = 0;
  OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  request.version = kFileProtocolVersion + 1;
  OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  request.version = kFileProtocolVersion;
  request.request = static_cast<FileRequest>(0);
  OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  request.request = static_cast<FileRequest>(5);
  OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  request.request = FileRequest::kCreate;
  request.payload_length = kMaximumFileProtocolPayload + 1;
  OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  request.payload_length = 0;
  OOOS_CHECK(EncodeFileRequest(request, encoded, 14, &length) ==
             FileProtocolStatus::kBufferTooSmall);

  FileReplyMessage reply{};
  reply.version = kFileProtocolVersion;
  OOOS_CHECK(EncodeFileReply(reply, nullptr, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  OOOS_CHECK(EncodeFileReply(reply, encoded, sizeof(encoded), nullptr) ==
             FileProtocolStatus::kInvalidRequest);
  reply.version = kFileProtocolVersion + 1;
  OOOS_CHECK(EncodeFileReply(reply, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  reply.version = kFileProtocolVersion;
  reply.status = static_cast<FileStatus>(
      static_cast<uint8_t>(FileStatus::kInvalidContent) + 1);
  OOOS_CHECK(EncodeFileReply(reply, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  reply.status = FileStatus::kOk;
  reply.content_length = kMaximumFileProtocolPayload + 1;
  OOOS_CHECK(EncodeFileReply(reply, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kInvalidRequest);
  reply.content_length = 0;
  OOOS_CHECK(EncodeFileReply(reply, encoded, 10, &length) ==
             FileProtocolStatus::kBufferTooSmall);
  return 0;
}

int MalformedDecode() {
  FileRequestMessage request{};
  request.version = kFileProtocolVersion;
  request.request_id = 8;
  request.request = FileRequest::kLookup;
  request.object = 7;
  request.reply_endpoint = 8;
  request.payload_length = 2;
  request.payload[0] = 'h';
  request.payload[1] = 'i';
  uint8_t encoded[kMaximumFileMessageSize] = {};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFileRequest(request, encoded, sizeof(encoded), &length) ==
             FileProtocolStatus::kOk);

  FileRequestMessage decoded{};
  OOOS_CHECK(DecodeFileRequest(nullptr, length, &decoded) ==
             FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileRequest(encoded, length, nullptr) ==
             FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileRequest(encoded, 14, &decoded) ==
             FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileRequest(encoded, kMaximumFileMessageSize + 1,
                               &decoded) == FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileRequest(encoded, length - 1, &decoded) ==
             FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileRequest(encoded, length + 1, &decoded) ==
             FileProtocolStatus::kMalformed);

  uint8_t bad[kMaximumFileMessageSize] = {};
  for (uint32_t index = 0; index < length; ++index) bad[index] = encoded[index];
  bad[0] = 0;
  OOOS_CHECK(DecodeFileRequest(bad, length, &decoded) ==
             FileProtocolStatus::kMalformed);
  bad[0] = kFileProtocolVersion + 1;
  OOOS_CHECK(DecodeFileRequest(bad, length, &decoded) ==
             FileProtocolStatus::kMalformed);
  bad[0] = kFileProtocolVersion;
  bad[5] = 0;
  OOOS_CHECK(DecodeFileRequest(bad, length, &decoded) ==
             FileProtocolStatus::kMalformed);
  bad[5] = 5;
  OOOS_CHECK(DecodeFileRequest(bad, length, &decoded) ==
             FileProtocolStatus::kMalformed);
  bad[5] = static_cast<uint8_t>(FileRequest::kCreate);
  bad[14] = static_cast<uint8_t>(kMaximumFileProtocolPayload + 1);
  OOOS_CHECK(DecodeFileRequest(bad, length, &decoded) ==
             FileProtocolStatus::kMalformed);

  uint8_t reply_bytes[kMaximumFileMessageSize] = {};
  reply_bytes[0] = kFileProtocolVersion;
  FileReplyMessage reply{};
  OOOS_CHECK(DecodeFileReply(nullptr, 11, &reply) ==
             FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileReply(reply_bytes, 11, nullptr) ==
             FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileReply(reply_bytes, 10, &reply) ==
             FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileReply(reply_bytes, kMaximumFileMessageSize + 1,
                             &reply) == FileProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFileReply(reply_bytes, 12, &reply) ==
             FileProtocolStatus::kMalformed);
  reply_bytes[10] = static_cast<uint8_t>(kMaximumFileProtocolPayload + 1);
  OOOS_CHECK(DecodeFileReply(reply_bytes, 11, &reply) ==
             FileProtocolStatus::kMalformed);
  reply_bytes[10] = 0;
  reply_bytes[0] = kFileProtocolVersion + 1;
  OOOS_CHECK(DecodeFileReply(reply_bytes, 11, &reply) ==
             FileProtocolStatus::kMalformed);
  reply_bytes[0] = kFileProtocolVersion;
  reply_bytes[5] = static_cast<uint8_t>(FileStatus::kInvalidContent) + 1;
  OOOS_CHECK(DecodeFileReply(reply_bytes, 11, &reply) ==
             FileProtocolStatus::kMalformed);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"file_protocol.request_round_trip", RequestRoundTrip},
      {"file_protocol.reply_round_trip", ReplyRoundTrip},
      {"file_protocol.invalid_encode", InvalidEncode},
      {"file_protocol.malformed_decode", MalformedDecode},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
