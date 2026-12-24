#include "ooos/discovery_service.h"

namespace ooos {

void DiscoveryService::Initialize(ServiceRegistry* registry,
                                  EndpointTable* endpoints) {
  registry_ = registry;
  endpoints_ = endpoints;
}

DiscoveryProtocolStatus DiscoveryService::Handle(const uint8_t* input,
                                                 uint32_t input_length,
                                                 uint8_t* output,
                                                 uint32_t output_capacity,
                                                 uint32_t* output_length,
                                                 ObjectId caller) {
  if (registry_ == nullptr || endpoints_ == nullptr)
    return DiscoveryProtocolStatus::kInvalidRequest;
  DiscoveryRequestMessage request{};
  if (DecodeDiscoveryRequest(input, input_length, &request) !=
      DiscoveryProtocolStatus::kOk) {
    return DiscoveryProtocolStatus::kMalformed;
  }
  DiscoveryReplyMessage reply{};
  reply.version = kDiscoveryProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = ServiceStatus::kNotFound;
  reply.endpoint = 0;

  EndpointId endpoint = 0;
  ServiceStatus status = ServiceStatus::kNotFound;
  if (request.request == DiscoveryRequest::kLookup) {
    status = registry_->LookupEndpoint(request.name, &endpoint);
    if (status == ServiceStatus::kOk) {
      bool public_endpoint = false;
      if (endpoints_->Access(endpoint, &public_endpoint) != MessageStatus::kOk) {
        status = ServiceStatus::kNotFound;
      } else if (!public_endpoint) {
        status = ServiceStatus::kPermissionDenied;
      }
    }
  } else if (caller != 0 &&
             request.request == DiscoveryRequest::kUnregister) {
    ServiceId service = 0;
    ObjectId registered_owner = 0;
    status = registry_->Lookup(request.name, &service);
    if (status == ServiceStatus::kOk) {
      status = registry_->Get(service, caller, &registered_owner, &endpoint);
      if (status == ServiceStatus::kOk)
        status = registry_->Unregister(service, caller);
    }
  } else if (caller != 0) {
    ObjectId endpoint_owner = 0;
    bool public_endpoint = false;
    if (endpoints_->Owner(request.service_endpoint, &endpoint_owner) !=
            MessageStatus::kOk ||
        endpoint_owner != caller ||
        endpoints_->Access(request.service_endpoint, &public_endpoint) !=
            MessageStatus::kOk ||
        !public_endpoint) {
      status = ServiceStatus::kPermissionDenied;
    } else {
      ServiceId service = 0;
      status = registry_->Register(request.name, caller,
                                   request.service_endpoint, &service);
      if (status == ServiceStatus::kOk) endpoint = request.service_endpoint;
    }
  } else {
    status = ServiceStatus::kPermissionDenied;
  }
  if (status != ServiceStatus::kOk) {
    reply.status = status;
  } else {
    reply.status = ServiceStatus::kOk;
    reply.endpoint = endpoint;
  }
  return EncodeDiscoveryReply(reply, output, output_capacity, output_length);
}

DiscoveryProtocolStatus DiscoveryService::Dispatch(EndpointTable* endpoints,
                                                   EndpointId service_endpoint,
                                                   ObjectId owner,
                                                   WakeList* wakes) {
  if (endpoints == nullptr || registry_ == nullptr ||
      endpoints_ == nullptr) {
    return DiscoveryProtocolStatus::kInvalidRequest;
  }
  uint8_t request_wire[kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  ObjectId sender = 0;
  if (endpoints->ReceiveFitting(service_endpoint, owner, request_wire,
                                sizeof(request_wire), &request_length,
                                &sender) != MessageStatus::kOk) {
    return DiscoveryProtocolStatus::kInvalidRequest;
  }
  uint8_t reply_wire[kMaximumDiscoveryMessageSize]{};
  uint32_t reply_length = 0;
  const DiscoveryProtocolStatus status =
      Handle(request_wire, request_length, reply_wire, sizeof(reply_wire),
             &reply_length, sender);
  if (status != DiscoveryProtocolStatus::kOk) return status;
  DiscoveryRequestMessage request{};
  if (DecodeDiscoveryRequest(request_wire, request_length, &request) !=
      DiscoveryProtocolStatus::kOk) {
    return DiscoveryProtocolStatus::kInvalidRequest;
  }
  // A bad or closed reply endpoint is a client error, not a service failure.
  (void)endpoints->Send(request.reply_endpoint, owner, reply_wire,
                        reply_length, wakes);
  return DiscoveryProtocolStatus::kOk;
}

}  // namespace ooos
