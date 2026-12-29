#include <stdint.h>

#include "ooos/discovery_protocol.h"
#include "ooos/keyboard_protocol.h"
#include "ooos/native_syscall.h"
#include "ooos/vga_text_protocol.h"
#include "ooos/virtual_terminal_protocol.h"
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
constexpr uint32_t kStartupV3 = 3;
constexpr uint32_t kDiscoveryLookupRequestId = 0x56544D01u;
constexpr uint32_t kServiceRegisterRequestId = 0x56544D02u;
constexpr uint32_t kKeyboardLookupRequestId = 0x56544D03u;
constexpr uint16_t kRows = ooos::module::kVgaTextRows;
constexpr uint16_t kColumns = ooos::module::kVgaTextColumns;
constexpr uint16_t kDefaultAttribute = 0x07;

uint32_t g_discovery_endpoint = 0;
uint32_t g_service_receive_handle = kInvalidHandle;
uint32_t g_service_endpoint = 0;
uint32_t g_vga_send_handle = kInvalidHandle;
uint32_t g_vga_reply_receive_handle = kInvalidHandle;
uint32_t g_vga_reply_endpoint = 0;
uint64_t g_trusted_vga_process = 0;
uint32_t g_keyboard_send_handle = kInvalidHandle;
uint32_t g_keyboard_reply_receive_handle = kInvalidHandle;
uint32_t g_keyboard_reply_endpoint = 0;
uint64_t g_keyboard_owner = 0;
uint32_t g_keyboard_request_id = 0x56544B00u;
uint8_t g_input_line[ooos::module::kVirtualTerminalMaximumReadBytes]{};
uint16_t g_input_length = 0;
bool g_input_line_ready = false;
uint32_t g_vga_request_id = 0x56540000u;
uint8_t g_reply_wire[ooos::module::kVirtualTerminalMaximumReplyBytes]{};
uint8_t g_vga_request_wire[ooos::module::kVgaTextMaximumRequestBytes]{};
uint8_t g_vga_reply_wire[ooos::module::kVgaTextReplyBytes]{};
uint16_t g_screen[kRows][kColumns]{};
uint16_t g_saved_screen[kRows][kColumns]{};
bool g_dirty_rows[kRows]{};
uint16_t g_cursor_row = 0;
uint16_t g_cursor_column = 0;
uint16_t g_saved_cursor_row = 0;
uint16_t g_saved_cursor_column = 0;
bool g_cursor_dirty = true;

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

bool LookupVgaText(uint32_t discovery_endpoint, uint32_t* send_handle,
                   uint64_t* owner) {
  uint32_t discovery_send_handle = kInvalidHandle;
  uint32_t reply_receive_handle = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  if (Call(kOpenSendHandle, discovery_endpoint,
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
  request.request_id = kDiscoveryLookupRequestId;
  request.request = ooos::DiscoveryRequest::kLookup;
  request.reply_endpoint = reply_endpoint;
  request.name_length = ooos::module::kVgaTextServiceNameBytes;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = ooos::module::kVgaTextServiceName[index];
  uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  const bool sent =
      ooos::EncodeDiscoveryRequest(request, request_wire,
                                   sizeof(request_wire), &request_length) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      Call(kSend, discovery_send_handle,
           reinterpret_cast<uint64_t>(request_wire), request_length) == 0;
  uint8_t response[10]{};
  uint32_t response_length = 0;
  ooos::DiscoveryReplyMessage decoded{};
  const bool received =
      sent &&
      Call(kReceive, reply_receive_handle, reinterpret_cast<uint64_t>(response),
           sizeof(response), reinterpret_cast<uint64_t>(&response_length)) ==
          0 &&
      ooos::DecodeDiscoveryReply(response, response_length, &decoded) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      decoded.request_id == request.request_id;
  (void)Call(kClose, discovery_send_handle);
  (void)Call(kClose, reply_receive_handle);
  if (!received || decoded.status != ooos::ServiceStatus::kOk) return false;
  return Call(kOpenSendHandleWithOwner, decoded.endpoint,
              reinterpret_cast<uint64_t>(send_handle),
              reinterpret_cast<uint64_t>(owner)) == 0;
}

bool LookupKeyboard(uint32_t discovery_endpoint) {
  uint32_t discovery_send = kInvalidHandle;
  uint32_t reply_receive = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  uint64_t discovery_owner = 0;
  if (Call(kOpenSendHandleWithOwner, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send),
           reinterpret_cast<uint64_t>(&discovery_owner)) != 0 ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&reply_receive),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    if (discovery_send != kInvalidHandle) (void)Call(kClose, discovery_send);
    return false;
  }
  ooos::DiscoveryRequestMessage request{};
  request.version = ooos::kDiscoveryProtocolVersion;
  request.request_id = kKeyboardLookupRequestId;
  request.request = ooos::DiscoveryRequest::kLookup;
  request.reply_endpoint = reply_endpoint;
  request.name_length = ooos::module::kKeyboardServiceNameBytes;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = ooos::module::kKeyboardServiceName[index];
  uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  const bool sent =
      ooos::EncodeDiscoveryRequest(request, request_wire,
                                   sizeof(request_wire), &request_length) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      Call(kSend, discovery_send, reinterpret_cast<uint64_t>(request_wire),
           request_length) == 0;
  uint8_t response[10]{};
  uint32_t response_length = 0;
  uint64_t sender = 0;
  ooos::DiscoveryReplyMessage decoded{};
  const bool received = sent &&
      Call(kReceiveWithSender, reply_receive,
           reinterpret_cast<uint64_t>(response), sizeof(response),
           reinterpret_cast<uint64_t>(&response_length),
           reinterpret_cast<uint64_t>(&sender)) == 0 &&
      sender == discovery_owner &&
      ooos::DecodeDiscoveryReply(response, response_length, &decoded) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      decoded.request_id == request.request_id &&
      decoded.status == ooos::ServiceStatus::kOk;
  uint32_t keyboard_send = kInvalidHandle;
  uint64_t keyboard_owner = 0;
  const bool opened = received &&
      Call(kOpenSendHandleWithOwner, decoded.endpoint,
           reinterpret_cast<uint64_t>(&keyboard_send),
           reinterpret_cast<uint64_t>(&keyboard_owner)) == 0 &&
      keyboard_owner != 0;
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, reply_receive);
  if (!opened) {
    if (keyboard_send != kInvalidHandle) (void)Call(kClose, keyboard_send);
    return false;
  }
  if (Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&g_keyboard_reply_receive_handle),
           reinterpret_cast<uint64_t>(&g_keyboard_reply_endpoint)) != 0) {
    (void)Call(kClose, keyboard_send);
    return false;
  }
  g_keyboard_send_handle = keyboard_send;
  g_keyboard_owner = keyboard_owner;
  return true;
}

bool ReadKeyEvent(ooos::module::KeyboardKeyEvent* event, bool* has_event) {
  if (g_keyboard_send_handle == kInvalidHandle &&
      !LookupKeyboard(g_discovery_endpoint)) {
    *has_event = false;
    return true;
  }
  ooos::module::KeyboardRequest request{
      g_keyboard_request_id++, ooos::module::KeyboardOperation::kReadEvent,
      g_keyboard_reply_endpoint, 0};
  uint8_t request_wire[ooos::module::kKeyboardMaximumMessageBytes]{};
  uint32_t request_length = 0;
  if (!ooos::module::EncodeKeyboardRequest(request, request_wire,
                                            sizeof(request_wire),
                                            &request_length) ||
      Call(kSend, g_keyboard_send_handle,
           reinterpret_cast<uint64_t>(request_wire), request_length) != 0)
    return false;
  uint8_t reply_wire[ooos::module::kKeyboardReplyHeaderBytes +
                     ooos::module::kKeyboardEventBytes]{};
  uint32_t reply_length = 0;
  uint64_t sender = 0;
  ooos::module::KeyboardReply reply{};
  if (Call(kReceiveWithSender, g_keyboard_reply_receive_handle,
           reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
           reinterpret_cast<uint64_t>(&reply_length),
           reinterpret_cast<uint64_t>(&sender)) != 0 ||
      sender != g_keyboard_owner ||
      !ooos::module::DecodeKeyboardReply(reply_wire, reply_length, &reply) ||
      reply.request_id != request.request_id)
    return false;
  if (reply.status == ooos::module::KeyboardStatus::kNoEvent) {
    *has_event = false;
    return true;
  }
  if (reply.status != ooos::module::KeyboardStatus::kOk || !reply.has_event)
    return false;
  *event = reply.event;
  *has_event = true;
  return true;
}

bool RegisterService() {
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
  request.request_id = kServiceRegisterRequestId;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = g_service_endpoint;
  request.name_length = ooos::module::kVirtualTerminalServiceNameBytes;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] =
        ooos::module::kVirtualTerminalServiceName[index];
  uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  const bool sent =
      ooos::EncodeDiscoveryRequest(request, request_wire,
                                   sizeof(request_wire), &request_length) ==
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
      decoded.request_id == request.request_id &&
      decoded.status == ooos::ServiceStatus::kOk &&
      decoded.endpoint == g_service_endpoint;
  (void)Call(kClose, discovery_send_handle);
  (void)Call(kClose, reply_receive_handle);
  return okay;
}

bool CallVga(uint32_t request_length, uint32_t request_id) {
  if (Call(kSend, g_vga_send_handle,
           reinterpret_cast<uint64_t>(g_vga_request_wire), request_length) !=
      0) {
    return false;
  }
  uint32_t reply_length = 0;
  uint64_t sender = 0;
  if (Call(kReceiveWithSender, g_vga_reply_receive_handle,
           reinterpret_cast<uint64_t>(g_vga_reply_wire),
           sizeof(g_vga_reply_wire),
           reinterpret_cast<uint64_t>(&reply_length),
           reinterpret_cast<uint64_t>(&sender)) != 0 ||
      sender != g_trusted_vga_process) {
    return false;
  }
  ooos::module::VgaTextReply reply{};
  return ooos::module::DecodeVgaTextReply(g_vga_reply_wire, reply_length,
                                          &reply) &&
         reply.request_id == request_id &&
         reply.status == ooos::module::VgaTextStatus::kOk;
}

bool Render() {
  for (uint16_t row = 0; row < kRows; ++row) {
    if (!g_dirty_rows[row]) continue;
    uint8_t cells[kColumns * sizeof(uint16_t)]{};
    for (uint16_t column = 0; column < kColumns; ++column) {
      ooos::wire::Write16(cells + column * sizeof(uint16_t),
                          g_screen[row][column]);
    }
    const uint32_t request_id = g_vga_request_id++;
    uint32_t request_length = 0;
    if (!ooos::module::EncodeVgaTextWriteRequest(
            request_id, g_vga_reply_endpoint, row, 0, kColumns, cells,
            g_vga_request_wire, sizeof(g_vga_request_wire), &request_length) ||
        !CallVga(request_length, request_id)) {
      return false;
    }
    g_dirty_rows[row] = false;
  }
  if (g_cursor_dirty) {
    const uint32_t request_id = g_vga_request_id++;
    uint32_t request_length = 0;
    if (!ooos::module::EncodeVgaTextCursorRequest(
            request_id, g_vga_reply_endpoint, g_cursor_row, g_cursor_column,
            true, g_vga_request_wire, sizeof(g_vga_request_wire),
            &request_length) ||
        !CallVga(request_length, request_id)) {
      return false;
    }
    g_cursor_dirty = false;
  }
  return true;
}

void ClearScreen() {
  for (uint16_t row = 0; row < kRows; ++row) {
    for (uint16_t column = 0; column < kColumns; ++column)
      g_screen[row][column] =
          static_cast<uint16_t>(' ') | (kDefaultAttribute << 8);
    g_dirty_rows[row] = true;
  }
  g_cursor_row = 0;
  g_cursor_column = 0;
  g_cursor_dirty = true;
}

void Scroll() {
  for (uint16_t row = 1; row < kRows; ++row) {
    for (uint16_t column = 0; column < kColumns; ++column)
      g_screen[row - 1][column] = g_screen[row][column];
  }
  for (uint16_t column = 0; column < kColumns; ++column)
    g_screen[kRows - 1][column] =
        static_cast<uint16_t>(' ') | (kDefaultAttribute << 8);
  for (bool& dirty : g_dirty_rows) dirty = true;
  g_cursor_row = kRows - 1;
}

void AdvanceLine() {
  g_cursor_column = 0;
  if (g_cursor_row + 1 < kRows) {
    ++g_cursor_row;
  } else {
    Scroll();
  }
  g_cursor_dirty = true;
}

void PutByte(uint8_t byte) {
  if (byte == '\r') {
    g_cursor_column = 0;
    g_cursor_dirty = true;
    return;
  }
  if (byte == '\n') {
    AdvanceLine();
    return;
  }
  if (byte == '\b') {
    if (g_cursor_column != 0) {
      --g_cursor_column;
      g_screen[g_cursor_row][g_cursor_column] =
          static_cast<uint16_t>(' ') | (kDefaultAttribute << 8);
      g_dirty_rows[g_cursor_row] = true;
    }
    g_cursor_dirty = true;
    return;
  }
  if (byte == '\t') {
    const uint16_t spaces = 8 - (g_cursor_column & 7);
    for (uint16_t index = 0; index < spaces; ++index) PutByte(' ');
    return;
  }
  if (byte < 0x20 || byte > 0x7E) byte = '?';
  g_screen[g_cursor_row][g_cursor_column] =
      static_cast<uint16_t>(byte) | (kDefaultAttribute << 8);
  g_dirty_rows[g_cursor_row] = true;
  if (g_cursor_column + 1 == kColumns) {
    AdvanceLine();
  } else {
    ++g_cursor_column;
    g_cursor_dirty = true;
  }
}

void Reply(uint64_t sender, const ooos::module::VirtualTerminalRequest& request,
           ooos::module::VirtualTerminalStatus status,
           const uint8_t* payload = nullptr, uint16_t payload_length = 0) {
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
  if (ooos::module::EncodeVirtualTerminalReply(
          ooos::module::VirtualTerminalReply{request.request_id, status,
                                             payload_length, payload},
          g_reply_wire, sizeof(g_reply_wire), &reply_length)) {
    (void)Call(kSend, reply_send_handle,
               reinterpret_cast<uint64_t>(g_reply_wire), reply_length);
  }
  (void)Call(kClose, reply_send_handle);
}

void SaveScreenState() {
  g_saved_cursor_row = g_cursor_row;
  g_saved_cursor_column = g_cursor_column;
  for (uint16_t row = 0; row < kRows; ++row)
    for (uint16_t column = 0; column < kColumns; ++column)
      g_saved_screen[row][column] = g_screen[row][column];
}

void RestoreScreenState() {
  g_cursor_row = g_saved_cursor_row;
  g_cursor_column = g_saved_cursor_column;
  for (uint16_t row = 0; row < kRows; ++row) {
    for (uint16_t column = 0; column < kColumns; ++column)
      g_screen[row][column] = g_saved_screen[row][column];
    g_dirty_rows[row] = true;
  }
  g_cursor_dirty = true;
}

void HandleRequest(const uint8_t* input, uint32_t length, uint64_t sender) {
  ooos::module::VirtualTerminalRequest request{};
  if (!ooos::module::DecodeVirtualTerminalRequest(input, length, &request))
    return;
  ooos::module::VirtualTerminalStatus status =
      ooos::module::VirtualTerminalStatus::kInvalidRequest;
  if (request.operation ==
      ooos::module::VirtualTerminalOperation::kClear) {
    SaveScreenState();
    ClearScreen();
    if (Render()) {
      status = ooos::module::VirtualTerminalStatus::kOk;
    } else {
      RestoreScreenState();
      status = ooos::module::VirtualTerminalStatus::kDisplayUnavailable;
    }
  } else if (request.operation ==
             ooos::module::VirtualTerminalOperation::kWrite) {
    SaveScreenState();
    for (uint32_t index = 0; index < request.payload_length; ++index)
      PutByte(request.payload[index]);
    if (Render()) {
      status = ooos::module::VirtualTerminalStatus::kOk;
    } else {
      RestoreScreenState();
      status = ooos::module::VirtualTerminalStatus::kDisplayUnavailable;
    }
  } else if (request.operation ==
             ooos::module::VirtualTerminalOperation::kReadLine) {
    const uint16_t requested = ooos::wire::Read16(request.payload);
    if (!g_input_line_ready) {
      ooos::module::KeyboardKeyEvent event{};
      bool has_event = false;
      if (!ReadKeyEvent(&event, &has_event)) {
        status = ooos::module::VirtualTerminalStatus::kIoError;
      } else {
        status = ooos::module::VirtualTerminalStatus::kNoInput;
        if (has_event && event.pressed) {
          if (!event.extended && event.scancode == 0x1C) {
            if (g_input_length < sizeof(g_input_line))
              g_input_line[g_input_length++] = '\n';
            g_input_line_ready = true;
            PutByte('\n');
          } else if (!event.extended && event.scancode == 0x0E) {
            if (g_input_length != 0) {
              --g_input_length;
              PutByte('\b');
            }
          } else if (event.codepoint >= 0x20 && event.codepoint <= 0x7E &&
                     g_input_length < sizeof(g_input_line)) {
            g_input_line[g_input_length++] =
                static_cast<uint8_t>(event.codepoint);
            PutByte(static_cast<uint8_t>(event.codepoint));
          }
          if (!Render())
            status = ooos::module::VirtualTerminalStatus::kDisplayUnavailable;
        }
      }
    }
    if (g_input_line_ready &&
        status != ooos::module::VirtualTerminalStatus::kIoError &&
        status != ooos::module::VirtualTerminalStatus::kDisplayUnavailable) {
      const uint16_t available =
          g_input_length < requested ? g_input_length : requested;
      Reply(sender, request, ooos::module::VirtualTerminalStatus::kOk,
            g_input_line, available);
      for (uint16_t index = available; index < g_input_length; ++index)
        g_input_line[index - available] = g_input_line[index];
      g_input_length = static_cast<uint16_t>(g_input_length - available);
      g_input_line_ready = g_input_length != 0;
      return;
    }
  }
  Reply(sender, request, status);
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != kStartupV3 ||
      Read32(startup_info + 4) != 0 || Read32(startup_info + 8) == 0) {
    Fail();
  }
  g_discovery_endpoint = Read32(startup_info + 8);
  g_trusted_vga_process = Read64(startup_info + 12);
  if (g_trusted_vga_process == 0) Fail();
  while (g_vga_send_handle == kInvalidHandle) {
    uint64_t owner = 0;
    if (LookupVgaText(g_discovery_endpoint, &g_vga_send_handle, &owner)) {
      if (owner != g_trusted_vga_process) Fail();
    } else {
      (void)Call(kYield);
    }
  }
  if (Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&g_vga_reply_receive_handle),
           reinterpret_cast<uint64_t>(&g_vga_reply_endpoint)) != 0 ||
      Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&g_service_receive_handle),
           reinterpret_cast<uint64_t>(&g_service_endpoint)) != 0) {
    Fail();
  }
  ClearScreen();
  if (!Render() || !RegisterService()) Fail();
  uint8_t input[ooos::module::kVirtualTerminalRequestHeaderBytes +
                ooos::module::kVirtualTerminalMaximumWriteBytes]{};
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
