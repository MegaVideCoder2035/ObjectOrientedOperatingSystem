#include "ooos/filesystem_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool ValidOperation(FilesystemOperation operation) {
  const uint8_t value = static_cast<uint8_t>(operation);
  return value >= static_cast<uint8_t>(FilesystemOperation::kMount) &&
         value <= static_cast<uint8_t>(FilesystemOperation::kCreateDirectory);
}

bool ValidComponent(const char* bytes, uint32_t length) {
  if (bytes == nullptr || length == 0 || length > kFilesystemMaximumName ||
      (length == 1 && bytes[0] == '.') ||
      (length == 2 && bytes[0] == '.' && bytes[1] == '.')) {
    return false;
  }
  for (uint32_t index = 0; index < length; ++index) {
    const uint8_t byte = static_cast<uint8_t>(bytes[index]);
    if (byte == '/' || byte == '\\' || byte == 0 || byte < 0x20 ||
        byte == 0x7F) {
      return false;
    }
  }
  return true;
}

bool ValidPath(const char* path, uint32_t length) {
  if (length == 0) return true;
  if (path == nullptr || length > kFilesystemMaximumPath || path[0] == '/' ||
      path[length - 1] == '/') {
    return false;
  }
  uint32_t start = 0;
  while (start < length) {
    uint32_t end = start;
    while (end < length && path[end] != '/') ++end;
    if (!ValidComponent(path + start, end - start)) return false;
    start = end + 1;
  }
  return true;
}

bool ValidRequestFields(const FilesystemRequest& request) {
  if (!ValidOperation(request.operation) || request.mount_instance == 0 ||
      request.reply_endpoint == 0 ||
      request.path_length > kFilesystemMaximumPath ||
      request.name_length > kFilesystemMaximumName ||
      request.parameter_length > kFilesystemMaximumMountParameterBytes ||
      request.data_length > kFilesystemMaximumDataBytes ||
      !ValidPath(request.path, request.path_length) ||
      (request.name_length != 0 &&
       !ValidComponent(request.name, request.name_length))) {
    return false;
  }
  switch (request.operation) {
    case FilesystemOperation::kMount:
      return request.object == 0 && request.offset == 0 &&
             request.maximum_result_length == 0 && request.path_length == 0 &&
             request.name_length == 0 && request.data_length == 0;
    case FilesystemOperation::kUnmount:
    case FilesystemOperation::kFlush:
      return request.object == 0 && request.offset == 0 &&
             request.maximum_result_length == 0 && request.path_length == 0 &&
             request.name_length == 0 && request.parameter_length == 0 &&
             request.data_length == 0;
    case FilesystemOperation::kEnumerate:
      return request.name_length == 0 && request.parameter_length == 0 &&
             request.data_length == 0 && request.maximum_result_length == 0;
    case FilesystemOperation::kLookup:
    case FilesystemOperation::kCreate:
    case FilesystemOperation::kCreateDirectory:
      return request.object == 0 && request.offset == 0 &&
             request.name_length != 0 && request.parameter_length == 0 &&
             request.data_length == 0 && request.maximum_result_length == 0;
    case FilesystemOperation::kRead:
      return request.object != 0 && request.path_length == 0 &&
             request.name_length == 0 && request.parameter_length == 0 &&
             request.data_length == 0 && request.maximum_result_length != 0 &&
             request.maximum_result_length <= kFilesystemMaximumDataBytes;
    case FilesystemOperation::kWrite:
      return request.object != 0 && request.path_length == 0 &&
             request.name_length == 0 && request.parameter_length == 0 &&
             request.data_length != 0 && request.maximum_result_length == 0;
  }
  return false;
}

bool ValidStatus(FilesystemStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(FilesystemStatus::kPermissionDenied);
}

bool ValidEntryType(FilesystemEntryType type) {
  return static_cast<uint8_t>(type) <=
         static_cast<uint8_t>(FilesystemEntryType::kFile);
}

bool ValidReplyFields(const FilesystemReply& reply) {
  if (!ValidStatus(reply.status) || !ValidEntryType(reply.entry_type) ||
      reply.name_length > kFilesystemMaximumName ||
      reply.data_length > kFilesystemMaximumDataBytes) {
    return false;
  }
  if (reply.status == FilesystemStatus::kEnd)
    return reply.entry_type == FilesystemEntryType::kNone &&
           reply.name_length == 0 && reply.data_length == 0;
  if (reply.status != FilesystemStatus::kOk)
    return reply.entry_type == FilesystemEntryType::kNone &&
           reply.name_length == 0 && reply.data_length == 0;
  if (reply.entry_type == FilesystemEntryType::kDirectory ||
      reply.entry_type == FilesystemEntryType::kFile) {
    return reply.data_length == 0 &&
           ValidComponent(reply.name, reply.name_length);
  }
  return reply.name_length == 0;
}

}  // namespace

FilesystemProtocolStatus EncodeFilesystemRequest(
    const FilesystemRequest& request, uint8_t* output, uint32_t capacity,
    uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      request.version != kFilesystemProtocolVersion ||
      !ValidRequestFields(request)) {
    return FilesystemProtocolStatus::kInvalidRequest;
  }
  const uint32_t payload_length = request.path_length + request.name_length +
                                  request.parameter_length + request.data_length;
  const uint32_t encoded_length = kFilesystemRequestHeaderBytes + payload_length;
  if (encoded_length > kFilesystemMaximumMessageBytes ||
      capacity < encoded_length) {
    return FilesystemProtocolStatus::kBufferTooSmall;
  }

  output[0] = request.version;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.operation);
  wire::Write32(output + 6, request.mount_instance);
  wire::Write32(output + 10, request.object);
  wire::Write32(output + 14, request.offset);
  wire::Write32(output + 18, request.reply_endpoint);
  output[22] = static_cast<uint8_t>(request.path_length);
  output[23] = static_cast<uint8_t>(request.name_length);
  output[24] = static_cast<uint8_t>(request.parameter_length);
  output[25] = static_cast<uint8_t>(request.data_length);
  wire::Write16(output + 26,
                static_cast<uint16_t>(request.maximum_result_length));

  uint32_t cursor = kFilesystemRequestHeaderBytes;
  for (uint32_t index = 0; index < request.path_length; ++index)
    output[cursor++] = static_cast<uint8_t>(request.path[index]);
  for (uint32_t index = 0; index < request.name_length; ++index)
    output[cursor++] = static_cast<uint8_t>(request.name[index]);
  for (uint32_t index = 0; index < request.parameter_length; ++index)
    output[cursor++] = request.parameters[index];
  for (uint32_t index = 0; index < request.data_length; ++index)
    output[cursor++] = request.data[index];
  *length = encoded_length;
  return FilesystemProtocolStatus::kOk;
}

FilesystemProtocolStatus DecodeFilesystemRequest(const uint8_t* input,
                                                   uint32_t length,
                                                   FilesystemRequest* request) {
  if (input == nullptr || request == nullptr ||
      length < kFilesystemRequestHeaderBytes ||
      length > kFilesystemMaximumMessageBytes ||
      input[0] != kFilesystemProtocolVersion || input[5] < 1 || input[5] > 9 ||
      input[25] > kFilesystemMaximumDataBytes) {
    return FilesystemProtocolStatus::kMalformed;
  }
  const uint32_t path_length = input[22];
  const uint32_t name_length = input[23];
  const uint32_t parameter_length = input[24];
  const uint32_t data_length = input[25];
  if (path_length > kFilesystemMaximumPath ||
      name_length > kFilesystemMaximumName ||
      parameter_length > kFilesystemMaximumMountParameterBytes ||
      data_length > kFilesystemMaximumDataBytes ||
      length != kFilesystemRequestHeaderBytes + path_length + name_length +
                    parameter_length + data_length) {
    return FilesystemProtocolStatus::kMalformed;
  }
  *request = FilesystemRequest{};
  request->version = input[0];
  request->request_id = wire::Read32(input + 1);
  request->operation = static_cast<FilesystemOperation>(input[5]);
  request->mount_instance = wire::Read32(input + 6);
  request->object = wire::Read32(input + 10);
  request->offset = wire::Read32(input + 14);
  request->reply_endpoint = wire::Read32(input + 18);
  request->path_length = path_length;
  request->name_length = name_length;
  request->parameter_length = parameter_length;
  request->data_length = data_length;
  request->maximum_result_length = wire::Read16(input + 26);
  uint32_t cursor = kFilesystemRequestHeaderBytes;
  for (uint32_t index = 0; index < path_length; ++index)
    request->path[index] = static_cast<char>(input[cursor++]);
  request->path[path_length] = '\0';
  for (uint32_t index = 0; index < name_length; ++index)
    request->name[index] = static_cast<char>(input[cursor++]);
  request->name[name_length] = '\0';
  for (uint32_t index = 0; index < parameter_length; ++index)
    request->parameters[index] = input[cursor++];
  for (uint32_t index = 0; index < data_length; ++index)
    request->data[index] = input[cursor++];
  return ValidRequestFields(*request) ? FilesystemProtocolStatus::kOk
                                     : FilesystemProtocolStatus::kMalformed;
}

FilesystemProtocolStatus EncodeFilesystemReply(const FilesystemReply& reply,
                                                 uint8_t* output,
                                                 uint32_t capacity,
                                                 uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      reply.version != kFilesystemProtocolVersion || !ValidReplyFields(reply)) {
    return FilesystemProtocolStatus::kInvalidRequest;
  }
  const uint32_t encoded_length = kFilesystemReplyHeaderBytes +
                                  reply.name_length + reply.data_length;
  if (capacity < encoded_length) return FilesystemProtocolStatus::kBufferTooSmall;
  output[0] = reply.version;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  wire::Write32(output + 6, reply.object);
  wire::Write32(output + 10, reply.total_length);
  wire::Write32(output + 14, reply.cursor);
  output[18] = static_cast<uint8_t>(reply.entry_type);
  output[19] = static_cast<uint8_t>(reply.name_length);
  output[20] = static_cast<uint8_t>(reply.data_length);
  output[21] = 0;
  uint32_t cursor = kFilesystemReplyHeaderBytes;
  for (uint32_t index = 0; index < reply.name_length; ++index)
    output[cursor++] = static_cast<uint8_t>(reply.name[index]);
  for (uint32_t index = 0; index < reply.data_length; ++index)
    output[cursor++] = reply.data[index];
  *length = encoded_length;
  return FilesystemProtocolStatus::kOk;
}

FilesystemProtocolStatus DecodeFilesystemReply(const uint8_t* input,
                                                 uint32_t length,
                                                 FilesystemReply* reply) {
  if (input == nullptr || reply == nullptr ||
      length < kFilesystemReplyHeaderBytes ||
      length > kFilesystemReplyHeaderBytes + kFilesystemMaximumName +
                   kFilesystemMaximumDataBytes ||
      input[0] != kFilesystemProtocolVersion || input[5] > 8 || input[21] != 0) {
    return FilesystemProtocolStatus::kMalformed;
  }
  const uint32_t name_length = input[19];
  const uint32_t data_length = input[20];
  if (name_length > kFilesystemMaximumName ||
      data_length > kFilesystemMaximumDataBytes ||
      length != kFilesystemReplyHeaderBytes + name_length + data_length) {
    return FilesystemProtocolStatus::kMalformed;
  }
  *reply = FilesystemReply{};
  reply->version = input[0];
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<FilesystemStatus>(input[5]);
  reply->object = wire::Read32(input + 6);
  reply->total_length = wire::Read32(input + 10);
  reply->cursor = wire::Read32(input + 14);
  reply->entry_type = static_cast<FilesystemEntryType>(input[18]);
  reply->name_length = name_length;
  reply->data_length = data_length;
  uint32_t cursor = kFilesystemReplyHeaderBytes;
  for (uint32_t index = 0; index < name_length; ++index)
    reply->name[index] = static_cast<char>(input[cursor++]);
  reply->name[name_length] = '\0';
  for (uint32_t index = 0; index < data_length; ++index)
    reply->data[index] = input[cursor++];
  return ValidReplyFields(*reply) ? FilesystemProtocolStatus::kOk
                                 : FilesystemProtocolStatus::kMalformed;
}

}  // namespace ooos::module
