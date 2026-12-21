#include "ooos/folder_service.h"

namespace ooos {

void FolderService::Initialize(VirtualFileSystem* filesystem) {
  filesystem_ = filesystem;
}

FolderProtocolStatus FolderService::Handle(const uint8_t* input,
                                           uint32_t input_length,
                                           uint8_t* output,
                                           uint32_t output_capacity,
                                           uint32_t* output_length) {
  if (filesystem_ == nullptr) return FolderProtocolStatus::kInvalidRequest;
  FolderRequestMessage request{};
  if (DecodeFolderRequest(input, input_length, &request) !=
      FolderProtocolStatus::kOk) {
    return FolderProtocolStatus::kMalformed;
  }
  FolderReplyMessage reply{};
  reply.version = kFolderProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = ServiceStatus::kInvalidMount;
  switch (request.request) {
    case FolderRequest::kCreate:
      reply.status = filesystem_->CreateFolder(request.folder, request.name,
                                                &reply.folder);
      break;
    case FolderRequest::kLookup:
      reply.status = filesystem_->LookupChild(request.folder, request.name,
                                               &reply.folder);
      break;
    case FolderRequest::kMount:
      reply.status = filesystem_->MountFolder(request.folder, request.service);
      reply.folder = request.folder;
      break;
  }
  return EncodeFolderReply(reply, output, output_capacity, output_length);
}

FolderProtocolStatus FolderService::Dispatch(EndpointTable* endpoints,
                                             EndpointId service_endpoint,
                                             ObjectId owner) {
  if (endpoints == nullptr || filesystem_ == nullptr) {
    return FolderProtocolStatus::kInvalidRequest;
  }
  Message message{};
  if (endpoints->Receive(service_endpoint, owner, &message) !=
      MessageStatus::kOk) {
    return FolderProtocolStatus::kInvalidRequest;
  }
  uint8_t reply_wire[kMaximumFolderMessageSize]{};
  uint32_t reply_length = 0;
  const FolderProtocolStatus status =
      Handle(message.bytes, message.length, reply_wire, sizeof(reply_wire),
             &reply_length);
  if (status != FolderProtocolStatus::kOk) return status;
  FolderRequestMessage request{};
  if (DecodeFolderRequest(message.bytes, message.length, &request) !=
      FolderProtocolStatus::kOk) {
    return FolderProtocolStatus::kInvalidRequest;
  }
  if (endpoints->Send(request.reply_endpoint, owner, reply_wire, reply_length) !=
      MessageStatus::kOk) {
    return FolderProtocolStatus::kInvalidRequest;
  }
  return FolderProtocolStatus::kOk;
}

}  // namespace ooos
