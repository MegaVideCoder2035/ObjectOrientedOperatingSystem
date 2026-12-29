#include "ooos/terminal.h"

#include <limits.h>
#include <stdint.h>

#include "errno.h"
#include "ooos/discovery_protocol.h"
#include "ooos/native_syscall.h"
#include "ooos/user_syscall.h"
#include "ooos/virtual_terminal_protocol.h"

namespace ooos::userspace {
namespace {

constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kMaximumLookupAttempts = 16;
constexpr uint32_t kRequestIdBase = 0x4C494300u;

uint32_t g_discovery_endpoint = 0;
uint32_t g_terminal_send_handle = kInvalidHandle;
uint32_t g_reply_receive_handle = kInvalidHandle;
uint32_t g_reply_endpoint = 0;
uint64_t g_terminal_owner = 0;
uint32_t g_next_request_id = kRequestIdBase;

uint32_t NextRequestId() {
  const uint32_t request_id = g_next_request_id++;
  if (g_next_request_id == 0) g_next_request_id = kRequestIdBase;
  return request_id;
}

void DisconnectTerminal() {
  if (g_terminal_send_handle != kInvalidHandle)
    (void)NativeCall(module::NativeSyscall::kClose, g_terminal_send_handle);
  if (g_reply_receive_handle != kInvalidHandle)
    (void)NativeCall(module::NativeSyscall::kClose, g_reply_receive_handle);
  g_terminal_send_handle = kInvalidHandle;
  g_reply_receive_handle = kInvalidHandle;
  g_reply_endpoint = 0;
  g_terminal_owner = 0;
}

bool ConnectTerminal() {
  if (g_terminal_send_handle != kInvalidHandle &&
      g_reply_receive_handle != kInvalidHandle) {
    return true;
  }
  if (g_discovery_endpoint == 0) {
    errno = ENOSYS;
    return false;
  }

  uint32_t discovery_send_handle = kInvalidHandle;
  uint64_t discovery_owner = 0;
  if (NativeCall(module::NativeSyscall::kOpenSendHandleWithOwner,
                 g_discovery_endpoint,
                 reinterpret_cast<uint64_t>(&discovery_send_handle),
                 reinterpret_cast<uint64_t>(&discovery_owner)) != 0 ||
      discovery_owner == 0) {
    if (discovery_send_handle != kInvalidHandle)
      (void)NativeCall(module::NativeSyscall::kClose,
                       discovery_send_handle);
    errno = EIO;
    return false;
  }

  uint32_t reply_receive_handle = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  if (NativeCall(module::NativeSyscall::kCreateEndpoint, 1,
                 reinterpret_cast<uint64_t>(&reply_receive_handle),
                 reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    (void)NativeCall(module::NativeSyscall::kClose, discovery_send_handle);
    errno = EIO;
    return false;
  }

  DiscoveryRequestMessage request{};
  request.version = kDiscoveryProtocolVersion;
  request.request = DiscoveryRequest::kLookup;
  request.reply_endpoint = reply_endpoint;
  request.name_length = module::kVirtualTerminalServiceNameBytes;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = module::kVirtualTerminalServiceName[index];
  uint32_t service_endpoint = 0;
  bool found_service = false;
  bool lookup_failed = false;
  for (uint32_t attempt = 0; attempt < kMaximumLookupAttempts; ++attempt) {
    request.request_id = NextRequestId();
    uint8_t request_wire[kMaximumDiscoveryMessageSize]{};
    uint32_t request_length = 0;
    if (EncodeDiscoveryRequest(request, request_wire, sizeof(request_wire),
                               &request_length) !=
            DiscoveryProtocolStatus::kOk ||
        NativeCall(module::NativeSyscall::kSend, discovery_send_handle,
                   reinterpret_cast<uint64_t>(request_wire), request_length) !=
            0) {
      lookup_failed = true;
      break;
    }

    uint8_t reply_wire[10]{};
    uint32_t reply_length = 0;
    uint64_t reply_sender = 0;
    if (NativeCall(module::NativeSyscall::kReceiveWithSender,
                   reply_receive_handle,
                   reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
                   reinterpret_cast<uint64_t>(&reply_length),
                   reinterpret_cast<uint64_t>(&reply_sender)) != 0 ||
        reply_sender != discovery_owner) {
      lookup_failed = true;
      break;
    }
    DiscoveryReplyMessage reply{};
    if (DecodeDiscoveryReply(reply_wire, reply_length, &reply) !=
            DiscoveryProtocolStatus::kOk ||
        reply.request_id != request.request_id) {
      lookup_failed = true;
      break;
    }
    if (reply.status == ServiceStatus::kOk) {
      service_endpoint = reply.endpoint;
      found_service = true;
      break;
    }
    if (reply.status != ServiceStatus::kNotFound) {
      lookup_failed = true;
      break;
    }
    if (attempt + 1 < kMaximumLookupAttempts)
      (void)NativeCall(module::NativeSyscall::kYield);
  }
  (void)NativeCall(module::NativeSyscall::kClose, discovery_send_handle);
  if (!found_service) {
    (void)NativeCall(module::NativeSyscall::kClose, reply_receive_handle);
    errno = lookup_failed ? EIO : ENOENT;
    return false;
  }

  uint32_t terminal_send_handle = kInvalidHandle;
  uint64_t terminal_owner = 0;
  if (NativeCall(module::NativeSyscall::kOpenSendHandleWithOwner,
                 service_endpoint,
                 reinterpret_cast<uint64_t>(&terminal_send_handle),
                 reinterpret_cast<uint64_t>(&terminal_owner)) != 0 ||
      terminal_owner == 0) {
    if (terminal_send_handle != kInvalidHandle)
      (void)NativeCall(module::NativeSyscall::kClose, terminal_send_handle);
    (void)NativeCall(module::NativeSyscall::kClose, reply_receive_handle);
    errno = EIO;
    return false;
  }

  g_terminal_send_handle = terminal_send_handle;
  g_reply_receive_handle = reply_receive_handle;
  g_reply_endpoint = reply_endpoint;
  g_terminal_owner = terminal_owner;
  return true;
}

int StatusErrno(module::VirtualTerminalStatus status) {
  switch (status) {
    case module::VirtualTerminalStatus::kOk: return 0;
    case module::VirtualTerminalStatus::kInvalidRequest: return EINVAL;
    case module::VirtualTerminalStatus::kPermissionDenied: return EACCES;
    case module::VirtualTerminalStatus::kDisplayUnavailable: return EIO;
    case module::VirtualTerminalStatus::kIoError: return EIO;
    case module::VirtualTerminalStatus::kNoInput: return EAGAIN;
  }
  return EIO;
}

bool CallTerminal(module::VirtualTerminalOperation operation,
                  const uint8_t* payload, uint16_t payload_length,
                  uint8_t* response = nullptr,
                  uint16_t response_capacity = 0,
                  uint16_t* response_length = nullptr) {
  if (!ConnectTerminal()) return false;
  const uint32_t request_id = NextRequestId();
  uint8_t request_wire[module::kVirtualTerminalRequestHeaderBytes +
                       module::kVirtualTerminalMaximumWriteBytes]{};
  uint32_t request_length = 0;
  const module::VirtualTerminalRequest request{
      request_id, operation, g_reply_endpoint, payload_length, payload};
  if (!module::EncodeVirtualTerminalRequest(
          request, request_wire, sizeof(request_wire), &request_length)) {
    errno = EINVAL;
    return false;
  }
  if (NativeCall(module::NativeSyscall::kSend, g_terminal_send_handle,
                 reinterpret_cast<uint64_t>(request_wire), request_length) !=
      0) {
    DisconnectTerminal();
    errno = EIO;
    return false;
  }

  uint8_t reply_wire[module::kVirtualTerminalMaximumReplyBytes]{};
  uint32_t reply_length = 0;
  uint64_t reply_sender = 0;
  if (NativeCall(module::NativeSyscall::kReceiveWithSender,
                 g_reply_receive_handle,
                 reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
                 reinterpret_cast<uint64_t>(&reply_length),
                 reinterpret_cast<uint64_t>(&reply_sender)) != 0 ||
      reply_sender != g_terminal_owner) {
    DisconnectTerminal();
    errno = EIO;
    return false;
  }
  module::VirtualTerminalReply reply{};
  if (!module::DecodeVirtualTerminalReply(reply_wire, reply_length, &reply) ||
      reply.request_id != request_id) {
    DisconnectTerminal();
    errno = EIO;
    return false;
  }
  if (reply.status != module::VirtualTerminalStatus::kOk) {
    errno = StatusErrno(reply.status);
    return false;
  }
  if (reply.payload_length > response_capacity ||
      (reply.payload_length != 0 && response == nullptr)) {
    errno = EIO;
    return false;
  }
  for (uint16_t index = 0; index < reply.payload_length; ++index)
    response[index] = reply.payload[index];
  if (response_length != nullptr) *response_length = reply.payload_length;
  return true;
}

}  // namespace

void InitializeTerminal(uint32_t discovery_endpoint) {
  g_discovery_endpoint = discovery_endpoint;
}

long TerminalWrite(const void* buffer, size_t count) {
  if (count != 0 && buffer == nullptr) {
    errno = EINVAL;
    return -1;
  }
  if (count > static_cast<size_t>(LONG_MAX)) {
    errno = EOVERFLOW;
    return -1;
  }
  const auto* bytes = static_cast<const uint8_t*>(buffer);
  size_t written = 0;
  while (written < count) {
    const size_t remaining = count - written;
    const uint16_t chunk = static_cast<uint16_t>(
        remaining < module::kVirtualTerminalMaximumWriteBytes
            ? remaining
            : module::kVirtualTerminalMaximumWriteBytes);
    if (!CallTerminal(module::VirtualTerminalOperation::kWrite,
                      bytes + written, chunk)) {
      return written == 0 ? -1 : static_cast<long>(written);
    }
    written += chunk;
  }
  return static_cast<long>(written);
}

long TerminalRead(void* buffer, size_t count) {
  if (count == 0) return 0;
  if (buffer == nullptr) {
    errno = EINVAL;
    return -1;
  }
  if (count > module::kVirtualTerminalMaximumReadBytes)
    count = module::kVirtualTerminalMaximumReadBytes;
  uint8_t requested[2]{};
  requested[0] = static_cast<uint8_t>(count);
  requested[1] = static_cast<uint8_t>(count >> 8);
  for (;;) {
    uint16_t received = 0;
    if (CallTerminal(module::VirtualTerminalOperation::kReadLine, requested,
                     sizeof(requested), static_cast<uint8_t*>(buffer),
                     static_cast<uint16_t>(count), &received))
      return received;
    if (errno != EAGAIN) return -1;
    (void)NativeCall(module::NativeSyscall::kSleepMilliseconds, 10);
  }
}

int TerminalClear() {
  return CallTerminal(module::VirtualTerminalOperation::kClear, nullptr, 0)
             ? 0
             : -1;
}

}  // namespace ooos::userspace
