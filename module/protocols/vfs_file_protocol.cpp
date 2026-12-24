#include "ooos/vfs_file_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool ValidStatus(FilesystemStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(FilesystemStatus::kPermissionDenied);
}

bool ValidName(const char* name, uint32_t length) {
  if (name == nullptr || length == 0 || length > kFilesystemMaximumName ||
      (length == 1 && name[0] == '.') ||
      (length == 2 && name[0] == '.' && name[1] == '.')) {
    return false;
  }
  for (uint32_t index = 0; index < length; ++index) {
    const uint8_t byte = static_cast<uint8_t>(name[index]);
    if (byte == '/' || byte == '\\' || byte == 0 || byte < 0x20 ||
        byte == 0x7F) {
      return false;
    }
  }
  return true;
}

bool ValidPath(const char* path, uint32_t length) {
  if (path == nullptr || length == 0 || length > kFilesystemMaximumPath)
    return false;
  for (uint32_t index = 0; index < length; ++index) {
    const uint8_t byte = static_cast<uint8_t>(path[index]);
    if (byte == 0 || byte == '\\' || byte < 0x20 || byte == 0x7F)
      return false;
  }
  return true;
}

bool ValidRequest(const VfsFileRequest& request) {
  return request.version == kVfsFileProtocolVersion &&
         request.operation == VfsFileOperation::kRead &&
         request.reply_endpoint != 0 &&
         ValidPath(request.path, request.path_length) &&
         ValidName(request.name, request.name_length) &&
         request.maximum_result_length != 0 &&
         request.maximum_result_length <= kFilesystemMaximumDataBytes;
}

bool ValidReply(const VfsFileReply& reply) {
  if (reply.version != kVfsFileProtocolVersion || !ValidStatus(reply.status) ||
      reply.data_length > kFilesystemMaximumDataBytes) {
    return false;
  }
  return reply.status == FilesystemStatus::kOk || reply.data_length == 0;
}

}  // namespace

VfsFileProtocolStatus EncodeVfsFileRequest(const VfsFileRequest& request,
                                           uint8_t* output,
                                           uint32_t capacity,
                                           uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidRequest(request))
    return VfsFileProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kVfsFileRequestHeaderBytes +
                                  request.path_length + request.name_length;
  if (capacity < encoded_length) return VfsFileProtocolStatus::kBufferTooSmall;
  output[0] = request.version;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.operation);
  wire::Write32(output + 6, request.reply_endpoint);
  output[10] = static_cast<uint8_t>(request.path_length);
  output[11] = static_cast<uint8_t>(request.name_length);
  wire::Write32(output + 12, request.offset);
  output[16] = static_cast<uint8_t>(request.maximum_result_length);
  output[17] = 0;
  uint32_t cursor = kVfsFileRequestHeaderBytes;
  for (uint32_t index = 0; index < request.path_length; ++index)
    output[cursor++] = static_cast<uint8_t>(request.path[index]);
  for (uint32_t index = 0; index < request.name_length; ++index)
    output[cursor++] = static_cast<uint8_t>(request.name[index]);
  *length = encoded_length;
  return VfsFileProtocolStatus::kOk;
}

VfsFileProtocolStatus DecodeVfsFileRequest(const uint8_t* input,
                                           uint32_t length,
                                           VfsFileRequest* request) {
  if (input == nullptr || request == nullptr ||
      length < kVfsFileRequestHeaderBytes ||
      length > kVfsFileMaximumMessageBytes ||
      input[0] != kVfsFileProtocolVersion || input[5] != 1 ||
      input[17] != 0) {
    return VfsFileProtocolStatus::kMalformed;
  }
  const uint32_t path_length = input[10];
  const uint32_t name_length = input[11];
  if (path_length > kFilesystemMaximumPath ||
      name_length > kFilesystemMaximumName ||
      length != kVfsFileRequestHeaderBytes + path_length + name_length) {
    return VfsFileProtocolStatus::kMalformed;
  }
  *request = VfsFileRequest{};
  request->version = input[0];
  request->request_id = wire::Read32(input + 1);
  request->operation = static_cast<VfsFileOperation>(input[5]);
  request->reply_endpoint = wire::Read32(input + 6);
  request->path_length = path_length;
  request->name_length = name_length;
  request->offset = wire::Read32(input + 12);
  request->maximum_result_length = input[16];
  uint32_t cursor = kVfsFileRequestHeaderBytes;
  for (uint32_t index = 0; index < path_length; ++index)
    request->path[index] = static_cast<char>(input[cursor++]);
  request->path[path_length] = '\0';
  for (uint32_t index = 0; index < name_length; ++index)
    request->name[index] = static_cast<char>(input[cursor++]);
  request->name[name_length] = '\0';
  return ValidRequest(*request) ? VfsFileProtocolStatus::kOk
                                : VfsFileProtocolStatus::kMalformed;
}

VfsFileProtocolStatus EncodeVfsFileReply(const VfsFileReply& reply,
                                         uint8_t* output, uint32_t capacity,
                                         uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidReply(reply))
    return VfsFileProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kVfsFileReplyHeaderBytes + reply.data_length;
  if (capacity < encoded_length) return VfsFileProtocolStatus::kBufferTooSmall;
  output[0] = reply.version;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  wire::Write32(output + 6, reply.total_length);
  output[10] = static_cast<uint8_t>(reply.data_length);
  output[11] = 0;
  for (uint32_t index = 0; index < reply.data_length; ++index)
    output[kVfsFileReplyHeaderBytes + index] = reply.data[index];
  *length = encoded_length;
  return VfsFileProtocolStatus::kOk;
}

VfsFileProtocolStatus DecodeVfsFileReply(const uint8_t* input, uint32_t length,
                                         VfsFileReply* reply) {
  if (input == nullptr || reply == nullptr ||
      length < kVfsFileReplyHeaderBytes ||
      length > kVfsFileReplyHeaderBytes + kFilesystemMaximumDataBytes ||
      input[0] != kVfsFileProtocolVersion || input[5] > 8 || input[11] != 0) {
    return VfsFileProtocolStatus::kMalformed;
  }
  const uint32_t data_length = input[10];
  if (data_length > kFilesystemMaximumDataBytes ||
      length != kVfsFileReplyHeaderBytes + data_length) {
    return VfsFileProtocolStatus::kMalformed;
  }
  *reply = VfsFileReply{};
  reply->version = input[0];
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<FilesystemStatus>(input[5]);
  reply->total_length = wire::Read32(input + 6);
  reply->data_length = data_length;
  for (uint32_t index = 0; index < data_length; ++index)
    reply->data[index] = input[kVfsFileReplyHeaderBytes + index];
  return ValidReply(*reply) ? VfsFileProtocolStatus::kOk
                            : VfsFileProtocolStatus::kMalformed;
}

}  // namespace ooos::module
