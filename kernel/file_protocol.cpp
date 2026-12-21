#include "ooos/file_protocol.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

constexpr uint32_t kHeaderSize = 15;
constexpr uint32_t kReplyHeaderSize = 11;

bool ValidRequest(FileRequest request) {
  const uint8_t value = static_cast<uint8_t>(request);
  return value >= static_cast<uint8_t>(FileRequest::kCreate) &&
         value <= static_cast<uint8_t>(FileRequest::kWrite);
}

bool ValidFileStatus(FileStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(FileStatus::kInvalidContent);
}

}  // namespace

FileProtocolStatus EncodeFileRequest(const FileRequestMessage& request,
                                     uint8_t* output, uint32_t capacity,
                                     uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      request.version != kFileProtocolVersion ||
      !ValidRequest(request.request) ||
      request.payload_length > kMaximumFileProtocolPayload)
    return FileProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kHeaderSize + request.payload_length;
  if (capacity < encoded_length || encoded_length > kMaximumFileMessageSize)
    return FileProtocolStatus::kBufferTooSmall;
  output[0] = request.version;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.request);
  wire::Write32(output + 6, request.object);
  wire::Write32(output + 10, request.reply_endpoint);
  output[14] = static_cast<uint8_t>(request.payload_length);
  for (uint32_t index = 0; index < request.payload_length; ++index)
    output[kHeaderSize + index] = request.payload[index];
  *length = encoded_length;
  return FileProtocolStatus::kOk;
}

FileProtocolStatus DecodeFileRequest(const uint8_t* input, uint32_t length,
                                     FileRequestMessage* request) {
  if (input == nullptr || request == nullptr || length < kHeaderSize ||
      length > kMaximumFileMessageSize ||
      input[0] != kFileProtocolVersion ||
      !ValidRequest(static_cast<FileRequest>(input[5])))
    return FileProtocolStatus::kMalformed;
  const uint32_t payload_length = input[14];
  if (payload_length > kMaximumFileProtocolPayload ||
      length != kHeaderSize + payload_length)
    return FileProtocolStatus::kMalformed;
  *request = FileRequestMessage{};
  request->version = input[0];
  request->request_id = wire::Read32(input + 1);
  request->request = static_cast<FileRequest>(input[5]);
  request->object = wire::Read32(input + 6);
  request->reply_endpoint = wire::Read32(input + 10);
  request->payload_length = payload_length;
  for (uint32_t index = 0; index < payload_length; ++index)
    request->payload[index] = input[kHeaderSize + index];
  return FileProtocolStatus::kOk;
}

FileProtocolStatus EncodeFileReply(const FileReplyMessage& reply, uint8_t* output,
                                   uint32_t capacity, uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      reply.version != kFileProtocolVersion ||
      !ValidFileStatus(reply.status) ||
      reply.content_length > kMaximumFileProtocolPayload)
    return FileProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kReplyHeaderSize + reply.content_length;
  if (capacity < encoded_length || encoded_length > kMaximumFileMessageSize)
    return FileProtocolStatus::kBufferTooSmall;
  output[0] = reply.version;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  wire::Write32(output + 6, reply.file);
  output[10] = static_cast<uint8_t>(reply.content_length);
  for (uint32_t index = 0; index < reply.content_length; ++index)
    output[kReplyHeaderSize + index] = reply.content[index];
  *length = encoded_length;
  return FileProtocolStatus::kOk;
}

FileProtocolStatus DecodeFileReply(const uint8_t* input, uint32_t length,
                                   FileReplyMessage* reply) {
  if (input == nullptr || reply == nullptr || length < kReplyHeaderSize ||
      length > kMaximumFileMessageSize ||
      input[0] != kFileProtocolVersion ||
      !ValidFileStatus(static_cast<FileStatus>(input[5])))
    return FileProtocolStatus::kMalformed;
  const uint32_t content_length = input[10];
  if (content_length > kMaximumFileProtocolPayload ||
      length != kReplyHeaderSize + content_length)
    return FileProtocolStatus::kMalformed;
  *reply = FileReplyMessage{};
  reply->version = input[0];
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<FileStatus>(input[5]);
  reply->file = wire::Read32(input + 6);
  reply->content_length = content_length;
  for (uint32_t index = 0; index < content_length; ++index)
    reply->content[index] = input[kReplyHeaderSize + index];
  return FileProtocolStatus::kOk;
}

}  // namespace ooos
