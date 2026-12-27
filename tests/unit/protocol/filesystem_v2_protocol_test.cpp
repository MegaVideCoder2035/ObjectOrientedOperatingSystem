#include <cstdint>

#include "ooos/filesystem_v2_protocol.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

using namespace ooos::module;

int CreateAllowsZeroParentRevision() {
  uint8_t payload[] = {5, 'p', 'r', 'o', 'o', 'f'};
  FilesystemV2Request request{};
  request.request_id = 9;
  request.operation = FilesystemV2Operation::kCreateFile;
  request.mount_instance = 3;
  request.reply_endpoint = 7;
  request.parent_id = 1;
  request.payload = payload;
  request.payload_length = sizeof(payload);

  uint8_t wire[kFilesystemV2MaximumMessageBytes]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeFilesystemV2Request(request, wire, sizeof(wire), &length) ==
             FilesystemV2CodecStatus::kOk);
  FilesystemV2Request decoded{};
  OOOS_CHECK(DecodeFilesystemV2Request(wire, length, &decoded) ==
             FilesystemV2CodecStatus::kOk);
  OOOS_CHECK(decoded.operation == FilesystemV2Operation::kCreateFile &&
             decoded.parent_id == 1 && decoded.expected_revision == 0);
  OOOS_CHECK(ValidateFilesystemV2Request(decoded) ==
             FilesystemV2CodecStatus::kOk);

  request.operation = FilesystemV2Operation::kCreateDirectory;
  OOOS_CHECK(EncodeFilesystemV2Request(request, wire, sizeof(wire), &length) ==
             FilesystemV2CodecStatus::kOk);
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  return 0;
}

int CreateStillAcceptsExpectedParentRevision() {
  uint8_t payload[1 + 5] = {5, 'p', 'r', 'o', 'o', 'f'};
  FilesystemV2Request request{};
  request.operation = FilesystemV2Operation::kCreateFile;
  request.mount_instance = 1;
  request.reply_endpoint = 1;
  request.parent_id = 1;
  request.expected_revision = 1;
  request.payload = payload;
  request.payload_length = sizeof(payload);
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.transaction_id = 4;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kInvalidFrame);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"filesystem_v2.create_allows_zero_parent_revision",
       CreateAllowsZeroParentRevision},
      {"filesystem_v2.create_accepts_parent_revision",
       CreateStillAcceptsExpectedParentRevision},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
