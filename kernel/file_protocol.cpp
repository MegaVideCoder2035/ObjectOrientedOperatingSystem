#include "ooos/file_protocol.h"

namespace ooos {
namespace {

constexpr uint32_t kHeaderSize = 10;
constexpr uint32_t kReplyHeaderSize = 6;

bool ValidRequest(FileRequest request) {
  const uint8_t value = static_cast<uint8_t>(request);
  return value >= static_cast<uint8_t>(FileRequest::kCreate) &&
         value <= static_cast<uint8_t>(FileRequest::kWrite);
}

bool ValidFileStatus(FileStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(FileStatus::kInvalidContent);
}

void Write32(uint8_t* output, uint32_t value) {
  output[0] = static_cast<uint8_t>(value);
  output[1] = static_cast<uint8_t>(value >> 8);
  output[2] = static_cast<uint8_t>(value >> 16);
  output[3] = static_cast<uint8_t>(value >> 24);
}

uint32_t Read32(const uint8_t* input) {
  return static_cast<uint32_t>(input[0]) |
         (static_cast<uint32_t>(input[1]) << 8) |
         (static_cast<uint32_t>(input[2]) << 16) |
         (static_cast<uint32_t>(input[3]) << 24);
}

}  // namespace

FileProtocolStatus EncodeFileRequest(const FileRequestMessage& request,
                                     uint8_t* output, uint32_t capacity,
                                     uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidRequest(request.request) ||
      request.payload_length > kMaximumFileProtocolPayload)
    return FileProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kHeaderSize + request.payload_length;
  if (capacity < encoded_length || encoded_length > kMaximumFileMessageSize)
    return FileProtocolStatus::kBufferTooSmall;
  output[0] = static_cast<uint8_t>(request.request);
  Write32(output + 1, request.object);
  Write32(output + 5, request.reply_endpoint);
  output[9] = static_cast<uint8_t>(request.payload_length);
  for (uint32_t index = 0; index < request.payload_length; ++index)
    output[kHeaderSize + index] = request.payload[index];
  *length = encoded_length;
  return FileProtocolStatus::kOk;
}

FileProtocolStatus DecodeFileRequest(const uint8_t* input, uint32_t length,
                                     FileRequestMessage* request) {
  if (input == nullptr || request == nullptr || length < kHeaderSize ||
      length > kMaximumFileMessageSize ||
      !ValidRequest(static_cast<FileRequest>(input[0])))
    return FileProtocolStatus::kMalformed;
  const uint32_t payload_length = input[9];
  if (payload_length > kMaximumFileProtocolPayload ||
      length != kHeaderSize + payload_length)
    return FileProtocolStatus::kMalformed;
  *request = FileRequestMessage{};
  request->request = static_cast<FileRequest>(input[0]);
  request->object = Read32(input + 1);
  request->reply_endpoint = Read32(input + 5);
  request->payload_length = payload_length;
  for (uint32_t index = 0; index < payload_length; ++index)
    request->payload[index] = input[kHeaderSize + index];
  return FileProtocolStatus::kOk;
}

FileProtocolStatus EncodeFileReply(const FileReplyMessage& reply, uint8_t* output,
                                   uint32_t capacity, uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidFileStatus(reply.status) ||
      reply.content_length > kMaximumFileProtocolPayload)
    return FileProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kReplyHeaderSize + reply.content_length;
  if (capacity < encoded_length || encoded_length > kMaximumFileMessageSize)
    return FileProtocolStatus::kBufferTooSmall;
  output[0] = static_cast<uint8_t>(reply.status);
  Write32(output + 1, reply.file);
  output[5] = static_cast<uint8_t>(reply.content_length);
  for (uint32_t index = 0; index < reply.content_length; ++index)
    output[kReplyHeaderSize + index] = reply.content[index];
  *length = encoded_length;
  return FileProtocolStatus::kOk;
}

FileProtocolStatus DecodeFileReply(const uint8_t* input, uint32_t length,
                                   FileReplyMessage* reply) {
  if (input == nullptr || reply == nullptr || length < kReplyHeaderSize ||
      length > kMaximumFileMessageSize || !ValidFileStatus(static_cast<FileStatus>(input[0])))
    return FileProtocolStatus::kMalformed;
  const uint32_t content_length = input[5];
  if (content_length > kMaximumFileProtocolPayload ||
      length != kReplyHeaderSize + content_length)
    return FileProtocolStatus::kMalformed;
  *reply = FileReplyMessage{};
  reply->status = static_cast<FileStatus>(input[0]);
  reply->file = Read32(input + 1);
  reply->content_length = content_length;
  for (uint32_t index = 0; index < content_length; ++index)
    reply->content[index] = input[kReplyHeaderSize + index];
  return FileProtocolStatus::kOk;
}

}  // namespace ooos
