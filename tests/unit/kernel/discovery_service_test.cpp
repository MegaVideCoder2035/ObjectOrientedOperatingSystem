#include <cstdint>
#include <cstdlib>

#include "ooos/discovery_service.h"
#include "ooos/message.h"
#include "ooos/service.h"
#include "test_harness.h"

namespace {

using ooos::DecodeDiscoveryReply;
using ooos::DecodeDiscoveryRequest;
using ooos::DiscoveryProtocolStatus;
using ooos::DiscoveryReplyMessage;
using ooos::DiscoveryRequest;
using ooos::DiscoveryRequestMessage;
using ooos::DiscoveryService;
using ooos::EncodeDiscoveryRequest;
using ooos::EndpointId;
using ooos::EndpointTable;
using ooos::MessageMemory;
using ooos::MessageStatus;
using ooos::ObjectId;
using ooos::ServiceRegistry;
using ooos::ServiceStatus;
using ooos::kDiscoveryProtocolVersion;
using ooos::kMaximumDiscoveryMessageSize;
using ooos::kMaximumServiceName;

struct TestAllocator {
  uint32_t allocations;
  uint32_t frees;
};

void* TestAllocate(void* context, uint64_t size) {
  TestAllocator* allocator = static_cast<TestAllocator*>(context);
  void* memory = std::malloc(static_cast<size_t>(size));
  if (memory == nullptr) return nullptr;
  ++allocator->allocations;
  return memory;
}

void TestFree(void* context, void* memory, uint64_t size) {
  (void)size;
  TestAllocator* allocator = static_cast<TestAllocator*>(context);
  ++allocator->frees;
  std::free(memory);
}

DiscoveryRequestMessage LookupRequest(const char* name, uint32_t request_id,
                                      uint32_t reply_endpoint) {
  DiscoveryRequestMessage request{};
  request.version = kDiscoveryProtocolVersion;
  request.request_id = request_id;
  request.request = DiscoveryRequest::kLookup;
  request.reply_endpoint = reply_endpoint;
  uint32_t length = 0;
  while (name[length] != '\0' && length < kMaximumServiceName) ++length;
  request.name_length = length;
  for (uint32_t index = 0; index < length; ++index)
    request.name[index] = name[index];
  return request;
}

int LookupStatuses() {
  TestAllocator allocator{0, 0};
  EndpointTable endpoints;
  endpoints.Initialize(MessageMemory{&allocator, TestAllocate, TestFree});
  ServiceRegistry registry;
  registry.Initialize();
  DiscoveryService service;
  service.Initialize(&registry, &endpoints);

  EndpointId public_endpoint = 0;
  EndpointId private_endpoint = 0;
  EndpointId closed_endpoint = 0;
  OOOS_CHECK(endpoints.Create(2, true, &public_endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoints.Create(3, false, &private_endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.Create(4, true, &closed_endpoint) == MessageStatus::kOk);
  OOOS_CHECK(registry.Register("folder", 2, public_endpoint, nullptr) !=
             ServiceStatus::kOk);
  ooos::ServiceId id = 0;
  OOOS_CHECK(registry.Register("folder", 2, public_endpoint, &id) ==
             ServiceStatus::kOk);
  OOOS_CHECK(registry.Register("private", 3, private_endpoint, &id) ==
             ServiceStatus::kOk);
  OOOS_CHECK(registry.Register("closed", 4, closed_endpoint, &id) ==
             ServiceStatus::kOk);
  OOOS_CHECK(endpoints.Close(closed_endpoint, 4) == MessageStatus::kOk);

  uint8_t request_wire[kMaximumDiscoveryMessageSize] = {};
  uint32_t request_length = 0;
  DiscoveryRequestMessage request = LookupRequest("folder", 77, 0);
  OOOS_CHECK(EncodeDiscoveryRequest(request, request_wire,
                                    sizeof(request_wire), &request_length) ==
             DiscoveryProtocolStatus::kOk);
  uint8_t reply_wire[kMaximumDiscoveryMessageSize] = {};
  uint32_t reply_length = 0;
  OOOS_CHECK(service.Handle(request_wire, request_length, reply_wire,
                            sizeof(reply_wire), &reply_length) ==
             DiscoveryProtocolStatus::kOk);
  DiscoveryReplyMessage reply{};
  OOOS_CHECK(DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(reply.version == kDiscoveryProtocolVersion);
  OOOS_CHECK(reply.request_id == 77);
  OOOS_CHECK(reply.status == ServiceStatus::kOk);
  OOOS_CHECK(reply.endpoint == public_endpoint);

  // A service with a non-public endpoint is hidden from user clients.
  request = LookupRequest("private", 78, 0);
  OOOS_CHECK(EncodeDiscoveryRequest(request, request_wire,
                                    sizeof(request_wire), &request_length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(service.Handle(request_wire, request_length, reply_wire,
                            sizeof(reply_wire), &reply_length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(reply.request_id == 78);
  OOOS_CHECK(reply.status == ServiceStatus::kPermissionDenied);
  OOOS_CHECK(reply.endpoint == 0);

  // A closed service endpoint is reported as not found.
  request = LookupRequest("closed", 79, 0);
  OOOS_CHECK(EncodeDiscoveryRequest(request, request_wire,
                                    sizeof(request_wire), &request_length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(service.Handle(request_wire, request_length, reply_wire,
                            sizeof(reply_wire), &reply_length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(reply.status == ServiceStatus::kNotFound);

  request = LookupRequest("missing", 80, 0);
  OOOS_CHECK(EncodeDiscoveryRequest(request, request_wire,
                                    sizeof(request_wire), &request_length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(service.Handle(request_wire, request_length, reply_wire,
                            sizeof(reply_wire), &reply_length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(reply.status == ServiceStatus::kNotFound);

  // Malformed requests are rejected.
  OOOS_CHECK(service.Handle(request_wire, 2, reply_wire, sizeof(reply_wire),
                            &reply_length) ==
             DiscoveryProtocolStatus::kMalformed);

  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int DispatchThroughEndpoint() {
  TestAllocator allocator{0, 0};
  EndpointTable endpoints;
  endpoints.Initialize(MessageMemory{&allocator, TestAllocate, TestFree});
  ServiceRegistry registry;
  registry.Initialize();
  DiscoveryService service;
  service.Initialize(&registry, &endpoints);

  EndpointId service_endpoint = 0;
  EndpointId reply_endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, true, &service_endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoints.Create(7, true, &reply_endpoint) == MessageStatus::kOk);
  ooos::ServiceId id = 0;
  OOOS_CHECK(registry.Register("native-fs", 1, service_endpoint, &id) ==
             ServiceStatus::kOk);

  uint8_t request_wire[kMaximumDiscoveryMessageSize] = {};
  uint32_t request_length = 0;
  const DiscoveryRequestMessage request =
      LookupRequest("native-fs", 55, reply_endpoint);
  OOOS_CHECK(EncodeDiscoveryRequest(request, request_wire,
                                    sizeof(request_wire), &request_length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(service_endpoint, 7, request_wire,
                            request_length) == MessageStatus::kOk);
  OOOS_CHECK(service.Dispatch(&endpoints, service_endpoint, 1) ==
             DiscoveryProtocolStatus::kOk);

  uint8_t reply_wire[kMaximumDiscoveryMessageSize] = {};
  uint32_t reply_length = 0;
  DiscoveryReplyMessage reply{};
  OOOS_CHECK(endpoints.Receive(reply_endpoint, 7, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(reply.request_id == 55);
  OOOS_CHECK(reply.status == ServiceStatus::kOk);
  OOOS_CHECK(reply.endpoint == service_endpoint);

  // Dispatch on an empty endpoint reports that no request is available.
  OOOS_CHECK(service.Dispatch(&endpoints, service_endpoint, 1) ==
             DiscoveryProtocolStatus::kInvalidRequest);

  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"discovery_service.lookup_statuses", LookupStatuses},
      {"discovery_service.dispatch_through_endpoint", DispatchThroughEndpoint},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
