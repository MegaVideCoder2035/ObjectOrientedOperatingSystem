#include "ooos/folder_protocol.h"

namespace ooos {
namespace {

constexpr uint32_t kRequestHeaderSize = 14;
constexpr uint32_t kReplySize = 5;

bool ValidRequest(FolderRequest request) {
  const uint8_t value = static_cast<uint8_t>(request);
  return value >= static_cast<uint8_t>(FolderRequest::kCreate) &&
         value <= static_cast<uint8_t>(FolderRequest::kMount);
}

bool ValidServiceStatus(ServiceStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(ServiceStatus::kInvalidMount);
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

FolderProtocolStatus EncodeFolderRequest(const FolderRequestMessage& request,
                                          uint8_t* output, uint32_t capacity,
                                          uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidRequest(request.request) ||
      request.name_length == 0 || request.name_length > kMaximumFolderName)
    return FolderProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kRequestHeaderSize + request.name_length;
  if (capacity < encoded_length || encoded_length > kMaximumFolderMessageSize)
    return FolderProtocolStatus::kBufferTooSmall;
  output[0] = static_cast<uint8_t>(request.request);
  Write32(output + 1, request.folder);
  Write32(output + 5, request.service);
  Write32(output + 9, request.reply_endpoint);
  output[13] = static_cast<uint8_t>(request.name_length);
  for (uint32_t index = 0; index < request.name_length; ++index)
    output[kRequestHeaderSize + index] =
        static_cast<uint8_t>(request.name[index]);
  *length = encoded_length;
  return FolderProtocolStatus::kOk;
}

FolderProtocolStatus DecodeFolderRequest(const uint8_t* input, uint32_t length,
                                          FolderRequestMessage* request) {
  if (input == nullptr || request == nullptr || length < kRequestHeaderSize ||
      length > kMaximumFolderMessageSize || !ValidRequest(static_cast<FolderRequest>(input[0])))
    return FolderProtocolStatus::kMalformed;
  const uint32_t name_length = input[13];
  if (name_length == 0 || name_length > kMaximumFolderName ||
      length != kRequestHeaderSize + name_length)
    return FolderProtocolStatus::kMalformed;
  *request = FolderRequestMessage{};
  request->request = static_cast<FolderRequest>(input[0]);
  request->folder = Read32(input + 1);
  request->service = Read32(input + 5);
  request->reply_endpoint = Read32(input + 9);
  request->name_length = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    request->name[index] = static_cast<char>(input[kRequestHeaderSize + index]);
  request->name[name_length] = '\0';
  return FolderProtocolStatus::kOk;
}

FolderProtocolStatus EncodeFolderReply(const FolderReplyMessage& reply,
                                        uint8_t* output, uint32_t capacity,
                                        uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidServiceStatus(reply.status))
    return FolderProtocolStatus::kInvalidRequest;
  if (capacity < kReplySize) return FolderProtocolStatus::kBufferTooSmall;
  output[0] = static_cast<uint8_t>(reply.status);
  Write32(output + 1, reply.folder);
  *length = kReplySize;
  return FolderProtocolStatus::kOk;
}

FolderProtocolStatus DecodeFolderReply(const uint8_t* input, uint32_t length,
                                        FolderReplyMessage* reply) {
  if (input == nullptr || reply == nullptr || length != kReplySize ||
      !ValidServiceStatus(static_cast<ServiceStatus>(input[0])))
    return FolderProtocolStatus::kMalformed;
  reply->status = static_cast<ServiceStatus>(input[0]);
  reply->folder = Read32(input + 1);
  return FolderProtocolStatus::kOk;
}

}  // namespace ooos
