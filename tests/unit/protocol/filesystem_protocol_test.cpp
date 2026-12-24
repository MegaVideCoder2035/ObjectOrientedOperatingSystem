#include <cstdint>

#include "ooos/filesystem_protocol.h"
#include "test_harness.h"

namespace {

using ooos::module::DecodeFilesystemReply;
using ooos::module::DecodeFilesystemRequest;
using ooos::module::EncodeFilesystemReply;
using ooos::module::EncodeFilesystemRequest;
using ooos::module::FilesystemEntryType;
using ooos::module::FilesystemOperation;
using ooos::module::FilesystemProtocolStatus;
using ooos::module::FilesystemReply;
using ooos::module::FilesystemRequest;
using ooos::module::FilesystemStatus;
using ooos::module::kFilesystemMaximumMessageBytes;
using ooos::module::kFilesystemProtocolVersion;

int MountAndEnumerateRoundTrip() {
  FilesystemRequest request{};
  request.version = kFilesystemProtocolVersion;
  request.request_id = 0x10203040;
  request.operation = FilesystemOperation::kMount;
  request.mount_instance = 7;
  request.reply_endpoint = 3;
  request.parameter_length = 3;
  request.parameters[0] = 0xAA;
  request.parameters[1] = 0xBB;
  request.parameters[2] = 0xCC;
  uint8_t encoded[kFilesystemMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) == FilesystemProtocolStatus::kOk);
  FilesystemRequest decoded{};
  OOOS_CHECK(DecodeFilesystemRequest(encoded, length, &decoded) ==
             FilesystemProtocolStatus::kOk);
  OOOS_CHECK(decoded.operation == FilesystemOperation::kMount &&
             decoded.mount_instance == 7 && decoded.reply_endpoint == 3 &&
             decoded.parameter_length == 3 &&
             decoded.parameters[0] == 0xAA && decoded.parameters[2] == 0xCC);

  request = FilesystemRequest{};
  request.version = kFilesystemProtocolVersion;
  request.request_id = 0x10203041;
  request.operation = FilesystemOperation::kEnumerate;
  request.mount_instance = 7;
  request.reply_endpoint = 3;
  request.offset = 3;
  request.path_length = 3;
  request.path[0] = 'e';
  request.path[1] = 't';
  request.path[2] = 'c';
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) == FilesystemProtocolStatus::kOk);
  OOOS_CHECK(DecodeFilesystemRequest(encoded, length, &decoded) ==
             FilesystemProtocolStatus::kOk);
  OOOS_CHECK(decoded.operation == FilesystemOperation::kEnumerate &&
             decoded.offset == 3 && decoded.path_length == 3 &&
             decoded.path[3] == '\0');
  return 0;
}

int FileReadWriteRoundTrip() {
  FilesystemRequest request{};
  request.version = kFilesystemProtocolVersion;
  request.request_id = 8;
  request.operation = FilesystemOperation::kWrite;
  request.mount_instance = 1;
  request.reply_endpoint = 2;
  request.object = 9;
  request.offset = 12;
  request.data_length = 3;
  request.data[0] = 'a';
  request.data[1] = 'b';
  request.data[2] = 'c';
  uint8_t encoded[kFilesystemMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) == FilesystemProtocolStatus::kOk);
  FilesystemRequest decoded{};
  OOOS_CHECK(DecodeFilesystemRequest(encoded, length, &decoded) ==
             FilesystemProtocolStatus::kOk);
  OOOS_CHECK(decoded.object == 9 && decoded.offset == 12 &&
             decoded.data_length == 3 && decoded.data[2] == 'c');

  request.operation = FilesystemOperation::kRead;
  request.data_length = 0;
  request.maximum_result_length = 45;
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) == FilesystemProtocolStatus::kOk);
  OOOS_CHECK(DecodeFilesystemRequest(encoded, length, &decoded) ==
             FilesystemProtocolStatus::kOk);
  OOOS_CHECK(decoded.operation == FilesystemOperation::kRead &&
             decoded.maximum_result_length == 45);
  return 0;
}

int ReplyRoundTripAndEnd() {
  FilesystemReply reply{};
  reply.version = kFilesystemProtocolVersion;
  reply.request_id = 22;
  reply.status = FilesystemStatus::kOk;
  reply.object = 5;
  reply.total_length = 81;
  reply.cursor = 4;
  reply.entry_type = FilesystemEntryType::kFile;
  reply.name_length = 9;
  const char name[] = "boot.conf";
  for (uint32_t index = 0; index < reply.name_length; ++index)
    reply.name[index] = name[index];
  uint8_t encoded[kFilesystemMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFilesystemReply(reply, encoded, sizeof(encoded), &length) ==
             FilesystemProtocolStatus::kOk);
  FilesystemReply decoded{};
  OOOS_CHECK(DecodeFilesystemReply(encoded, length, &decoded) ==
             FilesystemProtocolStatus::kOk);
  OOOS_CHECK(decoded.object == 5 && decoded.total_length == 81 &&
             decoded.cursor == 4 && decoded.entry_type ==
                 FilesystemEntryType::kFile &&
             decoded.name_length == reply.name_length &&
             decoded.name[8] == 'f');

  reply = FilesystemReply{};
  reply.version = kFilesystemProtocolVersion;
  reply.request_id = 23;
  reply.status = FilesystemStatus::kEnd;
  OOOS_CHECK(EncodeFilesystemReply(reply, encoded, sizeof(encoded), &length) ==
             FilesystemProtocolStatus::kOk);
  OOOS_CHECK(DecodeFilesystemReply(encoded, length, &decoded) ==
             FilesystemProtocolStatus::kOk);
  OOOS_CHECK(decoded.status == FilesystemStatus::kEnd);
  return 0;
}

int RejectMalformedAndInvalidRequests() {
  FilesystemRequest request{};
  request.version = kFilesystemProtocolVersion;
  request.operation = FilesystemOperation::kMount;
  request.mount_instance = 1;
  request.reply_endpoint = 1;
  uint8_t encoded[kFilesystemMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) == FilesystemProtocolStatus::kOk);
  FilesystemRequest decoded{};
  OOOS_CHECK(DecodeFilesystemRequest(encoded, length - 1, &decoded) ==
             FilesystemProtocolStatus::kMalformed);
  encoded[0]++;
  OOOS_CHECK(DecodeFilesystemRequest(encoded, length, &decoded) ==
             FilesystemProtocolStatus::kMalformed);
  request.version = kFilesystemProtocolVersion;
  request.operation = static_cast<FilesystemOperation>(0);
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) ==
             FilesystemProtocolStatus::kInvalidRequest);
  request.operation = FilesystemOperation::kRead;
  request.object = 1;
  request.maximum_result_length = 46;
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) ==
             FilesystemProtocolStatus::kInvalidRequest);

  request.operation = FilesystemOperation::kLookup;
  request.object = 0;
  request.maximum_result_length = 0;
  request.name_length = 2;
  request.name[0] = '.';
  request.name[1] = '.';
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) ==
             FilesystemProtocolStatus::kInvalidRequest);
  request.name_length = 3;
  request.name[0] = 'a';
  request.name[1] = '/';
  request.name[2] = 'b';
  OOOS_CHECK(EncodeFilesystemRequest(request, encoded, sizeof(encoded),
                                     &length) ==
             FilesystemProtocolStatus::kInvalidRequest);

  FilesystemReply reply{};
  reply.version = kFilesystemProtocolVersion;
  reply.status = FilesystemStatus::kOk;
  reply.entry_type = FilesystemEntryType::kDirectory;
  OOOS_CHECK(EncodeFilesystemReply(reply, encoded, sizeof(encoded), &length) ==
             FilesystemProtocolStatus::kInvalidRequest);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"filesystem_protocol.mount_and_enumerate_round_trip",
       MountAndEnumerateRoundTrip},
      {"filesystem_protocol.file_read_write_round_trip",
       FileReadWriteRoundTrip},
      {"filesystem_protocol.reply_round_trip_and_end", ReplyRoundTripAndEnd},
      {"filesystem_protocol.reject_invalid_requests",
       RejectMalformedAndInvalidRequests},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
