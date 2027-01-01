#include "ooos/filesystem_v2_protocol.h"

#include "ooos/serialization.h"
#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool ValidOperation(FilesystemV2Operation operation) {
  const uint8_t value = static_cast<uint8_t>(operation);
  return value >= static_cast<uint8_t>(FilesystemV2Operation::kMount) &&
         value <=
             static_cast<uint8_t>(FilesystemV2Operation::kSetPermissions);
}

bool ValidStatus(FilesystemV2Status status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(FilesystemV2Status::kDirectoryNotEmpty);
}

bool ValidEntryType(FilesystemV2EntryType type) {
  return static_cast<uint8_t>(type) <=
         static_cast<uint8_t>(FilesystemV2EntryType::kFile);
}

bool ValidPayload(const uint8_t* payload, uint16_t length) {
  return length == 0 || payload != nullptr;
}

bool ValidFieldName(const uint8_t* field_name, uint16_t length) {
  return field_name != nullptr && length != 0;
}

bool ValidComponent(const uint8_t* name, uint8_t length) {
  if (name == nullptr || length == 0 ||
      length > kFilesystemV2MaximumComponentBytes ||
      (length == 1 && name[0] == '.') ||
      (length == 2 && name[0] == '.' && name[1] == '.')) {
    return false;
  }
  for (uint32_t index = 0; index < length; ++index) {
    if (name[index] == '/' || name[index] == '\\' || name[index] < 0x20 ||
        name[index] == 0x7F) {
      return false;
    }
  }
  return true;
}

bool ValidEncodedValue(const uint8_t* bytes, uint16_t length,
                       bool require_map) {
  if (bytes == nullptr || length < kValueHeaderBytes ||
      bytes[0] > static_cast<uint8_t>(ValueType::kMap) ||
      (require_map && bytes[0] != static_cast<uint8_t>(ValueType::kMap))) {
    return false;
  }
  return wire::Read32(bytes + 1) == length - kValueHeaderBytes;
}

}  // namespace

FilesystemV2CodecStatus EncodeFilesystemV2Request(
    const FilesystemV2Request& request, uint8_t* output, uint32_t capacity,
    uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      !ValidOperation(request.operation) || request.mount_instance == 0 ||
      request.reply_endpoint == 0 ||
      !ValidPayload(request.payload, request.payload_length)) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  const uint32_t frame_length =
      kFilesystemV2RequestHeaderBytes + request.payload_length;
  if (frame_length > kFilesystemV2MaximumMessageBytes)
    return FilesystemV2CodecStatus::kInvalidFrame;
  if (capacity < frame_length) return FilesystemV2CodecStatus::kBufferTooSmall;

  output[0] = kFilesystemV2ProtocolVersion;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.operation);
  wire::Write32(output + 6, request.mount_instance);
  wire::Write32(output + 10, request.reply_endpoint);
  wire::Write64(output + 14, request.object_id);
  wire::Write64(output + 22, request.parent_id);
  wire::Write64(output + 30, request.expected_revision);
  wire::Write64(output + 38, request.offset);
  wire::Write64(output + 46, request.transaction_id);
  wire::Write16(output + 54, request.payload_length);
  for (uint32_t index = 0; index < request.payload_length; ++index)
    output[kFilesystemV2RequestHeaderBytes + index] = request.payload[index];
  *length = frame_length;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2Request(
    const uint8_t* input, uint32_t length, FilesystemV2Request* request) {
  if (input == nullptr || request == nullptr ||
      length < kFilesystemV2RequestHeaderBytes ||
      length > kFilesystemV2MaximumMessageBytes ||
      input[0] != kFilesystemV2ProtocolVersion ||
      !ValidOperation(static_cast<FilesystemV2Operation>(input[5]))) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint16_t payload_length = wire::Read16(input + 54);
  if (length != kFilesystemV2RequestHeaderBytes + payload_length ||
      wire::Read32(input + 6) == 0 || wire::Read32(input + 10) == 0) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  request->request_id = wire::Read32(input + 1);
  request->operation = static_cast<FilesystemV2Operation>(input[5]);
  request->mount_instance = wire::Read32(input + 6);
  request->reply_endpoint = wire::Read32(input + 10);
  request->object_id = wire::Read64(input + 14);
  request->parent_id = wire::Read64(input + 22);
  request->expected_revision = wire::Read64(input + 30);
  request->offset = wire::Read64(input + 38);
  request->transaction_id = wire::Read64(input + 46);
  request->payload = input + kFilesystemV2RequestHeaderBytes;
  request->payload_length = payload_length;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus EncodeFilesystemV2Reply(
    const FilesystemV2Reply& reply, uint8_t* output, uint32_t capacity,
    uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidStatus(reply.status) ||
      !ValidEntryType(reply.entry_type) ||
      !ValidPayload(reply.payload, reply.payload_length)) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  const uint32_t frame_length =
      kFilesystemV2ReplyHeaderBytes + reply.payload_length;
  if (frame_length > kFilesystemV2MaximumMessageBytes)
    return FilesystemV2CodecStatus::kInvalidFrame;
  if (capacity < frame_length) return FilesystemV2CodecStatus::kBufferTooSmall;

  output[0] = kFilesystemV2ProtocolVersion;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  wire::Write64(output + 6, reply.object_id);
  wire::Write64(output + 14, reply.transaction_id);
  wire::Write64(output + 22, reply.revision);
  wire::Write64(output + 30, reply.logical_size);
  wire::Write64(output + 38, reply.cursor);
  output[46] = static_cast<uint8_t>(reply.entry_type);
  wire::Write16(output + 47, reply.payload_length);
  for (uint32_t index = 0; index < reply.payload_length; ++index)
    output[kFilesystemV2ReplyHeaderBytes + index] = reply.payload[index];
  *length = frame_length;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2Reply(
    const uint8_t* input, uint32_t length, FilesystemV2Reply* reply) {
  if (input == nullptr || reply == nullptr ||
      length < kFilesystemV2ReplyHeaderBytes ||
      length > kFilesystemV2MaximumMessageBytes ||
      input[0] != kFilesystemV2ProtocolVersion ||
      input[5] >
          static_cast<uint8_t>(FilesystemV2Status::kDirectoryNotEmpty) ||
      input[46] > static_cast<uint8_t>(FilesystemV2EntryType::kFile)) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint16_t payload_length = wire::Read16(input + 47);
  if (length != kFilesystemV2ReplyHeaderBytes + payload_length)
    return FilesystemV2CodecStatus::kMalformed;
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<FilesystemV2Status>(input[5]);
  reply->object_id = wire::Read64(input + 6);
  reply->transaction_id = wire::Read64(input + 14);
  reply->revision = wire::Read64(input + 22);
  reply->logical_size = wire::Read64(input + 30);
  reply->cursor = wire::Read64(input + 38);
  reply->entry_type = static_cast<FilesystemV2EntryType>(input[46]);
  reply->payload = input + kFilesystemV2ReplyHeaderBytes;
  reply->payload_length = payload_length;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus ValidateFilesystemV2Request(
    const FilesystemV2Request& request) {
  if (!ValidOperation(request.operation) || request.mount_instance == 0 ||
      request.reply_endpoint == 0 ||
      !ValidPayload(request.payload, request.payload_length) ||
      kFilesystemV2RequestHeaderBytes + request.payload_length >
          kFilesystemV2MaximumMessageBytes) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  switch (request.operation) {
    case FilesystemV2Operation::kMount: {
      if (request.object_id != 0 || request.parent_id != 0 ||
          request.expected_revision != 0 || request.offset != 0 ||
          request.transaction_id != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      OofsV2MountParameters parameters{};
      return DecodeOofsV2MountParameters(request.payload,
                                         request.payload_length,
                                         &parameters);
    }
    case FilesystemV2Operation::kUnmount:
    case FilesystemV2Operation::kSync:
      return request.object_id == 0 && request.parent_id == 0 &&
                     request.expected_revision == 0 && request.offset == 0 &&
                     request.transaction_id == 0
                 ? ValidateFilesystemV2EmptyPayload(request.payload,
                                                    request.payload_length)
                 : FilesystemV2CodecStatus::kInvalidFrame;
    case FilesystemV2Operation::kEnumerate: {
      uint16_t maximum_entries = 0;
      if (request.object_id != 0 || request.parent_id == 0 ||
          request.expected_revision != 0 || request.transaction_id != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return DecodeFilesystemV2EnumerationLimit(
          request.payload, request.payload_length, &maximum_entries);
    }
    case FilesystemV2Operation::kLookup: {
      FilesystemV2ComponentRequest component{};
      if (request.object_id != 0 || request.parent_id == 0 ||
          request.offset != 0 || request.expected_revision != 0 ||
          request.transaction_id != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return DecodeFilesystemV2ComponentPayload(
          request.payload, request.payload_length, &component);
    }
    case FilesystemV2Operation::kCreateFile:
    case FilesystemV2Operation::kCreateDirectory: {
      FilesystemV2CreateObjectRequest create{};
      if (request.object_id != 0 || request.parent_id == 0 ||
          request.offset != 0 || request.transaction_id != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return DecodeFilesystemV2CreateObjectPayload(
          request.payload, request.payload_length, &create);
    }
    case FilesystemV2Operation::kReadRange: {
      uint32_t requested_length = 0;
      if (request.object_id == 0 || request.parent_id != 0 ||
          request.expected_revision != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      if (DecodeFilesystemV2ReadRangeLength(
              request.payload, request.payload_length, &requested_length) !=
          FilesystemV2CodecStatus::kOk) {
        return FilesystemV2CodecStatus::kMalformed;
      }
      return request.offset <= UINT64_MAX - requested_length
                 ? FilesystemV2CodecStatus::kOk
                 : FilesystemV2CodecStatus::kInvalidFrame;
    }
    case FilesystemV2Operation::kGet: {
      FilesystemV2FieldRequest field{};
      if (request.object_id == 0 || request.parent_id != 0 ||
          request.expected_revision != 0 || request.offset != 0 ||
          request.transaction_id != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return DecodeFilesystemV2GetPayload(request.payload,
                                          request.payload_length, &field);
    }
    case FilesystemV2Operation::kSet: {
      FilesystemV2FieldRequest field{};
      if (request.object_id == 0 || request.parent_id != 0 ||
          request.expected_revision == 0 || request.offset != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return DecodeFilesystemV2SetPayload(request.payload,
                                          request.payload_length, &field);
    }
    case FilesystemV2Operation::kSetPermissions: {
      constexpr char kPermissionsField[] = "oo.permissions";
      FilesystemV2FieldRequest field{};
      if (request.object_id == 0 || request.parent_id != 0 ||
          request.expected_revision == 0 || request.offset != 0 ||
          request.transaction_id != 0 ||
          DecodeFilesystemV2SetPayload(request.payload,
                                       request.payload_length, &field) !=
              FilesystemV2CodecStatus::kOk ||
          field.field_name_length != sizeof(kPermissionsField) - 1) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      for (uint32_t index = 0; index < sizeof(kPermissionsField) - 1; ++index)
        if (field.field_name[index] !=
            static_cast<uint8_t>(kPermissionsField[index])) {
          return FilesystemV2CodecStatus::kInvalidFrame;
        }
      return ValidateFilesystemV2ValuePayload(
          field.encoded_value, field.encoded_value_length);
    }
    case FilesystemV2Operation::kPatch:
      if (request.object_id == 0 || request.parent_id != 0 ||
          request.expected_revision == 0 || request.offset != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return ValidateFilesystemV2PatchPayload(request.payload,
                                              request.payload_length);
    case FilesystemV2Operation::kWriteRange:
      if (request.object_id == 0 || request.parent_id != 0 ||
          request.expected_revision == 0 ||
          request.offset > UINT64_MAX - request.payload_length) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return ValidateFilesystemV2WriteRangePayload(
          request.payload, request.payload_length);
    case FilesystemV2Operation::kResize: {
      uint64_t requested_size = 0;
      if (request.object_id == 0 || request.parent_id != 0 ||
          request.expected_revision == 0 || request.offset != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return DecodeFilesystemV2ResizeLength(
          request.payload, request.payload_length, &requested_size);
    }
    case FilesystemV2Operation::kMove: {
      FilesystemV2MoveRequest move{};
      if (request.object_id == 0 || request.parent_id == 0 ||
          request.expected_revision == 0 || request.offset != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      return DecodeFilesystemV2MovePayload(request.payload,
                                           request.payload_length, &move);
    }
    case FilesystemV2Operation::kRemove: {
      if (request.object_id == 0 || request.parent_id == 0 ||
          request.expected_revision == 0 || request.offset != 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      FilesystemV2ComponentRequest component{};
      return DecodeFilesystemV2ComponentPayload(
          request.payload, request.payload_length, &component);
    }
    case FilesystemV2Operation::kBegin: {
      const uint8_t* save_id = nullptr;
      return request.object_id == 0 && request.parent_id == 0 &&
                     request.expected_revision == 0 && request.offset == 0 &&
                     request.transaction_id == 0
                 ? DecodeFilesystemV2SaveId(request.payload,
                                            request.payload_length, &save_id)
                 : FilesystemV2CodecStatus::kInvalidFrame;
    }
    case FilesystemV2Operation::kExpect: {
      if (request.transaction_id == 0 || request.offset != 0 ||
          request.expected_revision == 0) {
        return FilesystemV2CodecStatus::kInvalidFrame;
      }
      if (request.object_id != 0) {
        return request.parent_id == 0
                   ? ValidateFilesystemV2EmptyPayload(request.payload,
                                                      request.payload_length)
                   : FilesystemV2CodecStatus::kInvalidFrame;
      }
      FilesystemV2ComponentRequest component{};
      return request.parent_id != 0
                 ? DecodeFilesystemV2ComponentPayload(
                       request.payload, request.payload_length, &component)
                 : FilesystemV2CodecStatus::kInvalidFrame;
    }
    case FilesystemV2Operation::kCommit:
      return request.object_id == 0 && request.parent_id == 0 &&
                     request.expected_revision == 0 && request.offset == 0 &&
                     request.transaction_id != 0 &&
                     request.payload_length ==
                         kFilesystemV2RequestFingerprintBytes &&
                     request.payload != nullptr
                 ? FilesystemV2CodecStatus::kOk
                 : FilesystemV2CodecStatus::kInvalidFrame;
    case FilesystemV2Operation::kAbort:
      return request.object_id == 0 && request.parent_id == 0 &&
                     request.expected_revision == 0 && request.offset == 0 &&
                     request.transaction_id != 0 &&
                     request.payload_length ==
                         kFilesystemV2RequestFingerprintBytes &&
                     request.payload != nullptr
                 ? FilesystemV2CodecStatus::kOk
                 : FilesystemV2CodecStatus::kInvalidFrame;
    case FilesystemV2Operation::kQuerySave: {
      const uint8_t* save_id = nullptr;
      return request.object_id == 0 && request.parent_id == 0 &&
                     request.expected_revision == 0 && request.offset == 0 &&
                     request.transaction_id == 0
                 ? DecodeFilesystemV2SaveId(request.payload,
                                            request.payload_length, &save_id)
                 : FilesystemV2CodecStatus::kInvalidFrame;
    }
  }
  return FilesystemV2CodecStatus::kInvalidFrame;
}

FilesystemV2CodecStatus EncodeFilesystemV2GetPayload(
    const uint8_t* field_name, uint16_t field_name_length, uint8_t* output,
    uint32_t capacity, uint16_t* length) {
  if (!ValidFieldName(field_name, field_name_length) || output == nullptr ||
      length == nullptr) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  const uint32_t payload_length = sizeof(uint16_t) + field_name_length;
  if (payload_length > kFilesystemV2MaximumMessageBytes -
                           kFilesystemV2RequestHeaderBytes) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  if (capacity < payload_length) return FilesystemV2CodecStatus::kBufferTooSmall;
  wire::Write16(output, field_name_length);
  for (uint32_t index = 0; index < field_name_length; ++index)
    output[sizeof(uint16_t) + index] = field_name[index];
  *length = static_cast<uint16_t>(payload_length);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2GetPayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2FieldRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length < sizeof(uint16_t) ||
      length > kFilesystemV2MaximumMessageBytes -
                   kFilesystemV2RequestHeaderBytes) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint16_t field_length = wire::Read16(payload);
  if (field_length == 0 || length != sizeof(uint16_t) + field_length)
    return FilesystemV2CodecStatus::kMalformed;
  request->field_name = payload + sizeof(uint16_t);
  request->field_name_length = field_length;
  request->encoded_value = nullptr;
  request->encoded_value_length = 0;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus EncodeFilesystemV2SetPayload(
    const uint8_t* field_name, uint16_t field_name_length,
    const uint8_t* encoded_value, uint16_t encoded_value_length,
    uint8_t* output, uint32_t capacity, uint16_t* length) {
  if (!ValidFieldName(field_name, field_name_length) || output == nullptr ||
      length == nullptr || !ValidEncodedValue(encoded_value,
                                              encoded_value_length, false)) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  const uint32_t payload_length = sizeof(uint16_t) + field_name_length +
                                  encoded_value_length;
  if (payload_length > kFilesystemV2MaximumMessageBytes -
                           kFilesystemV2RequestHeaderBytes) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  if (capacity < payload_length) {
    return FilesystemV2CodecStatus::kBufferTooSmall;
  }
  wire::Write16(output, field_name_length);
  uint32_t cursor = sizeof(uint16_t);
  for (uint32_t index = 0; index < field_name_length; ++index)
    output[cursor++] = field_name[index];
  for (uint32_t index = 0; index < encoded_value_length; ++index)
    output[cursor++] = encoded_value[index];
  *length = static_cast<uint16_t>(payload_length);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2SetPayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2FieldRequest* request) {
  if (payload == nullptr || request == nullptr ||
      length < sizeof(uint16_t) ||
      length > kFilesystemV2MaximumMessageBytes -
                   kFilesystemV2RequestHeaderBytes)
    return FilesystemV2CodecStatus::kMalformed;
  const uint16_t field_length = wire::Read16(payload);
  if (field_length == 0 || length < sizeof(uint16_t) + field_length)
    return FilesystemV2CodecStatus::kMalformed;
  const uint16_t value_length =
      length - static_cast<uint16_t>(sizeof(uint16_t) + field_length);
  const uint8_t* value = payload + sizeof(uint16_t) + field_length;
  if (!ValidEncodedValue(value, value_length, false))
    return FilesystemV2CodecStatus::kMalformed;
  request->field_name = payload + sizeof(uint16_t);
  request->field_name_length = field_length;
  request->encoded_value = value;
  request->encoded_value_length = value_length;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus ValidateFilesystemV2ValuePayload(
    const uint8_t* payload, uint16_t length) {
  return length <= kFilesystemV2MaximumMessageBytes -
                         kFilesystemV2ReplyHeaderBytes &&
                 ValidEncodedValue(payload, length, false)
             ? FilesystemV2CodecStatus::kOk
             : FilesystemV2CodecStatus::kMalformed;
}

FilesystemV2CodecStatus ValidateFilesystemV2PatchPayload(
    const uint8_t* payload, uint16_t length) {
  return length <= kFilesystemV2MaximumMessageBytes -
                         kFilesystemV2RequestHeaderBytes &&
                 ValidEncodedValue(payload, length, true)
             ? FilesystemV2CodecStatus::kOk
             : FilesystemV2CodecStatus::kMalformed;
}

FilesystemV2CodecStatus EncodeFilesystemV2ComponentPayload(
    const uint8_t* name, uint8_t name_length, uint8_t* output,
    uint32_t capacity, uint16_t* length) {
  if (!ValidComponent(name, name_length) || output == nullptr ||
      length == nullptr) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  const uint32_t payload_length = sizeof(uint8_t) + name_length;
  if (capacity < payload_length) return FilesystemV2CodecStatus::kBufferTooSmall;
  output[0] = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    output[sizeof(uint8_t) + index] = name[index];
  *length = static_cast<uint16_t>(payload_length);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2ComponentPayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2ComponentRequest* request) {
  if (payload == nullptr || request == nullptr || length < sizeof(uint8_t))
    return FilesystemV2CodecStatus::kMalformed;
  const uint8_t name_length = payload[0];
  if (length != sizeof(uint8_t) + name_length ||
      !ValidComponent(payload + sizeof(uint8_t), name_length)) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  request->name = payload + sizeof(uint8_t);
  request->name_length = name_length;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus EncodeFilesystemV2CreateObjectPayload(
    const uint8_t* name, uint8_t name_length, uint64_t owner_user_id,
    uint8_t* output, uint32_t capacity, uint16_t* length) {
  if (!ValidComponent(name, name_length) || owner_user_id == 0 ||
      output == nullptr || length == nullptr) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  const uint32_t payload_length = sizeof(uint8_t) + name_length + sizeof(uint64_t);
  if (capacity < payload_length)
    return FilesystemV2CodecStatus::kBufferTooSmall;
  output[0] = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    output[1 + index] = name[index];
  wire::Write64(output + 1 + name_length, owner_user_id);
  *length = static_cast<uint16_t>(payload_length);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2CreateObjectPayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2CreateObjectRequest* request) {
  if (payload == nullptr || request == nullptr || length < 1 + 1 + 8)
    return FilesystemV2CodecStatus::kMalformed;
  const uint8_t name_length = payload[0];
  if (length != 1 + name_length + sizeof(uint64_t) ||
      !ValidComponent(payload + 1, name_length)) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint64_t owner_user_id = wire::Read64(payload + 1 + name_length);
  if (owner_user_id == 0) return FilesystemV2CodecStatus::kMalformed;
  request->name = payload + 1;
  request->name_length = name_length;
  request->owner_user_id = owner_user_id;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus EncodeFilesystemV2EnumerationLimit(
    uint16_t maximum_entries, uint8_t* output, uint32_t capacity,
    uint16_t* length) {
  if (maximum_entries == 0 ||
      maximum_entries > kFilesystemV2MaximumEnumeratedEntries ||
      output == nullptr || length == nullptr) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  if (capacity < sizeof(uint16_t))
    return FilesystemV2CodecStatus::kBufferTooSmall;
  wire::Write16(output, maximum_entries);
  *length = sizeof(uint16_t);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2EnumerationLimit(
    const uint8_t* payload, uint16_t length, uint16_t* maximum_entries) {
  if (payload == nullptr || maximum_entries == nullptr ||
      length != sizeof(uint16_t)) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint16_t value = wire::Read16(payload);
  if (value == 0 || value > kFilesystemV2MaximumEnumeratedEntries)
    return FilesystemV2CodecStatus::kMalformed;
  *maximum_entries = value;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus EncodeFilesystemV2DirectoryPage(
    const FilesystemV2DirectoryEntryView* entries, uint16_t entry_count,
    uint8_t* output, uint32_t capacity, uint16_t* length) {
  constexpr uint32_t kPageCountBytes = sizeof(uint16_t);
  constexpr uint32_t kEntryHeaderBytes = 26;
  if (output == nullptr || length == nullptr ||
      entry_count > kFilesystemV2MaximumEnumeratedEntries ||
      (entry_count != 0 && entries == nullptr)) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }

  uint32_t page_bytes = kPageCountBytes;
  for (uint32_t index = 0; index < entry_count; ++index) {
    const FilesystemV2DirectoryEntryView& entry = entries[index];
    if (entry.type == FilesystemV2EntryType::kNone ||
        !ValidEntryType(entry.type) || entry.object_id == 0 ||
        entry.revision == 0 || !ValidComponent(entry.name, entry.name_length)) {
      return FilesystemV2CodecStatus::kInvalidFrame;
    }
    page_bytes += kEntryHeaderBytes + entry.name_length;
  }
  if (page_bytes > kFilesystemV2MaximumMessageBytes -
                       kFilesystemV2ReplyHeaderBytes) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  if (capacity < page_bytes) return FilesystemV2CodecStatus::kBufferTooSmall;

  wire::Write16(output, entry_count);
  uint32_t cursor = kPageCountBytes;
  for (uint32_t index = 0; index < entry_count; ++index) {
    const FilesystemV2DirectoryEntryView& entry = entries[index];
    output[cursor] = static_cast<uint8_t>(entry.type);
    output[cursor + 1] = entry.name_length;
    wire::Write64(output + cursor + 2, entry.object_id);
    wire::Write64(output + cursor + 10, entry.revision);
    wire::Write64(output + cursor + 18, entry.logical_size);
    cursor += kEntryHeaderBytes;
    for (uint32_t name_index = 0; name_index < entry.name_length; ++name_index)
      output[cursor + name_index] = entry.name[name_index];
    cursor += entry.name_length;
  }
  *length = static_cast<uint16_t>(page_bytes);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2DirectoryPage(
    const uint8_t* payload, uint16_t length,
    FilesystemV2DirectoryEntryView* entries, uint16_t entry_capacity,
    uint16_t* entry_count) {
  constexpr uint32_t kPageCountBytes = sizeof(uint16_t);
  constexpr uint32_t kEntryHeaderBytes = 26;
  if (payload == nullptr || entry_count == nullptr ||
      length < kPageCountBytes ||
      length > kFilesystemV2MaximumMessageBytes -
                   kFilesystemV2ReplyHeaderBytes) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint16_t count = wire::Read16(payload);
  if (count > kFilesystemV2MaximumEnumeratedEntries || count > entry_capacity ||
      (count != 0 && entries == nullptr)) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  uint32_t cursor = kPageCountBytes;
  for (uint32_t index = 0; index < count; ++index) {
    if (length - cursor < kEntryHeaderBytes)
      return FilesystemV2CodecStatus::kMalformed;
    const FilesystemV2EntryType type =
        static_cast<FilesystemV2EntryType>(payload[cursor]);
    const uint8_t name_length = payload[cursor + 1];
    const uint64_t object_id = wire::Read64(payload + cursor + 2);
    const uint64_t revision = wire::Read64(payload + cursor + 10);
    const uint64_t logical_size = wire::Read64(payload + cursor + 18);
    cursor += kEntryHeaderBytes;
    if (type == FilesystemV2EntryType::kNone || !ValidEntryType(type) ||
        object_id == 0 || revision == 0 || name_length > length - cursor ||
        !ValidComponent(payload + cursor, name_length)) {
      return FilesystemV2CodecStatus::kMalformed;
    }
    entries[index] = FilesystemV2DirectoryEntryView{
        type, object_id, revision, logical_size, payload + cursor, name_length};
    cursor += name_length;
  }
  if (cursor != length) return FilesystemV2CodecStatus::kMalformed;
  *entry_count = count;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus EncodeFilesystemV2ReadRangeLength(
    uint32_t requested_length, uint8_t* output, uint32_t capacity,
    uint16_t* length) {
  if (requested_length == 0 || requested_length > kFilesystemV2MaximumRangeBytes ||
      output == nullptr || length == nullptr) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  if (capacity < kFilesystemV2ReadRangeLengthBytes)
    return FilesystemV2CodecStatus::kBufferTooSmall;
  wire::Write32(output, requested_length);
  *length = kFilesystemV2ReadRangeLengthBytes;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2ReadRangeLength(
    const uint8_t* payload, uint16_t length, uint32_t* requested_length) {
  if (payload == nullptr || requested_length == nullptr ||
      length != kFilesystemV2ReadRangeLengthBytes) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint32_t value = wire::Read32(payload);
  if (value == 0 || value > kFilesystemV2MaximumRangeBytes)
    return FilesystemV2CodecStatus::kMalformed;
  *requested_length = value;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus ValidateFilesystemV2WriteRangePayload(
    const uint8_t* payload, uint16_t length) {
  return payload != nullptr && length != 0 &&
                 length <= kFilesystemV2MaximumRangeBytes
             ? FilesystemV2CodecStatus::kOk
             : FilesystemV2CodecStatus::kMalformed;
}

FilesystemV2CodecStatus EncodeFilesystemV2ResizeLength(
    uint64_t requested_size, uint8_t* output, uint32_t capacity,
    uint16_t* length) {
  if (output == nullptr || length == nullptr)
    return FilesystemV2CodecStatus::kInvalidFrame;
  if (capacity < sizeof(uint64_t))
    return FilesystemV2CodecStatus::kBufferTooSmall;
  wire::Write64(output, requested_size);
  *length = sizeof(uint64_t);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2ResizeLength(
    const uint8_t* payload, uint16_t length, uint64_t* requested_size) {
  if (payload == nullptr || requested_size == nullptr ||
      length != sizeof(uint64_t)) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  *requested_size = wire::Read64(payload);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus EncodeFilesystemV2MovePayload(
    const uint8_t* source_name, uint8_t source_name_length,
    uint64_t destination_parent_id, const uint8_t* destination_name,
    uint8_t destination_name_length, uint8_t* output, uint32_t capacity,
    uint16_t* length) {
  if (!ValidComponent(source_name, source_name_length) ||
      destination_parent_id == 0 ||
      !ValidComponent(destination_name, destination_name_length) ||
      output == nullptr || length == nullptr) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  const uint32_t payload_length = sizeof(uint8_t) + source_name_length +
                                  sizeof(uint64_t) + sizeof(uint8_t) +
                                  destination_name_length;
  if (capacity < payload_length) return FilesystemV2CodecStatus::kBufferTooSmall;
  output[0] = source_name_length;
  for (uint32_t index = 0; index < source_name_length; ++index)
    output[1 + index] = source_name[index];
  const uint32_t destination_parent_offset = 1 + source_name_length;
  wire::Write64(output + destination_parent_offset, destination_parent_id);
  output[destination_parent_offset + sizeof(uint64_t)] =
      destination_name_length;
  for (uint32_t index = 0; index < destination_name_length; ++index)
    output[destination_parent_offset + sizeof(uint64_t) + sizeof(uint8_t) +
           index] = destination_name[index];
  *length = static_cast<uint16_t>(payload_length);
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2MovePayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2MoveRequest* request) {
  if (payload == nullptr || request == nullptr || length < 11) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint8_t source_name_length = payload[0];
  const uint32_t destination_parent_offset = 1 + source_name_length;
  if (source_name_length == 0 || source_name_length > 31 ||
      destination_parent_offset + sizeof(uint64_t) + sizeof(uint8_t) > length ||
      !ValidComponent(payload + 1, source_name_length)) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  const uint64_t destination_parent_id =
      wire::Read64(payload + destination_parent_offset);
  const uint8_t name_length =
      payload[destination_parent_offset + sizeof(uint64_t)];
  const uint8_t* name = payload + destination_parent_offset +
                        sizeof(uint64_t) + sizeof(uint8_t);
  if (destination_parent_id == 0 ||
      length != destination_parent_offset + sizeof(uint64_t) +
                    sizeof(uint8_t) + name_length ||
      !ValidComponent(name, name_length)) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  request->source_name = payload + 1;
  request->source_name_length = source_name_length;
  request->destination_parent_id = destination_parent_id;
  request->name = name;
  request->name_length = name_length;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus EncodeFilesystemV2SaveId(
    const uint8_t save_id[kFilesystemV2SaveIdBytes], uint8_t* output,
    uint32_t capacity, uint16_t* length) {
  if (save_id == nullptr || output == nullptr || length == nullptr)
    return FilesystemV2CodecStatus::kInvalidFrame;
  if (capacity < kFilesystemV2SaveIdBytes)
    return FilesystemV2CodecStatus::kBufferTooSmall;
  for (uint32_t index = 0; index < kFilesystemV2SaveIdBytes; ++index)
    output[index] = save_id[index];
  *length = kFilesystemV2SaveIdBytes;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeFilesystemV2SaveId(
    const uint8_t* payload, uint16_t length, const uint8_t** save_id) {
  if (payload == nullptr || save_id == nullptr ||
      length != kFilesystemV2SaveIdBytes) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  *save_id = payload;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus ValidateFilesystemV2EmptyPayload(
    const uint8_t*, uint16_t length) {
  return length == 0 ? FilesystemV2CodecStatus::kOk
                     : FilesystemV2CodecStatus::kMalformed;
}

FilesystemV2CodecStatus EncodeOofsV2MountParameters(
    const OofsV2MountParameters& parameters, uint8_t* output,
    uint32_t capacity, uint16_t* length) {
  if (parameters.block_service_endpoint == 0 ||
      parameters.logical_block_count == 0 ||
      parameters.first_logical_block >
          UINT64_MAX - parameters.logical_block_count ||
      output == nullptr || length == nullptr) {
    return FilesystemV2CodecStatus::kInvalidFrame;
  }
  if (capacity < kOofsV2MountParameterBytes)
    return FilesystemV2CodecStatus::kBufferTooSmall;
  wire::Write32(output, parameters.block_service_endpoint);
  wire::Write64(output + sizeof(uint32_t), parameters.first_logical_block);
  wire::Write64(output + sizeof(uint32_t) + sizeof(uint64_t),
                parameters.logical_block_count);
  *length = kOofsV2MountParameterBytes;
  return FilesystemV2CodecStatus::kOk;
}

FilesystemV2CodecStatus DecodeOofsV2MountParameters(
    const uint8_t* payload, uint16_t length,
    OofsV2MountParameters* parameters) {
  if (payload == nullptr || parameters == nullptr ||
      length != kOofsV2MountParameterBytes) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  OofsV2MountParameters decoded{};
  decoded.block_service_endpoint = wire::Read32(payload);
  decoded.first_logical_block = wire::Read64(payload + sizeof(uint32_t));
  decoded.logical_block_count =
      wire::Read64(payload + sizeof(uint32_t) + sizeof(uint64_t));
  if (decoded.block_service_endpoint == 0 || decoded.logical_block_count == 0 ||
      decoded.first_logical_block >
          UINT64_MAX - decoded.logical_block_count) {
    return FilesystemV2CodecStatus::kMalformed;
  }
  *parameters = decoded;
  return FilesystemV2CodecStatus::kOk;
}

}  // namespace ooos::module
