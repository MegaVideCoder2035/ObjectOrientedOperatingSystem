#include "ooos/file_service.h"

namespace ooos {

void FileService::Initialize(VirtualFileSystem* filesystem) {
  filesystem_ = filesystem;
}

FileProtocolStatus FileService::Handle(ObjectId requester, const uint8_t* input,
                                       uint32_t input_length, uint8_t* output,
                                       uint32_t output_capacity,
                                       uint32_t* output_length) {
  if (filesystem_ == nullptr || requester == 0)
    return FileProtocolStatus::kInvalidRequest;
  FileRequestMessage request{};
  if (DecodeFileRequest(input, input_length, &request) !=
      FileProtocolStatus::kOk)
    return FileProtocolStatus::kMalformed;
  FileReplyMessage reply{};
  reply.version = kFileProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = FileStatus::kInvalidContent;
  switch (request.request) {
    case FileRequest::kCreate: {
      if (request.payload_length == 0 ||
          request.payload_length > kMaximumFileName)
        reply.status = FileStatus::kInvalidName;
      else {
        char name[kMaximumFileName + 1]{};
        for (uint32_t index = 0; index < request.payload_length; ++index)
          name[index] = static_cast<char>(request.payload[index]);
        reply.status = filesystem_->CreateFile("/system/storage", name,
                                               requester, &reply.file);
      }
      break;
    }
    case FileRequest::kLookup: {
      char name[kMaximumFileName + 1]{};
      if (request.payload_length == 0 ||
          request.payload_length > kMaximumFileName) {
        reply.status = FileStatus::kInvalidName;
      } else {
        for (uint32_t index = 0; index < request.payload_length; ++index)
          name[index] = static_cast<char>(request.payload[index]);
        reply.status = filesystem_->LookupFile("/system/storage", name,
                                               &reply.file);
      }
      break;
    }
    case FileRequest::kRead:
      reply.status = filesystem_->ReadFile(
          request.object, requester, reply.content,
          kMaximumFileProtocolPayload, &reply.content_length);
      if (reply.status == FileStatus::kBufferTooSmall)
        reply.content_length = 0;
      break;
    case FileRequest::kWrite:
      reply.status = filesystem_->WriteFile(request.object, requester,
                                            request.payload,
                                            request.payload_length);
      break;
  }
  return EncodeFileReply(reply, output, output_capacity, output_length);
}

FileProtocolStatus FileService::Dispatch(EndpointTable* endpoints,
                                         EndpointId service_endpoint,
                                         ObjectId owner) {
  if (endpoints == nullptr || filesystem_ == nullptr) {
    return FileProtocolStatus::kInvalidRequest;
  }
  uint8_t request_wire[kMaximumFileMessageSize]{};
  uint32_t request_length = 0;
  ObjectId requester = 0;
  if (endpoints->Receive(service_endpoint, owner, request_wire,
                         sizeof(request_wire), &request_length,
                         &requester) != MessageStatus::kOk) {
    return FileProtocolStatus::kInvalidRequest;
  }
  uint8_t reply_wire[kMaximumFileMessageSize]{};
  uint32_t reply_length = 0;
  const FileProtocolStatus status =
      Handle(requester, request_wire, request_length, reply_wire,
             sizeof(reply_wire), &reply_length);
  if (status != FileProtocolStatus::kOk) return status;

  FileRequestMessage request{};
  if (DecodeFileRequest(request_wire, request_length, &request) !=
      FileProtocolStatus::kOk) {
    return FileProtocolStatus::kInvalidRequest;
  }
  if (endpoints->Send(request.reply_endpoint, owner, reply_wire, reply_length) !=
      MessageStatus::kOk) {
    return FileProtocolStatus::kInvalidRequest;
  }
  return FileProtocolStatus::kOk;
}

}  // namespace ooos
