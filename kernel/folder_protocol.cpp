#include "ooos/folder_protocol.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

constexpr uint32_t kReplySize = 18;

bool ValidRequest(FolderRequest request) {
  const uint8_t value = static_cast<uint8_t>(request);
  return value >= static_cast<uint8_t>(FolderRequest::kCreate) &&
         value <= static_cast<uint8_t>(FolderRequest::kLookupPath);
}

bool ValidNameLength(FolderRequest request, uint32_t length) {
  if (request == FolderRequest::kMount) return length == 0;
  if (length == 0) return false;
  if (request == FolderRequest::kLookupPath)
    return length <= kMaximumFolderPath;
  return length <= kMaximumFolderName;
}

bool ValidServiceStatus(ServiceStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(ServiceStatus::kInvalidMount);
}

}  // namespace

FolderProtocolStatus EncodeFolderRequest(const FolderRequestMessage& request,
                                          uint8_t* output, uint32_t capacity,
                                          uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      request.version != kFolderProtocolVersion ||
      !ValidRequest(request.request) ||
      !ValidNameLength(request.request, request.name_length) ||
      request.parameter_length > kMaximumFolderMountParameterBytes ||
      (request.request != FolderRequest::kMount &&
       request.parameter_length != 0))
    return FolderProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kFolderRequestHeaderBytes + request.name_length +
                                  request.parameter_length;
  if (capacity < encoded_length || encoded_length > kMaximumFolderMessageSize)
    return FolderProtocolStatus::kBufferTooSmall;
  output[0] = request.version;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.request);
  wire::Write32(output + 6, request.folder);
  wire::Write32(output + 10, request.service);
  wire::Write32(output + 14, request.reply_endpoint);
  output[18] = static_cast<uint8_t>(request.name_length);
  output[19] = static_cast<uint8_t>(request.parameter_length);
  for (uint32_t index = 0; index < request.name_length; ++index)
    output[kFolderRequestHeaderBytes + index] =
        static_cast<uint8_t>(request.name[index]);
  for (uint32_t index = 0; index < request.parameter_length; ++index)
    output[kFolderRequestHeaderBytes + request.name_length + index] =
        request.parameters[index];
  *length = encoded_length;
  return FolderProtocolStatus::kOk;
}

FolderProtocolStatus DecodeFolderRequest(const uint8_t* input, uint32_t length,
                                          FolderRequestMessage* request) {
  if (input == nullptr || request == nullptr ||
      length < kFolderRequestHeaderBytes ||
      length > kMaximumFolderMessageSize ||
      input[0] != kFolderProtocolVersion ||
      !ValidRequest(static_cast<FolderRequest>(input[5])))
    return FolderProtocolStatus::kMalformed;
  const FolderRequest decoded_request = static_cast<FolderRequest>(input[5]);
  const uint32_t name_length = input[18];
  const uint32_t parameter_length = input[19];
  if (!ValidNameLength(decoded_request, name_length) ||
      parameter_length > kMaximumFolderMountParameterBytes ||
      (decoded_request != FolderRequest::kMount && parameter_length != 0) ||
      length != kFolderRequestHeaderBytes + name_length + parameter_length)
    return FolderProtocolStatus::kMalformed;
  *request = FolderRequestMessage{};
  request->version = input[0];
  request->request_id = wire::Read32(input + 1);
  request->request = decoded_request;
  request->folder = wire::Read32(input + 6);
  request->service = wire::Read32(input + 10);
  request->reply_endpoint = wire::Read32(input + 14);
  request->name_length = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    request->name[index] =
        static_cast<char>(input[kFolderRequestHeaderBytes + index]);
  request->name[name_length] = '\0';
  request->parameter_length = parameter_length;
  for (uint32_t index = 0; index < parameter_length; ++index)
    request->parameters[index] =
        input[kFolderRequestHeaderBytes + name_length + index];
  return FolderProtocolStatus::kOk;
}

FolderProtocolStatus EncodeFolderReply(const FolderReplyMessage& reply,
                                        uint8_t* output, uint32_t capacity,
                                        uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      reply.version != kFolderProtocolVersion ||
      !ValidServiceStatus(reply.status))
    return FolderProtocolStatus::kInvalidRequest;
  if (capacity < kReplySize) return FolderProtocolStatus::kBufferTooSmall;
  output[0] = reply.version;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  wire::Write32(output + 6, reply.folder);
  wire::Write32(output + 10, reply.service);
  wire::Write32(output + 14, reply.endpoint);
  *length = kReplySize;
  return FolderProtocolStatus::kOk;
}

FolderProtocolStatus DecodeFolderReply(const uint8_t* input, uint32_t length,
                                        FolderReplyMessage* reply) {
  if (input == nullptr || reply == nullptr || length != kReplySize ||
      input[0] != kFolderProtocolVersion ||
      !ValidServiceStatus(static_cast<ServiceStatus>(input[5])))
    return FolderProtocolStatus::kMalformed;
  *reply = FolderReplyMessage{};
  reply->version = input[0];
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<ServiceStatus>(input[5]);
  reply->folder = wire::Read32(input + 6);
  reply->service = wire::Read32(input + 10);
  reply->endpoint = wire::Read32(input + 14);
  return FolderProtocolStatus::kOk;
}

}  // namespace ooos
