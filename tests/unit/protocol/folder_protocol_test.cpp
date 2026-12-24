#include <cstdint>

#include "ooos/folder_protocol.h"
#include "test_harness.h"

namespace {

using ooos::DecodeFolderReply;
using ooos::DecodeFolderRequest;
using ooos::EncodeFolderReply;
using ooos::EncodeFolderRequest;
using ooos::FolderProtocolStatus;
using ooos::FolderReplyMessage;
using ooos::FolderRequest;
using ooos::FolderRequestMessage;
using ooos::ServiceStatus;
using ooos::kFolderProtocolVersion;
using ooos::kMaximumFolderMountParameterBytes;
using ooos::kMaximumFolderMessageSize;
using ooos::kMaximumFolderName;
using ooos::kMaximumFolderPath;

int RequestRoundTrip() {
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request_id = 0x11223344;
  request.request = FolderRequest::kCreate;
  request.folder = 0x55667788;
  request.service = 0x99AABBCC;
  request.reply_endpoint = 0xDDEEFF00;
  request.name_length = 4;
  request.name[0] = 'd';
  request.name[1] = 'o';
  request.name[2] = 'c';
  request.name[3] = 's';

  uint8_t encoded[kMaximumFolderMessageSize] = {};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(length == 24);
  OOOS_CHECK(encoded[0] == kFolderProtocolVersion);
  OOOS_CHECK(encoded[1] == 0x44 && encoded[2] == 0x33 &&
             encoded[3] == 0x22 && encoded[4] == 0x11);
  OOOS_CHECK(encoded[5] == static_cast<uint8_t>(FolderRequest::kCreate));
  OOOS_CHECK(encoded[6] == 0x88 && encoded[7] == 0x77 &&
             encoded[8] == 0x66 && encoded[9] == 0x55);
  OOOS_CHECK(encoded[10] == 0xCC && encoded[11] == 0xBB &&
             encoded[12] == 0xAA && encoded[13] == 0x99);
  OOOS_CHECK(encoded[14] == 0x00 && encoded[15] == 0xFF &&
             encoded[16] == 0xEE && encoded[17] == 0xDD);
  OOOS_CHECK(encoded[18] == 4);
  OOOS_CHECK(encoded[20] == 'd' && encoded[23] == 's');

  FolderRequestMessage decoded{};
  OOOS_CHECK(DecodeFolderRequest(encoded, length, &decoded) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(decoded.version == kFolderProtocolVersion);
  OOOS_CHECK(decoded.request_id == request.request_id);
  OOOS_CHECK(decoded.request == FolderRequest::kCreate);
  OOOS_CHECK(decoded.folder == request.folder);
  OOOS_CHECK(decoded.service == request.service);
  OOOS_CHECK(decoded.reply_endpoint == request.reply_endpoint);
  OOOS_CHECK(decoded.name_length == 4);
  OOOS_CHECK(decoded.name[0] == 'd' && decoded.name[3] == 's' &&
             decoded.name[4] == '\0');

  // Lookup and mount use the same header layout.
  for (uint8_t opcode = static_cast<uint8_t>(FolderRequest::kLookup);
       opcode <= static_cast<uint8_t>(FolderRequest::kMount); ++opcode) {
    request.request = static_cast<FolderRequest>(opcode);
    request.name_length = request.request == FolderRequest::kMount ? 0 : 4;
    OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded),
                                   &length) == FolderProtocolStatus::kOk);
    OOOS_CHECK(DecodeFolderRequest(encoded, length, &decoded) ==
               FolderProtocolStatus::kOk);
    OOOS_CHECK(decoded.request == request.request);
    OOOS_CHECK(decoded.request_id == request.request_id);
  }

  // Maximum name length fills the message but stays valid.
  request.request = FolderRequest::kLookup;
  request.request_id = 7;
  request.name_length = kMaximumFolderName;
  for (uint32_t index = 0; index < kMaximumFolderName; ++index)
    request.name[index] = 'a';
  OOOS_CHECK(EncodeFolderRequest(request, encoded, kMaximumFolderMessageSize,
                                 &length) == FolderProtocolStatus::kOk);
  OOOS_CHECK(length == 20 + kMaximumFolderName);
  OOOS_CHECK(DecodeFolderRequest(encoded, length, &decoded) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(decoded.request_id == 7);
  OOOS_CHECK(decoded.name_length == kMaximumFolderName);
  OOOS_CHECK(decoded.name[kMaximumFolderName] == '\0');

  // Path lookup carries a longer path up to kMaximumFolderPath.
  request.request = FolderRequest::kLookupPath;
  request.request_id = 8;
  request.name_length = kMaximumFolderPath;
  for (uint32_t index = 0; index < kMaximumFolderPath; ++index)
    request.name[index] = 'p';
  OOOS_CHECK(EncodeFolderRequest(request, encoded, kMaximumFolderMessageSize,
                                 &length) == FolderProtocolStatus::kOk);
  OOOS_CHECK(length == 20 + kMaximumFolderPath);
  OOOS_CHECK(DecodeFolderRequest(encoded, length, &decoded) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(decoded.request == FolderRequest::kLookupPath);
  OOOS_CHECK(decoded.name_length == kMaximumFolderPath);
  OOOS_CHECK(decoded.name[kMaximumFolderPath] == '\0');

  request.request = FolderRequest::kMount;
  request.name_length = 0;
  request.service = 0x10203040;
  request.parameter_length = 4;
  request.parameters[0] = 0x11;
  request.parameters[1] = 0x22;
  request.parameters[2] = 0x33;
  request.parameters[3] = 0x44;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(DecodeFolderRequest(encoded, length, &decoded) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(decoded.request == FolderRequest::kMount &&
             decoded.service == request.service &&
             decoded.parameter_length == 4 &&
             decoded.parameters[0] == 0x11 && decoded.parameters[3] == 0x44);
  return 0;
}

int ReplyRoundTrip() {
  FolderReplyMessage reply{};
  reply.version = kFolderProtocolVersion;
  reply.request_id = 0x11223344;
  reply.status = ServiceStatus::kNotFound;
  reply.folder = 0x01020304;
  reply.service = 0x05060708;
  reply.endpoint = 0x090A0B0C;

  uint8_t encoded[kMaximumFolderMessageSize] = {};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFolderReply(reply, encoded, 18, &length) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(length == 18);
  OOOS_CHECK(encoded[0] == kFolderProtocolVersion);
  OOOS_CHECK(encoded[1] == 0x44 && encoded[2] == 0x33 &&
             encoded[3] == 0x22 && encoded[4] == 0x11);
  OOOS_CHECK(encoded[5] == static_cast<uint8_t>(ServiceStatus::kNotFound));
  OOOS_CHECK(encoded[6] == 0x04 && encoded[7] == 0x03 &&
             encoded[8] == 0x02 && encoded[9] == 0x01);
  OOOS_CHECK(encoded[10] == 0x08 && encoded[11] == 0x07 &&
             encoded[12] == 0x06 && encoded[13] == 0x05);
  OOOS_CHECK(encoded[14] == 0x0C && encoded[15] == 0x0B &&
             encoded[16] == 0x0A && encoded[17] == 0x09);

  FolderReplyMessage decoded{};
  OOOS_CHECK(DecodeFolderReply(encoded, 18, &decoded) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(decoded.version == kFolderProtocolVersion);
  OOOS_CHECK(decoded.request_id == reply.request_id);
  OOOS_CHECK(decoded.status == ServiceStatus::kNotFound);
  OOOS_CHECK(decoded.folder == reply.folder);
  OOOS_CHECK(decoded.service == reply.service);
  OOOS_CHECK(decoded.endpoint == reply.endpoint);

  // Every defined status encodes.
  for (uint8_t status = 0;
       status <= static_cast<uint8_t>(ServiceStatus::kInvalidMount); ++status) {
    reply.status = static_cast<ServiceStatus>(status);
    OOOS_CHECK(EncodeFolderReply(reply, encoded, sizeof(encoded), &length) ==
               FolderProtocolStatus::kOk);
    OOOS_CHECK(DecodeFolderReply(encoded, length, &decoded) ==
               FolderProtocolStatus::kOk);
    OOOS_CHECK(decoded.status == reply.status);
  }
  return 0;
}

int InvalidEncode() {
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request = FolderRequest::kCreate;
  request.name_length = 1;
  request.name[0] = 'a';
  uint8_t encoded[kMaximumFolderMessageSize] = {};
  uint32_t length = 0;

  OOOS_CHECK(EncodeFolderRequest(request, nullptr, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded),
                                 nullptr) ==
             FolderProtocolStatus::kInvalidRequest);
  request.version = 0;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  request.version = kFolderProtocolVersion + 1;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  request.version = kFolderProtocolVersion;
  request.name_length = 0;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  request.name_length = kMaximumFolderName + 1;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  request.name_length = 1;
  request.request = static_cast<FolderRequest>(0);
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  request.request = static_cast<FolderRequest>(5);
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  request.request = FolderRequest::kLookupPath;
  request.name_length = kMaximumFolderPath + 1;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  request.request = FolderRequest::kCreate;
  request.name_length = 1;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, 20, &length) ==
             FolderProtocolStatus::kBufferTooSmall);
  request.parameter_length = kMaximumFolderMountParameterBytes + 1;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);

  FolderReplyMessage reply{};
  reply.version = kFolderProtocolVersion;
  OOOS_CHECK(EncodeFolderReply(reply, nullptr, 18, &length) ==
             FolderProtocolStatus::kInvalidRequest);
  OOOS_CHECK(EncodeFolderReply(reply, encoded, 18, nullptr) ==
             FolderProtocolStatus::kInvalidRequest);
  reply.version = kFolderProtocolVersion + 1;
  OOOS_CHECK(EncodeFolderReply(reply, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  reply.version = kFolderProtocolVersion;
  reply.status = static_cast<ServiceStatus>(
      static_cast<uint8_t>(ServiceStatus::kInvalidMount) + 1);
  OOOS_CHECK(EncodeFolderReply(reply, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kInvalidRequest);
  reply.status = ServiceStatus::kOk;
  OOOS_CHECK(EncodeFolderReply(reply, encoded, 17, &length) ==
             FolderProtocolStatus::kBufferTooSmall);
  return 0;
}

int MalformedDecode() {
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request_id = 9;
  request.request = FolderRequest::kMount;
  request.folder = 1;
  request.service = 2;
  request.reply_endpoint = 3;
  request.name_length = 0;
  uint8_t encoded[kMaximumFolderMessageSize] = {};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFolderRequest(request, encoded, sizeof(encoded), &length) ==
             FolderProtocolStatus::kOk);

  FolderRequestMessage decoded{};
  OOOS_CHECK(DecodeFolderRequest(nullptr, length, &decoded) ==
             FolderProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFolderRequest(encoded, length, nullptr) ==
             FolderProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFolderRequest(encoded, 18, &decoded) ==
             FolderProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFolderRequest(encoded, kMaximumFolderMessageSize + 1,
                                 &decoded) ==
             FolderProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFolderRequest(encoded, length - 1, &decoded) ==
             FolderProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFolderRequest(encoded, length + 1, &decoded) ==
             FolderProtocolStatus::kMalformed);

  uint8_t bad[kMaximumFolderMessageSize] = {};
  for (uint32_t index = 0; index < length; ++index) bad[index] = encoded[index];
  bad[0] = 0;
  OOOS_CHECK(DecodeFolderRequest(bad, length, &decoded) ==
             FolderProtocolStatus::kMalformed);
  bad[0] = kFolderProtocolVersion + 1;
  OOOS_CHECK(DecodeFolderRequest(bad, length, &decoded) ==
             FolderProtocolStatus::kMalformed);
  bad[0] = kFolderProtocolVersion;
  bad[5] = 0;
  OOOS_CHECK(DecodeFolderRequest(bad, length, &decoded) ==
             FolderProtocolStatus::kMalformed);
  bad[5] = 5;
  OOOS_CHECK(DecodeFolderRequest(bad, length, &decoded) ==
             FolderProtocolStatus::kMalformed);
  bad[5] = static_cast<uint8_t>(FolderRequest::kCreate);
  bad[18] = 0;
  OOOS_CHECK(DecodeFolderRequest(bad, length, &decoded) ==
             FolderProtocolStatus::kMalformed);
  bad[18] = kMaximumFolderName + 1;
  OOOS_CHECK(DecodeFolderRequest(bad, length, &decoded) ==
             FolderProtocolStatus::kMalformed);
  bad[18] = 2;
  bad[19] = kMaximumFolderMountParameterBytes + 1;
  OOOS_CHECK(DecodeFolderRequest(bad, length, &decoded) ==
             FolderProtocolStatus::kMalformed);

  uint8_t reply_bytes[18] = {};
  reply_bytes[0] = kFolderProtocolVersion;
  FolderReplyMessage reply{};
  OOOS_CHECK(DecodeFolderReply(nullptr, 18, &reply) ==
             FolderProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFolderReply(reply_bytes, 18, nullptr) ==
             FolderProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFolderReply(reply_bytes, 17, &reply) ==
             FolderProtocolStatus::kMalformed);
  OOOS_CHECK(DecodeFolderReply(reply_bytes, 19, &reply) ==
             FolderProtocolStatus::kMalformed);
  reply_bytes[0] = kFolderProtocolVersion + 1;
  OOOS_CHECK(DecodeFolderReply(reply_bytes, 18, &reply) ==
             FolderProtocolStatus::kMalformed);
  reply_bytes[0] = kFolderProtocolVersion;
  reply_bytes[5] = static_cast<uint8_t>(ServiceStatus::kInvalidMount) + 1;
  OOOS_CHECK(DecodeFolderReply(reply_bytes, 18, &reply) ==
             FolderProtocolStatus::kMalformed);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"folder_protocol.request_round_trip", RequestRoundTrip},
      {"folder_protocol.reply_round_trip", ReplyRoundTrip},
      {"folder_protocol.invalid_encode", InvalidEncode},
      {"folder_protocol.malformed_decode", MalformedDecode},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
