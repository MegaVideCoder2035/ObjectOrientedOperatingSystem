#include <stdint.h>

#include "ooos/discovery_protocol.h"
#include "ooos/native_syscall.h"
#include "ooos/vga_text_protocol.h"
#include "ooos/wire.h"

namespace {

constexpr uint64_t kYield =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kYield);
constexpr uint64_t kSend =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kSend);
constexpr uint64_t kReceive =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kReceive);
constexpr uint64_t kReceiveWithSender =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kReceiveWithSender);
constexpr uint64_t kClose =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kClose);
constexpr uint64_t kExit =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kExit);
constexpr uint64_t kCreateEndpoint =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kCreateEndpoint);
constexpr uint64_t kOpenSendHandle =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kOpenSendHandle);
constexpr uint64_t kOpenSendHandleWithOwner =
    static_cast<uint64_t>(
        ooos::module::NativeSyscall::kOpenSendHandleWithOwner);
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kRootProcessId = 1;
constexpr uint32_t kStartupV3 = 3;
constexpr uint32_t kDeviceRequestIdBase = 0x56474100u;

uint64_t g_kernel_send_handle = kInvalidHandle;
uint32_t g_discovery_endpoint = 0;
uint64_t g_trusted_terminal_process = 0;
uint32_t g_service_receive_handle = kInvalidHandle;
uint32_t g_service_endpoint = 0;
uint32_t g_kernel_reply_receive_handle = kInvalidHandle;
uint32_t g_kernel_reply_endpoint = 0;
uint32_t g_request_id = kDeviceRequestIdBase;
uint8_t g_request_wire[ooos::module::kVgaTextMaximumRequestBytes]{};
uint8_t g_reply_wire[ooos::module::kVgaTextReplyBytes]{};
uint8_t g_kernel_reply_wire[ooos::module::kVgaTextReplyBytes]{};

uint64_t Call(uint64_t number, uint64_t first = 0, uint64_t second = 0,
              uint64_t third = 0, uint64_t fourth = 0,
              uint64_t fifth = 0) {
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

uint64_t Read64(const uint8_t* bytes) {
  uint64_t value = 0;
  for (uint32_t index = 0; index < 8; ++index)
    value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
  return value;
}

[[noreturn]] void Fail() {
  (void)Call(kExit, 1);
  for (;;) __asm__ volatile("pause");
}

bool RegisterService(const char* name, uint8_t name_length,
                     uint32_t service_endpoint, uint32_t request_id) {
  uint32_t discovery_send_handle = kInvalidHandle;
  uint32_t reply_receive_handle = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  if (Call(kOpenSendHandle, g_discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send_handle)) != 0 ||
      Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&reply_receive_handle),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    if (discovery_send_handle != kInvalidHandle)
      (void)Call(kClose, discovery_send_handle);
    return false;
  }
  ooos::DiscoveryRequestMessage request{};
  request.version = ooos::kDiscoveryProtocolVersion;
  request.request_id = request_id;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = service_endpoint;
  request.name_length = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    request.name[index] = name[index];
  uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  bool sent =
      ooos::EncodeDiscoveryRequest(request, request_wire, sizeof(request_wire),
                                   &request_length) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      Call(kSend, discovery_send_handle,
           reinterpret_cast<uint64_t>(request_wire), request_length) == 0;
  uint8_t response[10]{};
  uint32_t response_length = 0;
  ooos::DiscoveryReplyMessage decoded{};
  const bool okay =
      sent &&
      Call(kReceive, reply_receive_handle, reinterpret_cast<uint64_t>(response),
           sizeof(response), reinterpret_cast<uint64_t>(&response_length)) ==
          0 &&
      ooos::DecodeDiscoveryReply(response, response_length, &decoded) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      decoded.request_id == request_id &&
      decoded.status == ooos::ServiceStatus::kOk &&
      decoded.endpoint == service_endpoint;
  (void)Call(kClose, discovery_send_handle);
  (void)Call(kClose, reply_receive_handle);
  return okay;
}

ooos::module::VgaTextStatus SendKernelRequest(uint32_t request_id,
                                               uint32_t request_length) {
  if (Call(kSend, g_kernel_send_handle,
           reinterpret_cast<uint64_t>(g_request_wire), request_length) != 0) {
    return ooos::module::VgaTextStatus::kDeviceUnavailable;
  }
  uint32_t reply_length = 0;
  uint64_t sender = 0;
  if (Call(kReceiveWithSender, g_kernel_reply_receive_handle,
           reinterpret_cast<uint64_t>(g_kernel_reply_wire),
           sizeof(g_kernel_reply_wire),
           reinterpret_cast<uint64_t>(&reply_length),
           reinterpret_cast<uint64_t>(&sender)) != 0 ||
      sender != kRootProcessId) {
    return ooos::module::VgaTextStatus::kDeviceUnavailable;
  }
  ooos::module::VgaTextReply reply{};
  if (!ooos::module::DecodeVgaTextReply(g_kernel_reply_wire, reply_length,
                                        &reply) ||
      reply.request_id != request_id) {
    return ooos::module::VgaTextStatus::kDeviceUnavailable;
  }
  return reply.status;
}

bool SendCells(uint16_t row, uint16_t column, uint16_t count,
               const uint8_t* cells) {
  const uint32_t request_id = g_request_id++;
  uint32_t request_length = 0;
  if (!ooos::module::EncodeVgaTextWriteRequest(
          request_id, g_kernel_reply_endpoint, row, column, count, cells,
          g_request_wire, sizeof(g_request_wire), &request_length)) {
    return false;
  }
  return SendKernelRequest(request_id, request_length) ==
         ooos::module::VgaTextStatus::kOk;
}

bool SetCursor(uint16_t row, uint16_t column, bool visible) {
  const uint32_t request_id = g_request_id++;
  uint32_t request_length = 0;
  if (!ooos::module::EncodeVgaTextCursorRequest(
          request_id, g_kernel_reply_endpoint, row, column, visible,
          g_request_wire, sizeof(g_request_wire), &request_length)) {
    return false;
  }
  return SendKernelRequest(request_id, request_length) ==
         ooos::module::VgaTextStatus::kOk;
}

bool SetMode(uint8_t mode) {
  const uint32_t request_id = g_request_id++;
  uint32_t request_length = 0;
  if (!ooos::module::EncodeVgaTextModeRequest(
          request_id, g_kernel_reply_endpoint, mode, g_request_wire,
          sizeof(g_request_wire), &request_length)) {
    return false;
  }
  return SendKernelRequest(request_id, request_length) ==
         ooos::module::VgaTextStatus::kOk;
}

void Reply(uint64_t sender, const ooos::module::VgaTextRequest& request,
           ooos::module::VgaTextStatus status) {
  uint32_t reply_send_handle = kInvalidHandle;
  uint64_t reply_owner = 0;
  if (Call(kOpenSendHandleWithOwner, request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send_handle),
           reinterpret_cast<uint64_t>(&reply_owner)) != 0 ||
      reply_owner != sender) {
    if (reply_send_handle != kInvalidHandle)
      (void)Call(kClose, reply_send_handle);
    return;
  }
  uint32_t reply_length = 0;
  if (ooos::module::EncodeVgaTextReply(
          ooos::module::VgaTextReply{request.request_id, status},
          g_reply_wire, sizeof(g_reply_wire), &reply_length)) {
    (void)Call(kSend, reply_send_handle,
               reinterpret_cast<uint64_t>(g_reply_wire), reply_length);
  }
  (void)Call(kClose, reply_send_handle);
}

void HandleRequest(const uint8_t* input, uint32_t length, uint64_t sender) {
  if (sender != g_trusted_terminal_process) return;
  ooos::module::VgaTextRequest request{};
  if (!ooos::module::DecodeVgaTextRequest(input, length, &request)) return;
  ooos::module::VgaTextStatus status =
      ooos::module::VgaTextStatus::kInvalidRequest;
  if (request.operation == ooos::module::VgaTextOperation::kWriteCells) {
    uint32_t request_length = 0;
    if (!ooos::module::EncodeVgaTextWriteRequest(
            request.request_id, g_kernel_reply_endpoint, request.row,
            request.column, request.cell_count, request.cell_bytes,
            g_request_wire, sizeof(g_request_wire), &request_length)) {
      status = ooos::module::VgaTextStatus::kInvalidRequest;
    } else {
      status = SendKernelRequest(request.request_id, request_length);
    }
  } else if (request.operation ==
             ooos::module::VgaTextOperation::kSetCursor) {
    uint32_t request_length = 0;
    if (ooos::module::EncodeVgaTextCursorRequest(
            request.request_id, g_kernel_reply_endpoint, request.row,
            request.column, request.cursor_visible, g_request_wire,
            sizeof(g_request_wire), &request_length)) {
      status = SendKernelRequest(request.request_id, request_length);
    }
  }
  Reply(sender, request, status);
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != kStartupV3 ||
      Read32(startup_info + 4) != 1 || Read32(startup_info + 12) != 0 ||
      Read32(startup_info + 8) == 0) {
    Fail();
  }
  g_kernel_send_handle = 0;
  g_discovery_endpoint = Read32(startup_info + 8);
  g_trusted_terminal_process = Read64(startup_info + 16);
  if (g_trusted_terminal_process == 0 ||
      Call(kCreateEndpoint, 0,
           reinterpret_cast<uint64_t>(&g_kernel_reply_receive_handle),
           reinterpret_cast<uint64_t>(&g_kernel_reply_endpoint)) != 0 ||
      Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&g_service_receive_handle),
           reinterpret_cast<uint64_t>(&g_service_endpoint)) != 0) {
    Fail();
  }
  // Establish the hardware mode before publishing the service endpoint. This
  // keeps clients from discovering a display that is not ready yet.
  if (!SetMode(ooos::module::kVgaTextMode80x25)) Fail();
  if (!RegisterService(ooos::module::kVgaTextServiceName,
                       ooos::module::kVgaTextServiceNameBytes,
                       g_service_endpoint, 0x56474101u)) {
    Fail();
  }
  uint8_t blank_row[ooos::module::kVgaTextColumns * sizeof(uint16_t)]{};
  for (uint16_t column = 0; column < ooos::module::kVgaTextColumns; ++column) {
    blank_row[column * 2] = ' ';
    blank_row[column * 2 + 1] = 0x07;
  }
  for (uint16_t row = 0; row < ooos::module::kVgaTextRows; ++row)
    if (!SendCells(row, 0, ooos::module::kVgaTextColumns, blank_row)) Fail();
  if (!SetCursor(0, 0, true)) Fail();

  uint8_t input[ooos::module::kVgaTextMaximumRequestBytes]{};
  for (;;) {
    uint32_t length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, g_service_receive_handle,
             reinterpret_cast<uint64_t>(input), sizeof(input),
             reinterpret_cast<uint64_t>(&length),
             reinterpret_cast<uint64_t>(&sender)) == 0) {
      HandleRequest(input, length, sender);
    } else {
      (void)Call(kYield);
    }
  }
}
