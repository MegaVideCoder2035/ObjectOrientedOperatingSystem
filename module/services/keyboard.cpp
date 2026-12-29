#include <stdint.h>

#include "ooos/discovery_protocol.h"
#include "ooos/keyboard_layout.h"
#include "ooos/keyboard_protocol.h"
#include "ooos/native_syscall.h"
#include "ooos/vfs_file_protocol.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceiveWithSender = 10;
constexpr uint64_t kClose = 6;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandleWithOwner = 11;
constexpr uint64_t kSleepMilliseconds = 22;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kStartupV3 = 3;
constexpr uint32_t kMaximumLayoutAttempts = 500;
constexpr uint32_t kMaximumQueuedEvents = 64;
constexpr char kLayoutPath[] = "/erofs/etc/input/layouts";
constexpr char kLayoutName[] = "us-qwerty.kbd";
uint32_t g_layout_request_id = 0x4B420000;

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

bool CreateReplyEndpoint(uint32_t* receive_handle, uint32_t* endpoint) {
  return Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(receive_handle),
              reinterpret_cast<uint64_t>(endpoint)) == 0;
}

bool LookupVfs(uint32_t discovery_endpoint, uint32_t* send_handle,
               uint64_t* owner) {
  uint32_t discovery_send = kInvalidHandle;
  uint32_t reply_receive = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  uint64_t discovery_owner = 0;
  if (Call(kOpenSendHandleWithOwner, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send),
           reinterpret_cast<uint64_t>(&discovery_owner)) != 0 ||
      !CreateReplyEndpoint(&reply_receive, &reply_endpoint)) {
    if (discovery_send != kInvalidHandle) (void)Call(kClose, discovery_send);
    return false;
  }

  ooos::DiscoveryRequestMessage request{};
  request.version = ooos::kDiscoveryProtocolVersion;
  request.request_id = 0x4B424401;
  request.request = ooos::DiscoveryRequest::kLookup;
  request.reply_endpoint = reply_endpoint;
  request.name_length = 3;
  request.name[0] = 'v';
  request.name[1] = 'f';
  request.name[2] = 's';
  uint8_t wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t wire_length = 0;
  const bool encoded =
      ooos::EncodeDiscoveryRequest(request, wire, sizeof(wire), &wire_length) ==
      ooos::DiscoveryProtocolStatus::kOk;
  bool found = encoded &&
      Call(kSend, discovery_send, reinterpret_cast<uint64_t>(wire),
           wire_length) == 0;
  uint8_t reply_wire[10]{};
  uint32_t reply_length = 0;
  uint64_t sender = 0;
  ooos::DiscoveryReplyMessage reply{};
  found = found &&
      Call(kReceiveWithSender, reply_receive,
           reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
           reinterpret_cast<uint64_t>(&reply_length),
           reinterpret_cast<uint64_t>(&sender)) == 0 &&
      ooos::DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      sender == discovery_owner &&
      reply.request_id == request.request_id &&
      reply.status == ooos::ServiceStatus::kOk && reply.endpoint != 0;
  uint32_t vfs_send = kInvalidHandle;
  uint64_t vfs_owner = 0;
  if (found) {
    found = Call(kOpenSendHandleWithOwner, reply.endpoint,
                 reinterpret_cast<uint64_t>(&vfs_send),
                 reinterpret_cast<uint64_t>(&vfs_owner)) == 0 &&
            vfs_owner != 0;
  }
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, reply_receive);
  if (!found) {
    if (vfs_send != kInvalidHandle) (void)Call(kClose, vfs_send);
    return false;
  }
  *send_handle = vfs_send;
  *owner = vfs_owner;
  return true;
}

bool LoadLayout(uint32_t vfs_send, uint64_t vfs_owner, uint32_t* request_id,
                ooos::module::KeyboardLayout* layout) {
  uint32_t reply_receive = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  if (!CreateReplyEndpoint(&reply_receive, &reply_endpoint)) return false;
  uint8_t file_bytes[ooos::module::kKeyboardLayoutMaximumBytes]{};
  uint32_t total_length = UINT32_MAX;
  uint32_t offset = 0;
  bool read_ok = true;
  while (offset < total_length) {
    ooos::module::VfsFileRequest request{};
    request.version = ooos::module::kVfsFileProtocolVersion;
    request.request_id = (*request_id)++;
    request.operation = ooos::module::VfsFileOperation::kRead;
    request.reply_endpoint = reply_endpoint;
    request.path_length = sizeof(kLayoutPath) - 1;
    for (uint32_t index = 0; index < request.path_length; ++index)
      request.path[index] = kLayoutPath[index];
    request.name_length = sizeof(kLayoutName) - 1;
    for (uint32_t index = 0; index < request.name_length; ++index)
      request.name[index] = kLayoutName[index];
    request.offset = offset;
    request.maximum_result_length = ooos::module::kFilesystemMaximumDataBytes;

    uint8_t request_wire[ooos::module::kVfsFileMaximumMessageBytes]{};
    uint32_t request_length = 0;
    if (ooos::module::EncodeVfsFileRequest(request, request_wire,
                                            sizeof(request_wire),
                                            &request_length) !=
            ooos::module::VfsFileProtocolStatus::kOk ||
        Call(kSend, vfs_send, reinterpret_cast<uint64_t>(request_wire),
             request_length) != 0) {
      read_ok = false;
      break;
    }
    uint8_t reply_wire[ooos::module::kVfsFileReplyHeaderBytes +
                       ooos::module::kFilesystemMaximumDataBytes]{};
    uint32_t reply_length = 0;
    uint64_t sender = 0;
    ooos::module::VfsFileReply reply{};
    if (Call(kReceiveWithSender, reply_receive,
             reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
             reinterpret_cast<uint64_t>(&reply_length),
             reinterpret_cast<uint64_t>(&sender)) != 0 || sender != vfs_owner ||
        ooos::module::DecodeVfsFileReply(reply_wire, reply_length, &reply) !=
            ooos::module::VfsFileProtocolStatus::kOk ||
        reply.request_id != request.request_id ||
        reply.status != ooos::module::FilesystemStatus::kOk ||
        reply.total_length == 0 ||
        reply.total_length > sizeof(file_bytes) || reply.data_length == 0 ||
        (total_length != UINT32_MAX && reply.total_length != total_length) ||
        offset > reply.total_length ||
        reply.data_length > reply.total_length - offset) {
      read_ok = false;
      break;
    }
    total_length = reply.total_length;
    for (uint32_t index = 0; index < reply.data_length; ++index)
      file_bytes[offset + index] = reply.data[index];
    offset += reply.data_length;
  }
  (void)Call(kClose, reply_receive);
  return read_ok && offset == total_length &&
         ooos::module::DecodeKeyboardLayout(file_bytes, total_length, layout);
}

bool RegisterService(uint32_t discovery_endpoint, uint32_t service_endpoint,
                     uint32_t request_id) {
  uint32_t discovery_send = kInvalidHandle;
  uint32_t reply_receive = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  uint64_t discovery_owner = 0;
  if (Call(kOpenSendHandleWithOwner, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send),
           reinterpret_cast<uint64_t>(&discovery_owner)) != 0 ||
      !CreateReplyEndpoint(&reply_receive, &reply_endpoint)) {
    if (discovery_send != kInvalidHandle) (void)Call(kClose, discovery_send);
    return false;
  }
  ooos::DiscoveryRequestMessage request{};
  request.version = ooos::kDiscoveryProtocolVersion;
  request.request_id = request_id;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = service_endpoint;
  request.name_length = ooos::module::kKeyboardServiceNameBytes;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = ooos::module::kKeyboardServiceName[index];
  uint8_t wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t wire_length = 0;
  bool registered =
      ooos::EncodeDiscoveryRequest(request, wire, sizeof(wire), &wire_length) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      Call(kSend, discovery_send, reinterpret_cast<uint64_t>(wire),
           wire_length) == 0;
  uint8_t reply_wire[10]{};
  uint32_t reply_length = 0;
  uint64_t sender = 0;
  ooos::DiscoveryReplyMessage reply{};
  registered = registered &&
      Call(kReceiveWithSender, reply_receive,
           reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
           reinterpret_cast<uint64_t>(&reply_length),
           reinterpret_cast<uint64_t>(&sender)) == 0 &&
      sender == discovery_owner &&
      ooos::DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      reply.request_id == request_id &&
      reply.status == ooos::ServiceStatus::kOk &&
      reply.endpoint == service_endpoint;
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, reply_receive);
  return registered;
}

struct EventQueue {
  ooos::module::KeyboardKeyEvent events[kMaximumQueuedEvents]{};
  uint32_t head = 0;
  uint32_t count = 0;
};

void Reply(uint64_t sender, const ooos::module::KeyboardRequest& request,
           const ooos::module::KeyboardReply& reply) {
  uint32_t send_handle = kInvalidHandle;
  uint64_t owner = 0;
  if (Call(kOpenSendHandleWithOwner, request.reply_endpoint,
           reinterpret_cast<uint64_t>(&send_handle),
           reinterpret_cast<uint64_t>(&owner)) != 0 || owner != sender) {
    if (send_handle != kInvalidHandle) (void)Call(kClose, send_handle);
    return;
  }
  uint8_t wire[ooos::module::kKeyboardReplyHeaderBytes +
               ooos::module::kKeyboardEventBytes]{};
  uint32_t wire_length = 0;
  if (ooos::module::EncodeKeyboardReply(reply, wire, sizeof(wire),
                                         &wire_length))
    (void)Call(kSend, send_handle, reinterpret_cast<uint64_t>(wire),
               wire_length);
  (void)Call(kClose, send_handle);
}

void HandleRequest(const uint8_t* bytes, uint32_t length, uint64_t sender,
                   uint64_t trusted_driver, const ooos::module::KeyboardLayout&
                                                 layout,
                   ooos::module::Set1KeyboardState* state, EventQueue* queue) {
  ooos::module::KeyboardRequest request{};
  if (!ooos::module::DecodeKeyboardRequest(bytes, length, &request)) return;
  ooos::module::KeyboardReply reply{};
  reply.request_id = request.request_id;
  reply.status = ooos::module::KeyboardStatus::kOk;
  if (request.operation ==
      ooos::module::KeyboardOperation::kSubmitSet1Byte) {
    if (sender != trusted_driver) {
      reply.status = ooos::module::KeyboardStatus::kPermissionDenied;
    } else {
      ooos::module::KeyboardKeyEvent event{};
      if (ooos::module::DecodeSet1KeyboardByte(state, layout, request.byte,
                                                &event)) {
        if (queue->count < kMaximumQueuedEvents) {
          const uint32_t index =
              (queue->head + queue->count) % kMaximumQueuedEvents;
          queue->events[index] = event;
          ++queue->count;
        }
      }
    }
  } else if (queue->count == 0) {
    reply.status = ooos::module::KeyboardStatus::kNoEvent;
  } else {
    reply.event = queue->events[queue->head];
    reply.has_event = true;
    queue->head = (queue->head + 1) % kMaximumQueuedEvents;
    --queue->count;
  }
  Reply(sender, request, reply);
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != kStartupV3 ||
      Read32(startup_info + 4) != 0 || Read64(startup_info + 12) == 0)
    Exit(1);
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  const uint64_t trusted_driver = Read64(startup_info + 12);
  uint32_t vfs_send = kInvalidHandle;
  uint64_t vfs_owner = 0;
  ooos::module::KeyboardLayout layout{};
  bool loaded = false;
  for (uint32_t attempt = 0; attempt < kMaximumLayoutAttempts && !loaded;
       ++attempt) {
    if (vfs_send == kInvalidHandle)
      (void)LookupVfs(discovery_endpoint, &vfs_send, &vfs_owner);
    if (vfs_send != kInvalidHandle) {
      loaded = LoadLayout(vfs_send, vfs_owner, &g_layout_request_id, &layout);
    }
    if (!loaded)
      (void)Call(kSleepMilliseconds, 20);
  }
  if (vfs_send != kInvalidHandle) (void)Call(kClose, vfs_send);
  if (!loaded) Exit(1);

  uint32_t receive_handle = 0;
  uint32_t service_endpoint = 0;
  if (!CreateReplyEndpoint(&receive_handle, &service_endpoint) ||
      !RegisterService(discovery_endpoint, service_endpoint, 0x4B424501))
    Exit(1);

  EventQueue queue{};
  ooos::module::Set1KeyboardState state{};
  uint8_t request_wire[ooos::module::kKeyboardMaximumMessageBytes]{};
  for (;;) {
    uint32_t length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, receive_handle,
             reinterpret_cast<uint64_t>(request_wire), sizeof(request_wire),
             reinterpret_cast<uint64_t>(&length),
             reinterpret_cast<uint64_t>(&sender)) != 0) {
      Exit(1);
    }
    HandleRequest(request_wire, length, sender, trusted_driver, layout, &state,
                  &queue);
  }
}
