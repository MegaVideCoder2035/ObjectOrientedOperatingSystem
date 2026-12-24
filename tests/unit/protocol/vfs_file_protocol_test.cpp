#include <cstdint>

#include "ooos/vfs_file_protocol.h"
#include "test_harness.h"

namespace {

using ooos::module::DecodeVfsFileReply;
using ooos::module::DecodeVfsFileRequest;
using ooos::module::EncodeVfsFileReply;
using ooos::module::EncodeVfsFileRequest;
using ooos::module::FilesystemStatus;
using ooos::module::VfsFileOperation;
using ooos::module::VfsFileProtocolStatus;
using ooos::module::VfsFileReply;
using ooos::module::VfsFileRequest;
using ooos::module::kVfsFileMaximumMessageBytes;
using ooos::module::kVfsFileProtocolVersion;

int ReadRequestRoundTrip() {
  VfsFileRequest request{};
  request.version = kVfsFileProtocolVersion;
  request.request_id = 0x10203040;
  request.operation = VfsFileOperation::kRead;
  request.reply_endpoint = 7;
  request.path_length = 9;
  const char path[] = "/erofs/etc";
  request.path_length = sizeof(path) - 1;
  for (uint32_t index = 0; index < request.path_length; ++index)
    request.path[index] = path[index];
  request.name_length = 9;
  const char name[] = "boot.conf";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = name[index];
  request.offset = 4;
  request.maximum_result_length = 45;
  uint8_t wire[kVfsFileMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeVfsFileRequest(request, wire, sizeof(wire), &length) ==
             VfsFileProtocolStatus::kOk);
  VfsFileRequest decoded{};
  OOOS_CHECK(DecodeVfsFileRequest(wire, length, &decoded) ==
             VfsFileProtocolStatus::kOk);
  OOOS_CHECK(decoded.request_id == request.request_id &&
             decoded.reply_endpoint == 7 && decoded.path_length == 10 &&
             decoded.path[10] == '\0' && decoded.name_length == 9 &&
             decoded.name[8] == 'f' && decoded.offset == 4 &&
             decoded.maximum_result_length == 45);
  return 0;
}

int ReadReplyRoundTrip() {
  VfsFileReply reply{};
  reply.version = kVfsFileProtocolVersion;
  reply.request_id = 8;
  reply.status = FilesystemStatus::kOk;
  reply.total_length = 10;
  reply.data_length = 3;
  reply.data[0] = 's';
  reply.data[1] = 'i';
  reply.data[2] = 'o';
  uint8_t wire[kVfsFileMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeVfsFileReply(reply, wire, sizeof(wire), &length) ==
             VfsFileProtocolStatus::kOk);
  VfsFileReply decoded{};
  OOOS_CHECK(DecodeVfsFileReply(wire, length, &decoded) ==
             VfsFileProtocolStatus::kOk);
  OOOS_CHECK(decoded.request_id == 8 && decoded.total_length == 10 &&
             decoded.data_length == 3 && decoded.data[2] == 'o');
  return 0;
}

int RejectMalformedAndInvalidFields() {
  VfsFileRequest request{};
  request.version = kVfsFileProtocolVersion;
  request.operation = VfsFileOperation::kRead;
  request.reply_endpoint = 1;
  request.path_length = 1;
  request.path[0] = '/';
  request.name_length = 1;
  request.name[0] = 'x';
  request.maximum_result_length = 1;
  uint8_t wire[kVfsFileMaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeVfsFileRequest(request, wire, sizeof(wire), &length) ==
             VfsFileProtocolStatus::kOk);
  VfsFileRequest decoded{};
  OOOS_CHECK(DecodeVfsFileRequest(wire, length - 1, &decoded) ==
             VfsFileProtocolStatus::kMalformed);
  request.name[0] = '.';
  request.name_length = 2;
  request.name[1] = '.';
  OOOS_CHECK(EncodeVfsFileRequest(request, wire, sizeof(wire), &length) ==
             VfsFileProtocolStatus::kInvalidRequest);
  request.name[0] = 'x';
  request.name_length = 1;
  request.maximum_result_length = 46;
  OOOS_CHECK(EncodeVfsFileRequest(request, wire, sizeof(wire), &length) ==
             VfsFileProtocolStatus::kInvalidRequest);
  VfsFileReply reply{};
  reply.version = kVfsFileProtocolVersion;
  reply.status = FilesystemStatus::kOk;
  reply.data_length = 46;
  OOOS_CHECK(EncodeVfsFileReply(reply, wire, sizeof(wire), &length) ==
             VfsFileProtocolStatus::kInvalidRequest);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"vfs_file_protocol.read_request_round_trip", ReadRequestRoundTrip},
      {"vfs_file_protocol.read_reply_round_trip", ReadReplyRoundTrip},
      {"vfs_file_protocol.reject_invalid_fields", RejectMalformedAndInvalidFields},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
