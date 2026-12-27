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
