#include <cstdint>

#include "ooos/filesystem_v2_protocol.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

using namespace ooos::module;

int CreateAllowsZeroParentRevision() {
  uint8_t payload[18]{};
  uint16_t payload_length = 0;
  constexpr uint8_t name[] = {'p', 'r', 'o', 'o', 'f'};
  OOOS_CHECK(EncodeFilesystemV2CreateObjectPayload(
                 name, sizeof(name), 73, payload, sizeof(payload),
                 &payload_length) == FilesystemV2CodecStatus::kOk);
  FilesystemV2Request request{};
  request.request_id = 9;
  request.operation = FilesystemV2Operation::kCreateFile;
  request.mount_instance = 3;
  request.reply_endpoint = 7;
  request.parent_id = 1;
  request.payload = payload;
  request.payload_length = payload_length;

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
  FilesystemV2CreateObjectRequest create{};
  OOOS_CHECK(DecodeFilesystemV2CreateObjectPayload(
                 payload, payload_length, &create) ==
             FilesystemV2CodecStatus::kOk);
  OOOS_CHECK(create.owner_user_id == 73 && create.name_length == sizeof(name));
  return 0;
}

int CreateStillAcceptsExpectedParentRevision() {
  uint8_t payload[18]{};
  uint16_t payload_length = 0;
  constexpr uint8_t name[] = {'p', 'r', 'o', 'o', 'f'};
  OOOS_CHECK(EncodeFilesystemV2CreateObjectPayload(
                 name, sizeof(name), 1, payload, sizeof(payload),
                 &payload_length) == FilesystemV2CodecStatus::kOk);
  FilesystemV2Request request{};
  request.operation = FilesystemV2Operation::kCreateFile;
  request.mount_instance = 1;
  request.reply_endpoint = 1;
  request.parent_id = 1;
  request.expected_revision = 1;
  request.payload = payload;
  request.payload_length = payload_length;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.transaction_id = 4;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kInvalidFrame);
  return 0;
}

int ReadRangeLengthUsesItsDeclaredWireWidth() {
  constexpr uint32_t kRequestedBytes = 513;
  uint8_t payload[kFilesystemV2ReadRangeLengthBytes]{};
  uint16_t payload_length = 0;
  OOOS_CHECK(EncodeFilesystemV2ReadRangeLength(
                 kRequestedBytes, payload, sizeof(payload), &payload_length) ==
             FilesystemV2CodecStatus::kOk);
  OOOS_CHECK(payload_length == kFilesystemV2ReadRangeLengthBytes);
  OOOS_CHECK(ooos::wire::Read32(payload) == kRequestedBytes);

  uint8_t undersized[kFilesystemV2ReadRangeLengthBytes - 1]{};
  OOOS_CHECK(EncodeFilesystemV2ReadRangeLength(
                 kRequestedBytes, undersized, sizeof(undersized),
                 &payload_length) ==
             FilesystemV2CodecStatus::kBufferTooSmall);

  uint32_t decoded = 0;
  OOOS_CHECK(DecodeFilesystemV2ReadRangeLength(
                 payload, payload_length, &decoded) ==
             FilesystemV2CodecStatus::kOk);
  OOOS_CHECK(decoded == kRequestedBytes);
  return 0;
}

int MovePayloadCarriesBothNamesAndDestinationParent() {
  constexpr uint8_t kSource[] = {'o', 'l', 'd'};
  constexpr uint8_t kDestination[] = {'n', 'e', 'w'};
  uint8_t payload[64]{};
  uint16_t length = 0;
  OOOS_CHECK(EncodeFilesystemV2MovePayload(
                 kSource, sizeof(kSource), 0x1234, kDestination,
                 sizeof(kDestination), payload, sizeof(payload), &length) ==
             FilesystemV2CodecStatus::kOk);
  FilesystemV2MoveRequest decoded{};
  OOOS_CHECK(DecodeFilesystemV2MovePayload(payload, length, &decoded) ==
             FilesystemV2CodecStatus::kOk);
  OOOS_CHECK(decoded.source_name_length == sizeof(kSource) &&
             decoded.destination_parent_id == 0x1234 &&
             decoded.name_length == sizeof(kDestination));
  for (uint32_t index = 0; index < sizeof(kSource); ++index)
    OOOS_CHECK(decoded.source_name[index] == kSource[index]);
  for (uint32_t index = 0; index < sizeof(kDestination); ++index)
    OOOS_CHECK(decoded.name[index] == kDestination[index]);
  return 0;
}

int RemoveRequiresAValidComponentPayload() {
  uint8_t payload[] = {4, 't', 'e', 's', 't'};
  FilesystemV2Request request{};
  request.operation = FilesystemV2Operation::kRemove;
  request.mount_instance = 2;
  request.reply_endpoint = 7;
  request.object_id = 9;
  request.parent_id = 3;
  request.expected_revision = 4;
  request.payload = payload;
  request.payload_length = sizeof(payload);
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.payload_length = 1;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kMalformed);
  return 0;
}

int FieldOperationsCarryTransactionIds() {
  const uint8_t field_name[] = {'x'};
  const uint8_t value[] = {1, 1, 0, 0, 0, 1};
  uint8_t payload[32]{};
  uint16_t length = 0;
  FilesystemV2Request request{};
  request.mount_instance = 1;
  request.reply_endpoint = 1;
  request.object_id = 2;
  OOOS_CHECK(EncodeFilesystemV2GetPayload(
                 field_name, sizeof(field_name), payload, sizeof(payload),
                 &length) == FilesystemV2CodecStatus::kOk);
  request.operation = FilesystemV2Operation::kGet;
  request.payload = payload;
  request.payload_length = length;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.transaction_id = 7;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kInvalidFrame);

  request.transaction_id = 0;
  request.operation = FilesystemV2Operation::kSet;
  request.expected_revision = 3;
  OOOS_CHECK(EncodeFilesystemV2SetPayload(
                 field_name, sizeof(field_name), value, sizeof(value), payload,
                 sizeof(payload), &length) == FilesystemV2CodecStatus::kOk);
  request.payload_length = length;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.transaction_id = 7;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  return 0;
}

int SetPermissionsRequiresManagedFieldAndRevision() {
  constexpr uint8_t field[] = "oo.permissions";
  constexpr uint8_t map[] = {6, 0, 0, 0, 0};
  uint8_t payload[64]{};
  uint16_t payload_length = 0;
  OOOS_CHECK(EncodeFilesystemV2SetPayload(
                 field, sizeof(field) - 1, map, sizeof(map), payload,
                 sizeof(payload), &payload_length) ==
             FilesystemV2CodecStatus::kOk);
  FilesystemV2Request request{};
  request.operation = FilesystemV2Operation::kSetPermissions;
  request.mount_instance = 1;
  request.reply_endpoint = 1;
  request.object_id = 2;
  request.expected_revision = 3;
  request.payload = payload;
  request.payload_length = payload_length;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  uint8_t frame[kFilesystemV2MaximumMessageBytes]{};
  uint32_t frame_length = 0;
  OOOS_CHECK(EncodeFilesystemV2Request(request, frame, sizeof(frame),
                                       &frame_length) ==
             FilesystemV2CodecStatus::kOk);
  FilesystemV2Request decoded{};
  OOOS_CHECK(DecodeFilesystemV2Request(frame, frame_length, &decoded) ==
             FilesystemV2CodecStatus::kOk);
  OOOS_CHECK(decoded.operation == FilesystemV2Operation::kSetPermissions);
  request.operation = FilesystemV2Operation::kSet;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.operation = FilesystemV2Operation::kSetPermissions;
  request.expected_revision = 0;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kInvalidFrame);
  return 0;
}

int TransactionEnvelopeValidatesSaveAndNameExpectations() {
  uint8_t save_id[kFilesystemV2SaveIdBytes]{};
  for (uint32_t index = 0; index < sizeof(save_id); ++index)
    save_id[index] = static_cast<uint8_t>(index + 1);

  FilesystemV2Request request{};
  request.operation = FilesystemV2Operation::kBegin;
  request.mount_instance = 2;
  request.reply_endpoint = 3;
  request.payload = save_id;
  request.payload_length = sizeof(save_id);
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);

  request.operation = FilesystemV2Operation::kQuerySave;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.payload_length -= 1;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kMalformed);

  const uint8_t name[] = {'n', 'e', 'w'};
  uint8_t component[16]{};
  uint16_t component_length = 0;
  OOOS_CHECK(EncodeFilesystemV2ComponentPayload(
                 name, sizeof(name), component, sizeof(component),
                 &component_length) == FilesystemV2CodecStatus::kOk);
  request = FilesystemV2Request{};
  request.operation = FilesystemV2Operation::kExpect;
  request.mount_instance = 2;
  request.reply_endpoint = 3;
  request.parent_id = 7;
  request.expected_revision = 4;
  request.transaction_id = 11;
  request.payload = component;
  request.payload_length = component_length;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.expected_revision = 0;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kInvalidFrame);

  request = FilesystemV2Request{};
  request.operation = FilesystemV2Operation::kExpect;
  request.mount_instance = 2;
  request.reply_endpoint = 3;
  request.object_id = 9;
  request.expected_revision = 4;
  request.transaction_id = 11;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.expected_revision = 0;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kInvalidFrame);

  request = FilesystemV2Request{};
  request.operation = FilesystemV2Operation::kCommit;
  request.mount_instance = 2;
  request.reply_endpoint = 3;
  request.transaction_id = 11;
  uint8_t fingerprint[kFilesystemV2RequestFingerprintBytes]{};
  request.payload = fingerprint;
  request.payload_length = sizeof(fingerprint);
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.payload_length -= 1;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kInvalidFrame);
  request.payload_length += 1;
  request.operation = FilesystemV2Operation::kAbort;
  OOOS_CHECK(ValidateFilesystemV2Request(request) ==
             FilesystemV2CodecStatus::kOk);
  request.transaction_id = 0;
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
      {"filesystem_v2.read_range_length_uses_declared_width",
       ReadRangeLengthUsesItsDeclaredWireWidth},
      {"filesystem_v2.move_payload_carries_source_and_destination",
       MovePayloadCarriesBothNamesAndDestinationParent},
      {"filesystem_v2.remove_carries_component",
       RemoveRequiresAValidComponentPayload},
      {"filesystem_v2.field_operations_carry_transactions",
       FieldOperationsCarryTransactionIds},
      {"filesystem_v2.set_permissions_is_revision_checked",
       SetPermissionsRequiresManagedFieldAndRevision},
      {"filesystem_v2.transaction_envelope_validates_save_and_expect",
       TransactionEnvelopeValidatesSaveAndNameExpectations},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
