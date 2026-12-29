#include <stdint.h>

#include "ooos/discovery_protocol.h"
#include "ooos/keyboard_protocol.h"
#include "ooos/kernel_event_protocol.h"
#include "ooos/native_syscall.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceiveWithSender = 10;
constexpr uint64_t kClose = 6;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandleWithOwner = 11;
constexpr uint64_t kDevicePortRead = 23;
constexpr uint64_t kDevicePortWrite = 24;
constexpr uint64_t kSleepMilliseconds = 22;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kStartupV3 = 3;
constexpr uint32_t kControllerDataPort = 0x60;
constexpr uint32_t kControllerStatusPort = 0x64;
constexpr uint32_t kMaximumWaitAttempts = 250;
constexpr uint64_t kKernelProcessId = 1;
constexpr uint32_t kPs2DeviceIdentity = 2;

uint32_t g_request_id = 0x50530200;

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

uint64_t Read64(const uint8_t* bytes) {
  uint64_t value = 0;
  for (uint32_t index = 0; index < 8; ++index)
    value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
  return value;
}

[[noreturn]] void Exit(uint32_t status) {
  (void)Call(static_cast<uint64_t>(ooos::module::NativeSyscall::kExit), status);
  for (;;) __asm__ volatile("pause");
}

bool ReadPort(uint32_t device_handle, uint16_t port, uint8_t* value) {
  uint32_t result = 0;
  if (Call(kDevicePortRead, device_handle, port, 1,
           reinterpret_cast<uint64_t>(&result)) != 0 || result > UINT8_MAX)
    return false;
  *value = static_cast<uint8_t>(result);
  return true;
}

bool WritePort(uint32_t device_handle, uint16_t port, uint8_t value) {
  return Call(kDevicePortWrite, device_handle, port, 1, value) == 0;
}

bool WaitInputBufferEmpty(uint32_t device_handle) {
  for (uint32_t attempt = 0; attempt < kMaximumWaitAttempts; ++attempt) {
    uint8_t status = 0;
    if (!ReadPort(device_handle, kControllerStatusPort, &status)) return false;
    if ((status & 0x02) == 0) return true;
    (void)Call(kSleepMilliseconds, 1);
  }
  return false;
}

bool WaitOutputBufferFull(uint32_t device_handle) {
  for (uint32_t attempt = 0; attempt < kMaximumWaitAttempts; ++attempt) {
    uint8_t status = 0;
    if (!ReadPort(device_handle, kControllerStatusPort, &status)) return false;
    if ((status & 0x01) != 0) return true;
    (void)Call(kSleepMilliseconds, 1);
  }
  return false;
}

bool SendControllerCommand(uint32_t device_handle, uint8_t command) {
  return WaitInputBufferEmpty(device_handle) &&
         WritePort(device_handle, kControllerStatusPort, command);
}

bool InitializeController(uint32_t device_handle) {
  if (!SendControllerCommand(device_handle, 0xAD)) return false;
  for (uint32_t attempt = 0; attempt < kMaximumWaitAttempts; ++attempt) {
    uint8_t status = 0;
    if (!ReadPort(device_handle, kControllerStatusPort, &status)) return false;
    if ((status & 0x01) == 0) break;
    uint8_t discarded = 0;
    if (!ReadPort(device_handle, kControllerDataPort, &discarded)) return false;
  }

  if (!SendControllerCommand(device_handle, 0x20) ||
      !WaitOutputBufferFull(device_handle))
    return false;
  uint8_t configuration = 0;
  if (!ReadPort(device_handle, kControllerDataPort, &configuration)) return false;
  configuration = static_cast<uint8_t>((configuration | 0x41u) & ~0x10u);
  if (!SendControllerCommand(device_handle, 0x60) ||
      !WaitInputBufferEmpty(device_handle) ||
      !WritePort(device_handle, kControllerDataPort, configuration) ||
      !SendControllerCommand(device_handle, 0xAE))
    return false;
  return WaitInputBufferEmpty(device_handle);
}

bool LookupKeyboard(uint32_t discovery_endpoint, uint64_t expected_owner,
                    uint32_t* keyboard_send) {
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
  request.request_id = 0x50530101;
  request.request = ooos::DiscoveryRequest::kLookup;
  request.reply_endpoint = reply_endpoint;
  request.name_length = ooos::module::kKeyboardServiceNameBytes;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = ooos::module::kKeyboardServiceName[index];
  uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  bool found =
      ooos::EncodeDiscoveryRequest(request, request_wire,
                                   sizeof(request_wire), &request_length) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      Call(kSend, discovery_send, reinterpret_cast<uint64_t>(request_wire),
           request_length) == 0;
  uint8_t reply_wire[10]{};
  uint32_t reply_length = 0;
  uint64_t sender = 0;
  ooos::DiscoveryReplyMessage reply{};
  found = found &&
      Call(kReceiveWithSender, reply_receive,
           reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
           reinterpret_cast<uint64_t>(&reply_length),
           reinterpret_cast<uint64_t>(&sender)) == 0 &&
      sender == discovery_owner &&
      ooos::DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      reply.request_id == request.request_id &&
      reply.status == ooos::ServiceStatus::kOk && reply.endpoint != 0;
  uint32_t send_handle = kInvalidHandle;
  uint64_t owner = 0;
  if (found) {
    found = Call(kOpenSendHandleWithOwner, reply.endpoint,
                 reinterpret_cast<uint64_t>(&send_handle),
                 reinterpret_cast<uint64_t>(&owner)) == 0 &&
            owner == expected_owner;
  }
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, reply_receive);
  if (!found) {
    if (send_handle != kInvalidHandle) (void)Call(kClose, send_handle);
    return false;
  }
  *keyboard_send = send_handle;
  return true;
}

bool SubmitByte(uint32_t keyboard_send, uint32_t reply_receive,
                uint32_t reply_endpoint, uint64_t trusted_keyboard,
                uint8_t byte) {
  ooos::module::KeyboardRequest request{
      g_request_id++, ooos::module::KeyboardOperation::kSubmitSet1Byte,
      reply_endpoint, byte};
  uint8_t request_wire[ooos::module::kKeyboardMaximumMessageBytes]{};
  uint32_t request_length = 0;
  if (!ooos::module::EncodeKeyboardRequest(request, request_wire,
                                            sizeof(request_wire),
                                            &request_length) ||
      Call(kSend, keyboard_send, reinterpret_cast<uint64_t>(request_wire),
           request_length) != 0)
    return false;
  uint8_t reply_wire[ooos::module::kKeyboardReplyHeaderBytes +
                     ooos::module::kKeyboardEventBytes]{};
  uint32_t reply_length = 0;
  uint64_t sender = 0;
  ooos::module::KeyboardReply reply{};
  return Call(kReceiveWithSender, reply_receive,
              reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
              reinterpret_cast<uint64_t>(&reply_length),
              reinterpret_cast<uint64_t>(&sender)) == 0 &&
         ooos::module::DecodeKeyboardReply(reply_wire, reply_length, &reply) &&
         sender == trusted_keyboard &&
         reply.request_id == request.request_id &&
         reply.status == ooos::module::KeyboardStatus::kOk &&
         !reply.has_event;
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != kStartupV3 ||
      Read32(startup_info + 4) != 2)
    Exit(1);
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  const uint32_t interrupt_receive = Read32(startup_info + 12);
  const uint32_t device_handle = Read32(startup_info + 16);
  const uint64_t trusted_keyboard = Read64(startup_info + 20);
  if (interrupt_receive == kInvalidHandle || device_handle == kInvalidHandle ||
      trusted_keyboard == 0 ||
      !InitializeController(device_handle))
    Exit(1);

  uint32_t keyboard_send = kInvalidHandle;
  bool connected = false;
  for (uint32_t attempt = 0; attempt < 500 && !connected; ++attempt) {
    connected = LookupKeyboard(discovery_endpoint, trusted_keyboard,
                               &keyboard_send);
    if (!connected) (void)Call(kSleepMilliseconds, 10);
  }
  if (!connected) Exit(1);

  uint32_t reply_receive = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  if (Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&reply_receive),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0)
    Exit(1);

  for (;;) {
    uint8_t event_wire[ooos::core::kKernelEventMaximumBytes]{};
    uint32_t event_length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, interrupt_receive,
             reinterpret_cast<uint64_t>(event_wire), sizeof(event_wire),
             reinterpret_cast<uint64_t>(&event_length),
             reinterpret_cast<uint64_t>(&sender)) != 0 ||
        sender != kKernelProcessId)
      Exit(1);
    ooos::core::KernelEventView event{};
    ooos::core::DeviceInterruptEvent interrupt{};
    if (!ooos::core::DecodeKernelEvent(event_wire, event_length, &event) ||
        event.kind != ooos::core::KernelEventKind::kDeviceInterrupt ||
        !ooos::core::DecodeDeviceInterruptPayload(
            event.payload, event.payload_bytes, &interrupt) ||
        interrupt.device_identity != kPs2DeviceIdentity ||
        interrupt.irq_line != 1)
      continue;
    for (;;) {
      uint8_t status = 0;
      if (!ReadPort(device_handle, kControllerStatusPort, &status)) Exit(1);
      if ((status & 0x01) == 0) break;
      uint8_t byte = 0;
      if (!ReadPort(device_handle, kControllerDataPort, &byte)) Exit(1);
      if ((status & 0x20) != 0 || (status & 0xC0) != 0) continue;
      if (!SubmitByte(keyboard_send, reply_receive, reply_endpoint,
                      trusted_keyboard, byte))
        Exit(1);
    }
  }
}
