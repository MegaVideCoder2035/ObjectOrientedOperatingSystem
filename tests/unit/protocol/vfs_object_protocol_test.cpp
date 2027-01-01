#include <cstdint>

#include "ooos/wire.h"
#include "ooos/vfs_authorization.h"
#include "ooos/vfs_object_dispatcher.h"
#include "ooos/vfs_object_operations.h"
#include "test_harness.h"

namespace {

using namespace ooos::module;

int ComponentAndListPayloads() {
  const uint8_t name_payload[] = {17, 0, 0, 0, 4, 'm', 'a', 'p', 's'};
  VfsObjectComponentRequest component{};
  OOOS_CHECK(DecodeVfsObjectComponentRequest(
                 name_payload, sizeof(name_payload), &component) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(component.folder_id == 17 && component.component_length == 4 &&
             component.component[0] == 'm' && component.component[3] == 's');
  const uint8_t bad_name[] = {17, 0, 0, 0, 2, '.', '.'};
  OOOS_CHECK(DecodeVfsObjectComponentRequest(bad_name, sizeof(bad_name),
                                             &component) ==
             VfsObjectStatus::kInvalidRequest);
  OOOS_CHECK(DecodeVfsObjectComponentRequest(name_payload,
                                             sizeof(name_payload) - 1,
                                             &component) ==
             VfsObjectStatus::kInvalidRequest);

  const uint8_t list_payload[] = {17, 0, 0, 0, 0x08, 0x07, 0x06, 0x05,
                                  0x04, 0x03, 0x02, 0x01, 32, 0};
  VfsObjectListRequest list{};
  OOOS_CHECK(DecodeVfsObjectListRequest(list_payload, sizeof(list_payload),
                                        &list) == VfsObjectStatus::kOk);
  OOOS_CHECK(list.folder_id == 17 &&
             list.cursor_token == UINT64_C(0x0102030405060708) &&
             list.maximum_entries == 32);
  uint8_t bad_list[sizeof(list_payload)];
  for (uint32_t index = 0; index < sizeof(list_payload); ++index)
    bad_list[index] = list_payload[index];
  bad_list[12] = 129;
  OOOS_CHECK(DecodeVfsObjectListRequest(bad_list, sizeof(bad_list), &list) ==
             VfsObjectStatus::kInvalidRequest);
  return 0;
}

int MovePayloadUsesFolderIdsAndNames() {
  const uint8_t payload[] = {17, 0, 0, 0, 4, 'm', 'a', 'p', 's',
                             23, 0, 0, 0, 3, 'o', 'u', 't'};
  VfsObjectMoveRequest move{};
  OOOS_CHECK(DecodeVfsObjectMoveRequest(payload, sizeof(payload), &move) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(move.source_folder_id == 17 && move.source_name_length == 4 &&
             move.source_name[0] == 'm' && move.source_name[3] == 's');
  OOOS_CHECK(move.destination_folder_id == 23 &&
             move.destination_name_length == 3 &&
             move.destination_name[0] == 'o' &&
             move.destination_name[2] == 't');

  const uint8_t invalid_source[] = {17, 0, 0, 0, 2, '.', '.',
                                    23, 0, 0, 0, 3, 'o', 'u', 't'};
  OOOS_CHECK(DecodeVfsObjectMoveRequest(invalid_source,
                                        sizeof(invalid_source), &move) ==
             VfsObjectStatus::kInvalidRequest);
  OOOS_CHECK(DecodeVfsObjectMoveRequest(payload, sizeof(payload) - 1, &move) ==
             VfsObjectStatus::kInvalidRequest);
  const uint8_t zero_destination[] = {17, 0, 0, 0, 1, 'a',
                                      0, 0, 0, 0, 1, 'b'};
  OOOS_CHECK(DecodeVfsObjectMoveRequest(zero_destination,
                                        sizeof(zero_destination), &move) ==
             VfsObjectStatus::kInvalidRequest);
  return 0;
}

int EncodeOperationResults() {
  uint8_t output[32]{};
  uint32_t length = 0;
  OOOS_CHECK(EncodeVfsObjectLookupResult(VfsObjectTargetKind::kDirectory, 17,
                                         0, output, sizeof(output), &length) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(length == kVfsObjectLookupResultBytes && output[0] == 1 &&
             output[1] == 17 && output[9] == 0);
  OOOS_CHECK(EncodeVfsObjectLookupResult(VfsObjectTargetKind::kDirectory, 17,
                                         1, output, sizeof(output), &length) ==
             VfsObjectStatus::kInvalidRequest);
  OOOS_CHECK(EncodeVfsObjectFolderResult(17, output, sizeof(output), &length) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(length == 4 && output[0] == 17);
  return 0;
}

int DecodeMutationPayloads() {
  uint8_t begin_payload[kVfsObjectBeginRequestBytes]{};
  ooos::wire::Write32(begin_payload, 17);
  for (uint32_t index = 0; index < kVfsObjectSaveIdBytes; ++index)
    begin_payload[sizeof(uint32_t) + index] = static_cast<uint8_t>(index + 1);
  VfsObjectBeginRequest begin{};
  OOOS_CHECK(DecodeVfsObjectBeginRequest(begin_payload,
                                         sizeof(begin_payload), &begin) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(begin.folder_id == 17 && begin.save_id[0] == 1 &&
             begin.save_id[kVfsObjectSaveIdBytes - 1] ==
                 kVfsObjectSaveIdBytes);
  uint8_t transaction_result[sizeof(uint64_t)]{};
  uint32_t transaction_result_length = 0;
  OOOS_CHECK(EncodeVfsObjectTransactionResult(
                 0x1122334455667788ull, transaction_result,
                 sizeof(transaction_result), &transaction_result_length) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(transaction_result_length == sizeof(transaction_result) &&
             ooos::wire::Read64(transaction_result) ==
                 0x1122334455667788ull);

  const uint8_t write_payload[] = {
      9, 0, 0, 0, 0, 0, 0, 0,
      3, 0, 0, 0, 0, 0, 0, 0,
      7, 0, 0, 0, 0, 0, 0, 0,
      0x41, 0x42, 0x43};
  VfsObjectWriteRangeRequest write{};
  OOOS_CHECK(DecodeVfsObjectWriteRangeRequest(
                 write_payload, sizeof(write_payload), &write) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(write.token == 9 && write.expected_revision == 3 &&
             write.offset == 7 && write.length == 3 &&
             write.data[0] == 0x41 && write.data[2] == 0x43);
  OOOS_CHECK(DecodeVfsObjectWriteRangeRequest(
                 write_payload, kVfsObjectWriteRangeHeaderBytes, &write) ==
             VfsObjectStatus::kInvalidRequest);

  const uint8_t resize_payload[] = {
      9, 0, 0, 0, 0, 0, 0, 0,
      3, 0, 0, 0, 0, 0, 0, 0,
      0x00, 0x10, 0, 0, 0, 0, 0, 0};
  VfsObjectResizeRequest resize{};
  OOOS_CHECK(DecodeVfsObjectResizeRequest(
                 resize_payload, sizeof(resize_payload), &resize) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(resize.token == 9 && resize.expected_revision == 3 &&
             resize.size == 4096);
  uint8_t result[kVfsObjectMutationResultBytes]{};
  uint32_t result_length = 0;
  OOOS_CHECK(EncodeVfsObjectMutationResult(4, 4096, result, sizeof(result),
                                           &result_length) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(result_length == sizeof(result) && result[0] == 4 &&
             result[8] == 0 && result[9] == 0x10);
  return 0;
}

int SetPermissionsPayloadRequiresManagedField() {
  constexpr char kPermissionsField[] = "oo.permissions";
  uint8_t payload[kVfsObjectSetRequestHeaderBytes +
                  sizeof(kPermissionsField) - 1 + 5]{};
  ooos::wire::Write64(payload, 9);
  ooos::wire::Write64(payload + sizeof(uint64_t), 4);
  ooos::wire::Write16(payload + kVfsObjectSetFieldLengthOffsetBytes,
                      sizeof(kPermissionsField) - 1);
  for (uint32_t index = 0; index < sizeof(kPermissionsField) - 1; ++index)
    payload[kVfsObjectSetRequestHeaderBytes + index] =
        static_cast<uint8_t>(kPermissionsField[index]);
  uint8_t* map = payload + kVfsObjectSetRequestHeaderBytes +
                 sizeof(kPermissionsField) - 1;
  map[0] = 6;
  ooos::wire::Write32(map + 1, 0);
  VfsObjectSetPermissionsRequest request{};
  OOOS_CHECK(DecodeVfsObjectSetPermissionsRequest(
                 payload, sizeof(payload), &request) == VfsObjectStatus::kOk);
  OOOS_CHECK(request.token == 9 && request.expected_revision == 4 &&
             request.encoded_value_length == 5);
  payload[kVfsObjectSetRequestHeaderBytes] = 'x';
  OOOS_CHECK(DecodeVfsObjectSetPermissionsRequest(
                 payload, sizeof(payload), &request) ==
             VfsObjectStatus::kInvalidRequest);
  return 0;
}

int FieldGetSetPayloads() {
  const uint8_t get_payload[] = {9, 0, 0, 0, 0, 0, 0, 0,
                                 1, 0, 'x'};
  VfsObjectGetRequest get{};
  OOOS_CHECK(DecodeVfsObjectGetRequest(get_payload, sizeof(get_payload),
                                       &get) == VfsObjectStatus::kOk);
  OOOS_CHECK(get.token == 9 && get.field_name_length == 1 &&
             get.field_name[0] == 'x');
  OOOS_CHECK(DecodeVfsObjectGetRequest(get_payload, sizeof(get_payload) - 1,
                                       &get) ==
             VfsObjectStatus::kInvalidRequest);

  const uint8_t set_payload[] = {9, 0, 0, 0, 0, 0, 0, 0,
                                 3, 0, 0, 0, 0, 0, 0, 0,
                                 1, 0, 'x', 1, 1, 0, 0, 0, 1};
  VfsObjectSetRequest set{};
  OOOS_CHECK(DecodeVfsObjectSetRequest(set_payload, sizeof(set_payload),
                                       &set) == VfsObjectStatus::kOk);
  OOOS_CHECK(set.token == 9 && set.expected_revision == 3 &&
             set.field_name_length == 1 && set.field_name[0] == 'x' &&
             set.encoded_value_length == 6 && set.encoded_value[0] == 1);
  uint8_t invalid_value[sizeof(set_payload)];
  for (uint32_t index = 0; index < sizeof(set_payload); ++index)
    invalid_value[index] = set_payload[index];
  invalid_value[21] = 2;
  OOOS_CHECK(DecodeVfsObjectSetRequest(invalid_value, sizeof(invalid_value),
                                       &set) == VfsObjectStatus::kInvalidRequest);

  const uint8_t encoded_value[] = {1, 1, 0, 0, 0, 1};
  uint8_t result[32]{};
  uint32_t result_length = 0;
  OOOS_CHECK(EncodeVfsObjectGetResult(4, encoded_value, sizeof(encoded_value),
                                      result, sizeof(result), &result_length) ==
             VfsObjectStatus::kOk);
  VfsObjectGetResult decoded{};
  OOOS_CHECK(DecodeVfsObjectGetResult(result, result_length, &decoded) ==
             VfsObjectStatus::kOk);
  OOOS_CHECK(decoded.revision == 4 &&
             decoded.encoded_value_length == sizeof(encoded_value) &&
             decoded.encoded_value[5] == 1);
  return 0;
}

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
  request.transaction_id = 0x8877665544332211ull;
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
             decoded_request.transaction_id == request.transaction_id &&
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
  reply.status = VfsObjectStatus::kReadOnly;
  reply.payload_length = 0;
  reply.payload = nullptr;
  OOOS_CHECK(EncodeVfsObjectReply(reply, reply_wire, sizeof(reply_wire),
                                  &reply_length) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(DecodeVfsObjectReply(reply_wire, reply_length, &decoded_reply) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(decoded_reply.status == VfsObjectStatus::kReadOnly);
  reply.status = VfsObjectStatus::kTableFull;
  OOOS_CHECK(EncodeVfsObjectReply(reply, reply_wire, sizeof(reply_wire),
                                  &reply_length) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(DecodeVfsObjectReply(reply_wire, reply_length, &decoded_reply) ==
             VfsObjectProtocolStatus::kOk);
  OOOS_CHECK(decoded_reply.status == VfsObjectStatus::kTableFull);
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
  wire[18] = 2;
  wire[19] = 0;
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

int OperationPermissionMapping() {
  OOOS_CHECK(IsValidVfsPermissionMask(kVfsNeedsNoPermission));
  OOOS_CHECK(IsValidVfsPermissionMask(kVfsNeedsRead | kVfsNeedsWrite |
                                      kVfsNeedsExecute));
  OOOS_CHECK(!IsValidVfsPermissionMask(0x80));
  OOOS_CHECK(!IsValidVfsPermissionMask(kVfsNeedsRead | 0x80));
  struct Case {
    VfsObjectOperation operation;
    uint8_t required;
  };
  constexpr Case cases[] = {
      {VfsObjectOperation::kLookup, kVfsNeedsExecute},
      {VfsObjectOperation::kList, kVfsNeedsRead | kVfsNeedsExecute},
      {VfsObjectOperation::kCreateDirectory,
       kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kCreateFile,
       kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kOpen, kVfsNeedsExecute},
      {VfsObjectOperation::kDescribe, kVfsNeedsRead},
      {VfsObjectOperation::kGet, kVfsNeedsRead},
      {VfsObjectOperation::kReadRange, kVfsNeedsRead},
      {VfsObjectOperation::kSet, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kPatch, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kWriteRange,
       kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kResize, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kMove, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kRemove, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kBegin, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kCommit, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kAbort, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kQuerySave,
       kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kSync, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kMount, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kUnmount, kVfsNeedsWrite | kVfsNeedsExecute},
      {VfsObjectOperation::kClose, kVfsNeedsNoPermission},
      {VfsObjectOperation::kCloseList, kVfsNeedsNoPermission},
      {VfsObjectOperation::kSetPermissions, kVfsNeedsNoPermission},
  };
  for (const Case& test : cases)
    OOOS_CHECK(RequiredPermissions(test.operation) == test.required);
  OOOS_CHECK(RequiredPermissions(static_cast<VfsObjectOperation>(0xFF)) ==
             (kVfsNeedsRead | kVfsNeedsWrite | kVfsNeedsExecute));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"vfs_object.component_and_list_payloads", ComponentAndListPayloads},
      {"vfs_object.move_payload_folder_names",
       MovePayloadUsesFolderIdsAndNames},
      {"vfs_object.encode_operation_results", EncodeOperationResults},
      {"vfs_object.mutation_payloads", DecodeMutationPayloads},
      {"vfs_object.set_permissions_payload",
       SetPermissionsPayloadRequiresManagedField},
      {"vfs_object.field_get_set_payloads", FieldGetSetPayloads},
      {"vfs_object.request_reply_round_trip", RequestAndReplyRoundTrip},
      {"vfs_object.reject_malformed_frames", RejectMalformedFrames},
      {"vfs_object.accept_maximum_frame", AcceptMaximumBoundedFrames},
      {"vfs_object.dispatch_sender_and_request_ids",
       DispatcherScopesSenderAndRequestIds},
      {"vfs_object.backend_stale_token", BackendCanRejectStaleToken},
      {"vfs_object.operation_permissions", OperationPermissionMapping},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
