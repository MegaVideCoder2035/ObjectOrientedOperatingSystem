#include "ooos/vfs_object_operations.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool ValidComponent(const uint8_t* name, uint32_t length) {
  if (name == nullptr || length == 0 ||
      length > kVfsObjectMaximumComponentBytes ||
      (length == 1 && name[0] == '.') ||
      (length == 2 && name[0] == '.' && name[1] == '.')) {
    return false;
  }
  for (uint32_t index = 0; index < length; ++index) {
    const uint8_t byte = name[index];
    if (byte == '/' || byte == '\\' || byte < 0x20 || byte == 0x7F)
      return false;
  }
  return true;
}

bool ValidFieldName(const uint8_t* name, uint16_t length) {
  return name != nullptr && length != 0;
}

bool ValidEncodedValue(const uint8_t* bytes, uint16_t length) {
  return bytes != nullptr && length >= 5 && bytes[0] <= 6 &&
         ooos::wire::Read32(bytes + 1) == length - 5;
}

}  // namespace

VfsObjectStatus DecodeVfsObjectComponentRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectComponentRequest* request) {
  if (payload == nullptr || request == nullptr || length < 6)
    return VfsObjectStatus::kInvalidRequest;
  const uint32_t component_length = payload[4];
  if (length != 5 + component_length ||
      !ValidComponent(payload + 5, component_length)) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->folder_id = wire::Read32(payload);
  request->component_length = component_length;
  request->component = reinterpret_cast<const char*>(payload + 5);
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectMoveRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectMoveRequest* request) {
  constexpr uint32_t kComponentHeaderBytes = sizeof(uint32_t) + sizeof(uint8_t);
  constexpr uint32_t kMinimumMovePayloadBytes =
      2 * (kComponentHeaderBytes + 1);
  if (payload == nullptr || request == nullptr ||
      length < kMinimumMovePayloadBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  const uint32_t source_folder_id = wire::Read32(payload);
  const uint8_t source_name_length = payload[sizeof(uint32_t)];
  const uint32_t source_name_offset = kComponentHeaderBytes;
  const uint32_t destination_folder_offset =
      source_name_offset + source_name_length;
  if (source_folder_id == 0 || source_name_length == 0 ||
      source_name_length > kVfsObjectMaximumComponentBytes ||
      destination_folder_offset + kComponentHeaderBytes > length) {
    return VfsObjectStatus::kInvalidRequest;
  }
  const uint8_t* source_name = payload + source_name_offset;
  const uint32_t destination_folder_id =
      wire::Read32(payload + destination_folder_offset);
  const uint8_t destination_name_length =
      payload[destination_folder_offset + sizeof(uint32_t)];
  const uint32_t destination_name_offset =
      destination_folder_offset + kComponentHeaderBytes;
  if (destination_folder_id == 0 || destination_name_length == 0 ||
      destination_name_length > kVfsObjectMaximumComponentBytes ||
      length != destination_name_offset + destination_name_length ||
      !ValidComponent(source_name, source_name_length) ||
      !ValidComponent(payload + destination_name_offset,
                      destination_name_length)) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->source_folder_id = source_folder_id;
  request->source_name_length = source_name_length;
  request->source_name = reinterpret_cast<const char*>(source_name);
  request->destination_folder_id = destination_folder_id;
  request->destination_name_length = destination_name_length;
  request->destination_name =
      reinterpret_cast<const char*>(payload + destination_name_offset);
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectListRequest(const uint8_t* payload,
                                           uint32_t length,
                                           VfsObjectListRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length != kVfsObjectListRequestBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->folder_id = wire::Read32(payload);
  request->cursor_token = wire::Read64(payload + 4);
  request->maximum_entries = wire::Read16(payload + 12);
  if (request->folder_id == 0 || request->maximum_entries == 0 ||
      request->maximum_entries > kVfsObjectMaximumListEntries) {
    return VfsObjectStatus::kInvalidRequest;
  }
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectListResult(
    const uint8_t* payload, uint32_t length, VfsObjectListEntryView* entries,
    uint32_t entry_capacity, VfsObjectListResult* result) {
  if (payload == nullptr || result == nullptr || length <
          kVfsObjectListResultHeaderBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  const uint16_t entry_count = wire::Read16(payload);
  if (entry_count > kVfsObjectMaximumListEntries ||
      entry_count > entry_capacity || (entry_count != 0 && entries == nullptr)) {
    return VfsObjectStatus::kInvalidRequest;
  }
  uint32_t cursor = kVfsObjectListResultHeaderBytes;
  for (uint16_t index = 0; index < entry_count; ++index) {
    if (length - cursor < kVfsObjectListEntryHeaderBytes)
      return VfsObjectStatus::kInvalidRequest;
    const uint8_t kind_value = payload[cursor];
    const uint8_t name_length = payload[cursor + 1];
    if ((kind_value != static_cast<uint8_t>(VfsObjectTargetKind::kDirectory) &&
         kind_value != static_cast<uint8_t>(VfsObjectTargetKind::kFile)) ||
        name_length == 0 || name_length > kVfsObjectMaximumComponentBytes ||
        length - cursor - kVfsObjectListEntryHeaderBytes < name_length) {
      return VfsObjectStatus::kInvalidRequest;
    }
    const uint64_t identity = wire::Read64(payload + cursor + 2);
    const uint64_t size = wire::Read64(payload + cursor + 10);
    const uint8_t* name = payload + cursor + kVfsObjectListEntryHeaderBytes;
    if (!ValidComponent(name, name_length) ||
        (kind_value == static_cast<uint8_t>(VfsObjectTargetKind::kDirectory) &&
         (identity == 0 || identity > UINT32_MAX || size != 0))) {
      return VfsObjectStatus::kInvalidRequest;
    }
    entries[index] = VfsObjectListEntryView{
        static_cast<VfsObjectTargetKind>(kind_value), name_length, identity,
        size, reinterpret_cast<const char*>(name)};
    cursor += kVfsObjectListEntryHeaderBytes + name_length;
  }
  if (cursor != length) return VfsObjectStatus::kInvalidRequest;
  result->entry_count = entry_count;
  result->next_cursor = wire::Read64(payload + 2);
  return VfsObjectStatus::kOk;
}

VfsObjectStatus EncodeVfsObjectLookupResult(VfsObjectTargetKind kind,
                                            uint64_t identity,
                                            uint64_t size, uint8_t* output,
                                            uint32_t capacity,
                                            uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      (kind != VfsObjectTargetKind::kDirectory &&
       kind != VfsObjectTargetKind::kFile) ||
      identity == 0 ||
      (kind == VfsObjectTargetKind::kDirectory &&
       (identity > UINT32_MAX || size != 0))) {
    return VfsObjectStatus::kInvalidRequest;
  }
  if (capacity < kVfsObjectLookupResultBytes)
    return VfsObjectStatus::kNoSpace;
  output[0] = static_cast<uint8_t>(kind);
  wire::Write64(output + 1, identity);
  wire::Write64(output + 9, size);
  *length = kVfsObjectLookupResultBytes;
  return VfsObjectStatus::kOk;
}

VfsObjectStatus EncodeVfsObjectFolderResult(uint32_t folder_id,
                                            uint8_t* output,
                                            uint32_t capacity,
                                            uint32_t* length) {
  if (output == nullptr || length == nullptr || folder_id == 0)
    return VfsObjectStatus::kInvalidRequest;
  if (capacity < sizeof(uint32_t)) return VfsObjectStatus::kNoSpace;
  wire::Write32(output, folder_id);
  *length = sizeof(uint32_t);
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectTokenRequest(const uint8_t* payload,
                                            uint32_t length,
                                            VfsObjectTokenRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length != kVfsObjectTokenBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->token = wire::Read64(payload);
  return request->token == 0 ? VfsObjectStatus::kInvalidRequest
                             : VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectBeginRequest(
    const uint8_t* payload, uint32_t length, VfsObjectBeginRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length != kVfsObjectBeginRequestBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->folder_id = wire::Read32(payload);
  request->save_id = payload + sizeof(uint32_t);
  return request->folder_id == 0 ? VfsObjectStatus::kInvalidRequest
                                 : VfsObjectStatus::kOk;
}

VfsObjectStatus EncodeVfsObjectTransactionResult(uint64_t token,
                                                 uint8_t* output,
                                                 uint32_t capacity,
                                                 uint32_t* length) {
  if (token == 0 || output == nullptr || length == nullptr)
    return VfsObjectStatus::kInvalidRequest;
  if (capacity < sizeof(uint64_t)) return VfsObjectStatus::kNoSpace;
  wire::Write64(output, token);
  *length = sizeof(uint64_t);
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectReadRangeRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectReadRangeRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length != kVfsObjectReadRangeRequestBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->token = wire::Read64(payload);
  request->offset = wire::Read64(payload + 8);
  request->length = wire::Read32(payload + 16);
  if (request->token == 0 || request->length == 0 ||
      request->length > kVfsObjectMaximumRangeBytes ||
      request->offset > UINT64_MAX - request->length) {
    return VfsObjectStatus::kInvalidRequest;
  }
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectWriteRangeRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectWriteRangeRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length <= kVfsObjectWriteRangeHeaderBytes ||
      length > kVfsObjectWriteRangeHeaderBytes + kVfsObjectMaximumRangeBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->token = wire::Read64(payload);
  request->expected_revision = wire::Read64(payload + 8);
  request->offset = wire::Read64(payload + 16);
  request->data = payload + kVfsObjectWriteRangeHeaderBytes;
  request->length = length - kVfsObjectWriteRangeHeaderBytes;
  if (request->token == 0 || request->expected_revision == 0 ||
      request->offset > UINT64_MAX - request->length) {
    return VfsObjectStatus::kInvalidRequest;
  }
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectResizeRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectResizeRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length != kVfsObjectResizeRequestBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->token = wire::Read64(payload);
  request->expected_revision = wire::Read64(payload + 8);
  request->size = wire::Read64(payload + 16);
  return request->token != 0 && request->expected_revision != 0
             ? VfsObjectStatus::kOk
             : VfsObjectStatus::kInvalidRequest;
}

VfsObjectStatus DecodeVfsObjectGetRequest(
    const uint8_t* payload, uint32_t length, VfsObjectGetRequest* request) {
  if (payload == nullptr || request == nullptr || length < 10 ||
      length > kVfsObjectMaximumPayloadBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  const uint16_t field_length = wire::Read16(payload + 8);
  if (wire::Read64(payload) == 0 || field_length == 0 ||
      length != 10u + field_length || !ValidFieldName(payload + 10, field_length)) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->token = wire::Read64(payload);
  request->field_name = payload + 10;
  request->field_name_length = field_length;
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectSetRequest(
    const uint8_t* payload, uint32_t length, VfsObjectSetRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length < kVfsObjectSetRequestHeaderBytes + 5 ||
      length > kVfsObjectMaximumPayloadBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  const uint16_t field_length =
      wire::Read16(payload + kVfsObjectSetFieldLengthOffsetBytes);
  const uint32_t value_offset = kVfsObjectSetRequestHeaderBytes + field_length;
  if (wire::Read64(payload) == 0 || wire::Read64(payload + 8) == 0 ||
      field_length == 0 || value_offset >= length ||
      length - value_offset > UINT16_MAX ||
      !ValidFieldName(payload + kVfsObjectSetRequestHeaderBytes, field_length) ||
      !ValidEncodedValue(payload + value_offset,
                         static_cast<uint16_t>(length - value_offset))) {
    return VfsObjectStatus::kInvalidRequest;
  }
  request->token = wire::Read64(payload);
  request->expected_revision = wire::Read64(payload + 8);
  request->field_name = payload + kVfsObjectSetRequestHeaderBytes;
  request->field_name_length = field_length;
  request->encoded_value = payload + value_offset;
  request->encoded_value_length = static_cast<uint16_t>(length - value_offset);
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectSetPermissionsRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectSetPermissionsRequest* request) {
  VfsObjectSetRequest set{};
  const VfsObjectStatus status = DecodeVfsObjectSetRequest(payload, length,
                                                           &set);
  constexpr char kPermissionsField[] = "oo.permissions";
  if (status != VfsObjectStatus::kOk || request == nullptr ||
      set.field_name_length != sizeof(kPermissionsField) - 1) {
    return VfsObjectStatus::kInvalidRequest;
  }
  for (uint32_t index = 0; index < sizeof(kPermissionsField) - 1; ++index)
    if (set.field_name[index] !=
        static_cast<uint8_t>(kPermissionsField[index])) {
      return VfsObjectStatus::kInvalidRequest;
    }
  request->token = set.token;
  request->expected_revision = set.expected_revision;
  request->encoded_value = set.encoded_value;
  request->encoded_value_length = set.encoded_value_length;
  return VfsObjectStatus::kOk;
}

VfsObjectStatus EncodeVfsObjectGetResult(
    uint64_t revision, const uint8_t* encoded_value,
    uint32_t encoded_value_length, uint8_t* output, uint32_t capacity,
    uint32_t* length) {
  if (revision == 0 || output == nullptr || length == nullptr ||
      (encoded_value_length != 0 && encoded_value == nullptr) ||
      encoded_value_length > UINT32_MAX - kVfsObjectGetResultHeaderBytes) {
    return VfsObjectStatus::kInvalidRequest;
  }
  const uint32_t result_length =
      kVfsObjectGetResultHeaderBytes + encoded_value_length;
  if (capacity < result_length) return VfsObjectStatus::kNoSpace;
  wire::Write64(output, revision);
  for (uint32_t index = 0; index < encoded_value_length; ++index)
    output[kVfsObjectGetResultHeaderBytes + index] = encoded_value[index];
  *length = result_length;
  return VfsObjectStatus::kOk;
}

VfsObjectStatus DecodeVfsObjectGetResult(
    const uint8_t* payload, uint32_t length, VfsObjectGetResult* result) {
  if (payload == nullptr || result == nullptr ||
      length <= kVfsObjectGetResultHeaderBytes ||
      length > kVfsObjectMaximumPayloadBytes ||
      !ValidEncodedValue(payload + kVfsObjectGetResultHeaderBytes,
                         static_cast<uint16_t>(
                             length - kVfsObjectGetResultHeaderBytes)) ||
      wire::Read64(payload) == 0) {
    return VfsObjectStatus::kInvalidRequest;
  }
  result->revision = wire::Read64(payload);
  result->encoded_value = payload + kVfsObjectGetResultHeaderBytes;
  result->encoded_value_length =
      length - kVfsObjectGetResultHeaderBytes;
  return VfsObjectStatus::kOk;
}

VfsObjectStatus EncodeVfsObjectMutationResult(
    uint64_t revision, uint64_t size, uint8_t* output, uint32_t capacity,
    uint32_t* length) {
  if (revision == 0 || output == nullptr || length == nullptr)
    return VfsObjectStatus::kInvalidRequest;
  if (capacity < kVfsObjectMutationResultBytes)
    return VfsObjectStatus::kNoSpace;
  wire::Write64(output, revision);
  wire::Write64(output + 8, size);
  *length = kVfsObjectMutationResultBytes;
  return VfsObjectStatus::kOk;
}

VfsObjectStatus EncodeVfsObjectOpenResult(uint64_t token, uint64_t size,
                                          uint64_t revision, uint8_t* output,
                                          uint32_t capacity,
                                          uint32_t* length) {
  if (token == 0 || output == nullptr || length == nullptr)
    return VfsObjectStatus::kInvalidRequest;
  if (capacity < kVfsObjectOpenResultBytes)
    return VfsObjectStatus::kNoSpace;
  wire::Write64(output, token);
  wire::Write64(output + 8, size);
  wire::Write64(output + 16, revision);
  *length = kVfsObjectOpenResultBytes;
  return VfsObjectStatus::kOk;
}

VfsObjectStatus EncodeVfsObjectDescribeResult(uint64_t size,
                                              uint64_t revision,
                                              uint64_t identity,
                                              uint32_t mount_instance,
                                              uint8_t* output,
                                              uint32_t capacity,
                                              uint32_t* length) {
  if (output == nullptr || length == nullptr || identity == 0 ||
      mount_instance == 0)
    return VfsObjectStatus::kInvalidRequest;
  if (capacity < kVfsObjectDescribeResultBytes)
    return VfsObjectStatus::kNoSpace;
  wire::Write64(output, size);
  wire::Write64(output + 8, revision);
  wire::Write64(output + 16, identity);
  wire::Write64(output + 24, mount_instance);
  *length = kVfsObjectDescribeResultBytes;
  return VfsObjectStatus::kOk;
}

}  // namespace ooos::module
