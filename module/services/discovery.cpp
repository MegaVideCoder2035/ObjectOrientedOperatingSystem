#include <stdint.h>

#include "ooos/discovery_protocol.h"
#include "ooos/discovery_registry.h"
#include "ooos/kernel_event_protocol.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceiveWithSender = 10;
constexpr uint64_t kClose = 6;
constexpr uint64_t kOpenSendHandleWithOwner = 11;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kStartupInfoVersion = 2;
constexpr uint32_t kStartupHandlesOffset = 12;
// Process ID 1 is the kernel root process. It may publish services whose
// endpoints are owned by supervised kernel bootstrap processes.
constexpr uint32_t kKernelRootProcessId = 1;

ooos::module::DiscoveryRegistry g_registry;

uint64_t Call(uint64_t number, uint64_t first = 0, uint64_t second = 0,
              uint64_t third = 0, uint64_t fourth = 0, uint64_t fifth = 0) {
  register uint64_t r10 __asm__("r10") = fourth;
  register uint64_t r8 __asm__("r8") = fifth;
  __asm__ volatile("int $0x80"
                   : "+a"(number)
                   : "D"(first), "S"(second), "d"(third), "r"(r10),
                     "r"(r8)
                   : "memory");
  return number;
}

uint32_t Read32(const uint8_t* bytes) {
  return static_cast<uint32_t>(bytes[0]) |
         (static_cast<uint32_t>(bytes[1]) << 8) |
         (static_cast<uint32_t>(bytes[2]) << 16) |
         (static_cast<uint32_t>(bytes[3]) << 24);
}

[[noreturn]] void Fail() {
  for (;;) __asm__ volatile("ud2");
}

bool OpenPublicEndpoint(uint32_t endpoint, uint32_t* handle,
                        uint64_t* endpoint_owner) {
  return endpoint != 0 &&
         Call(kOpenSendHandleWithOwner, endpoint,
              reinterpret_cast<uint64_t>(handle),
              reinterpret_cast<uint64_t>(endpoint_owner)) == 0;
}

void Reply(uint64_t sender, const ooos::DiscoveryRequestMessage& request,
           ooos::ServiceStatus status, uint32_t endpoint) {
  uint32_t reply_send = kInvalidHandle;
  uint64_t reply_owner = 0;
  if (!OpenPublicEndpoint(request.reply_endpoint, &reply_send, &reply_owner) ||
      reply_owner != sender) {
    if (reply_send != kInvalidHandle) (void)Call(kClose, reply_send);
    return;
  }

  const ooos::DiscoveryReplyMessage reply{
      status, endpoint, ooos::kDiscoveryProtocolVersion, request.request_id};
  uint8_t wire[10]{};
  uint32_t length = 0;
  if (ooos::EncodeDiscoveryReply(reply, wire, sizeof(wire), &length) ==
      ooos::DiscoveryProtocolStatus::kOk) {
    (void)Call(kSend, reply_send, reinterpret_cast<uint64_t>(wire), length);
  }
  (void)Call(kClose, reply_send);
}

ooos::ServiceStatus ToServiceStatus(
    ooos::module::DiscoveryRegistryStatus status) {
  switch (status) {
    case ooos::module::DiscoveryRegistryStatus::kOk:
      return ooos::ServiceStatus::kOk;
    case ooos::module::DiscoveryRegistryStatus::kInvalidName:
      return ooos::ServiceStatus::kInvalidName;
    case ooos::module::DiscoveryRegistryStatus::kNotFound:
      return ooos::ServiceStatus::kNotFound;
    case ooos::module::DiscoveryRegistryStatus::kAlreadyRegistered:
      return ooos::ServiceStatus::kAlreadyRegistered;
    case ooos::module::DiscoveryRegistryStatus::kTableFull:
      return ooos::ServiceStatus::kTableFull;
    case ooos::module::DiscoveryRegistryStatus::kPermissionDenied:
      return ooos::ServiceStatus::kPermissionDenied;
  }
  return ooos::ServiceStatus::kInvalidName;
}

void HandleRequest(const uint8_t* wire, uint32_t length, uint64_t sender) {
  ooos::core::KernelEventView event{};
  if (ooos::core::DecodeKernelEvent(wire, length, &event)) {
    ooos::core::ProcessExitedEvent exit_event{};
    if (sender == kKernelRootProcessId &&
        event.kind == ooos::core::KernelEventKind::kProcessExited &&
        ooos::core::DecodeProcessExitedPayload(event.payload,
                                                event.payload_bytes,
                                                &exit_event)) {
      (void)g_registry.RemoveOwner(exit_event.process_id);
    }
    return;
  }

  ooos::DiscoveryRequestMessage request{};
  if (ooos::DecodeDiscoveryRequest(wire, length, &request) !=
      ooos::DiscoveryProtocolStatus::kOk) {
    return;
  }

  ooos::ServiceStatus status = ooos::ServiceStatus::kNotFound;
  uint32_t endpoint = 0;
  if (request.request == ooos::DiscoveryRequest::kLookup) {
    uint32_t owner = 0;
    status = ToServiceStatus(g_registry.Lookup(request.name, &endpoint, &owner));
    if (status == ooos::ServiceStatus::kOk) {
      uint32_t send_handle = kInvalidHandle;
      uint64_t live_owner = 0;
      if (!OpenPublicEndpoint(endpoint, &send_handle, &live_owner) ||
          live_owner != owner) {
        if (send_handle != kInvalidHandle) (void)Call(kClose, send_handle);
        (void)g_registry.Unregister(request.name, owner);
        status = ooos::ServiceStatus::kNotFound;
        endpoint = 0;
      } else {
        (void)Call(kClose, send_handle);
      }
    }
  } else if (request.request == ooos::DiscoveryRequest::kRegister) {
    uint32_t send_handle = kInvalidHandle;
    uint64_t endpoint_owner = 0;
    if (!OpenPublicEndpoint(request.service_endpoint, &send_handle,
                            &endpoint_owner) ||
        endpoint_owner > 0xFFFFFFFFu ||
        (endpoint_owner != sender && sender != kKernelRootProcessId)) {
      if (send_handle != kInvalidHandle) (void)Call(kClose, send_handle);
      status = ooos::ServiceStatus::kPermissionDenied;
    } else {
      (void)Call(kClose, send_handle);
      status = ToServiceStatus(g_registry.Register(
          request.name, static_cast<uint32_t>(endpoint_owner),
          request.service_endpoint));
      if (status == ooos::ServiceStatus::kOk)
        endpoint = request.service_endpoint;
    }
  } else if (request.request == ooos::DiscoveryRequest::kUnregister) {
    status = sender > 0xFFFFFFFFu
                 ? ooos::ServiceStatus::kPermissionDenied
                 : ToServiceStatus(g_registry.Unregister(
                       request.name, static_cast<uint32_t>(sender), &endpoint));
  }
  Reply(sender, request, status, endpoint);
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  const uint32_t startup_version =
      startup_info == nullptr ? 0 : Read32(startup_info);
  if (startup_info == nullptr ||
      (startup_version != kStartupInfoVersion && startup_version != 3) ||
      Read32(startup_info + 4) == 0) {
    Fail();
  }
  const uint32_t receive_handle =
      Read32(startup_info + kStartupHandlesOffset);
  g_registry.Initialize();

  uint8_t wire[ooos::kMaximumDiscoveryMessageSize]{};
  for (;;) {
    uint32_t length = 0;
    uint64_t sender = 0;
    const uint64_t status = Call(
        kReceiveWithSender, receive_handle, reinterpret_cast<uint64_t>(wire),
        sizeof(wire), reinterpret_cast<uint64_t>(&length),
        reinterpret_cast<uint64_t>(&sender));
    if (status != 0) Fail();
    HandleRequest(wire, length, sender);
  }
}
