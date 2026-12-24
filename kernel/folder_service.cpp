#include "ooos/folder_service.h"

namespace ooos {

void FolderService::Initialize(VirtualFileSystem* filesystem,
                               ServiceRegistry* registry) {
  filesystem_ = filesystem;
  registry_ = registry;
}

void FolderService::FillRoute(ServiceId service, FolderReplyMessage* reply) const {
  if (reply == nullptr || service == 0) return;
  reply->service = service;
  if (registry_ == nullptr) return;
  EndpointId endpoint = 0;
  if (registry_->LookupEndpointForService(service, &endpoint) ==
      ServiceStatus::kOk) {
    reply->endpoint = endpoint;
  } else {
    reply->status = ServiceStatus::kInvalidMount;
    reply->folder = 0;
    reply->service = 0;
    reply->endpoint = 0;
  }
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
      if (reply.status == ServiceStatus::kOk) {
        ServiceId mounted = 0;
        if (filesystem_->FolderService(reply.folder, &mounted) ==
            ServiceStatus::kOk)
          FillRoute(mounted, &reply);
      }
      break;
    case FolderRequest::kLookup:
      reply.status = filesystem_->LookupChild(request.folder, request.name,
                                               &reply.folder);
      if (reply.status == ServiceStatus::kOk) {
        ServiceId mounted = 0;
        if (filesystem_->FolderService(reply.folder, &mounted) ==
            ServiceStatus::kOk)
          FillRoute(mounted, &reply);
      }
      break;
    case FolderRequest::kMount: {
      uint32_t instance_id = 0;
      reply.status = filesystem_->MountFolder(
          request.folder, request.service, request.parameters,
          request.parameter_length, &instance_id);
      reply.folder = request.folder;
      if (reply.status == ServiceStatus::kOk)
        FillRoute(request.service, &reply);
      break;
    }
    case FolderRequest::kLookupPath: {
      ServiceId mounted = 0;
      reply.status = filesystem_->ResolvePath(request.folder, request.name,
                                               &reply.folder, &mounted);
      if (reply.status == ServiceStatus::kOk && mounted != 0)
        FillRoute(mounted, &reply);
      break;
    }
  }
  return EncodeFolderReply(reply, output, output_capacity, output_length);
}

FolderProtocolStatus FolderService::Dispatch(EndpointTable* endpoints,
                                             EndpointId service_endpoint,
                                             ObjectId owner, WakeList* wakes) {
  if (endpoints == nullptr || filesystem_ == nullptr) {
    return FolderProtocolStatus::kInvalidRequest;
  }
  uint8_t request_wire[kMaximumFolderMessageSize]{};
  uint32_t request_length = 0;
  if (endpoints->ReceiveFitting(service_endpoint, owner, request_wire,
                                sizeof(request_wire), &request_length,
                                nullptr) != MessageStatus::kOk) {
    return FolderProtocolStatus::kInvalidRequest;
  }
  uint8_t reply_wire[kMaximumFolderMessageSize]{};
  uint32_t reply_length = 0;
  const FolderProtocolStatus status =
      Handle(request_wire, request_length, reply_wire, sizeof(reply_wire),
             &reply_length);
  if (status != FolderProtocolStatus::kOk) return status;
  FolderRequestMessage request{};
  if (DecodeFolderRequest(request_wire, request_length, &request) !=
      FolderProtocolStatus::kOk) {
    return FolderProtocolStatus::kInvalidRequest;
  }
  // A bad or closed reply endpoint is a client error, not a service failure.
  (void)endpoints->Send(request.reply_endpoint, owner, reply_wire,
                        reply_length, wakes);
  return FolderProtocolStatus::kOk;
}

}  // namespace ooos
