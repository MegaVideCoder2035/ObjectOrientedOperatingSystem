#include <stdint.h>

#include "ooos/block_protocol.h"
#include "ooos/discovery_protocol.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceive = 3;
constexpr uint64_t kClose = 6;
constexpr uint64_t kExit = 7;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandle = 9;
constexpr uint64_t kReceiveWithSender = 10;
constexpr uint64_t kOpenSendHandleWithOwner = 11;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kStartupInfoVersion = 2;
constexpr uint32_t kRamBlockSize = 512;
constexpr uint32_t kRamBlockCount = 128;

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
  (void)Call(kExit);
  for (;;) __asm__ volatile("pause");
}

uint8_t g_storage[kRamBlockSize * kRamBlockCount]{};
uint8_t g_request_wire[ooos::module::kBlockMaximumMessageBytes]{};
uint8_t g_reply_wire[ooos::module::kBlockMaximumMessageBytes]{};
ooos::module::BlockRequest g_request{};
ooos::module::BlockReply g_reply{};

bool Register(uint32_t discovery_endpoint, uint32_t service_endpoint) {
  uint32_t discovery_send = kInvalidHandle;
  uint32_t reply_receive = 0;
  uint32_t reply_endpoint = 0;
  if (Call(kOpenSendHandle, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send)) != 0 ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&reply_receive),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    return false;
  }
  ooos::DiscoveryRequestMessage request{};
  request.version = ooos::kDiscoveryProtocolVersion;
  request.request_id = 0x52414d01u;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = service_endpoint;
  request.name_length = 9;
  const char name[] = "ram-block";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = name[index];
  uint8_t wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t length = 0;
  if (ooos::EncodeDiscoveryRequest(request, wire, sizeof(wire), &length) !=
          ooos::DiscoveryProtocolStatus::kOk ||
      Call(kSend, discovery_send, reinterpret_cast<uint64_t>(wire), length) !=
          0) {
    return false;
  }
  uint8_t response[10]{};
  uint32_t response_length = 0;
  if (Call(kReceive, reply_receive, reinterpret_cast<uint64_t>(response),
           sizeof(response), reinterpret_cast<uint64_t>(&response_length)) != 0) {
    return false;
  }
  ooos::DiscoveryReplyMessage decoded{};
  const bool okay =
      ooos::DecodeDiscoveryReply(response, response_length, &decoded) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      decoded.request_id == request.request_id &&
      decoded.status == ooos::ServiceStatus::kOk &&
      decoded.endpoint == service_endpoint;
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, reply_receive);
  return okay;
}

bool InRange(uint64_t first_block, uint32_t block_count) {
  return block_count != 0 && first_block <= kRamBlockCount &&
         block_count <= kRamBlockCount - first_block;
}

bool Handle(const uint8_t* input, uint32_t input_length,
            uint64_t sender, uint32_t* reply_length) {
  if (ooos::module::DecodeBlockRequest(input, input_length, &g_request) !=
      ooos::module::BlockProtocolStatus::kOk) {
    return false;
  }
  uint32_t reply_send = kInvalidHandle;
  uint64_t reply_owner = 0;
  if (Call(kOpenSendHandleWithOwner, g_request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send),
           reinterpret_cast<uint64_t>(&reply_owner)) != 0 ||
      reply_owner != sender) {
    if (reply_send != kInvalidHandle) (void)Call(kClose, reply_send);
    return false;
  }

  g_reply = ooos::module::BlockReply{};
  g_reply.version = ooos::module::kBlockProtocolVersion;
  g_reply.request_id = g_request.request_id;
  g_reply.status = ooos::module::BlockStatus::kInvalidRequest;
  if (g_request.operation == ooos::module::BlockOperation::kGeometry) {
    g_reply.status = ooos::module::BlockStatus::kOk;
    g_reply.block_size = kRamBlockSize;
    g_reply.total_blocks = kRamBlockCount;
  } else if (g_request.operation == ooos::module::BlockOperation::kFlush) {
    g_reply.status = ooos::module::BlockStatus::kOk;
    g_reply.block_size = kRamBlockSize;
    g_reply.total_blocks = kRamBlockCount;
  } else if (!InRange(g_request.first_block, g_request.block_count)) {
    g_reply.status = ooos::module::BlockStatus::kOutOfRange;
  } else {
    const uint32_t byte_count = g_request.block_count * kRamBlockSize;
    const uint32_t byte_offset =
        static_cast<uint32_t>(g_request.first_block) * kRamBlockSize;
    if (byte_count > ooos::module::kBlockMaximumTransferBytes) {
      g_reply.status = ooos::module::BlockStatus::kInvalidRequest;
    } else if (g_request.operation == ooos::module::BlockOperation::kRead) {
      g_reply.status = ooos::module::BlockStatus::kOk;
      g_reply.block_size = kRamBlockSize;
      g_reply.total_blocks = kRamBlockCount;
      g_reply.transferred_bytes = byte_count;
      for (uint32_t index = 0; index < byte_count; ++index)
        g_reply.data[index] = g_storage[byte_offset + index];
    } else if (g_request.operation == ooos::module::BlockOperation::kWrite) {
      if (g_request.data_length != byte_count) {
        g_reply.status = ooos::module::BlockStatus::kInvalidRequest;
      } else {
        for (uint32_t index = 0; index < byte_count; ++index)
          g_storage[byte_offset + index] = g_request.data[index];
        g_reply.status = ooos::module::BlockStatus::kOk;
        g_reply.block_size = kRamBlockSize;
        g_reply.total_blocks = kRamBlockCount;
      }
    }
  }
  const bool encoded = ooos::module::EncodeBlockReply(
                           g_reply, g_reply_wire, sizeof(g_reply_wire),
                           reply_length) ==
                       ooos::module::BlockProtocolStatus::kOk;
  if (encoded)
    (void)Call(kSend, reply_send,
               reinterpret_cast<uint64_t>(g_reply_wire), *reply_length);
  (void)Call(kClose, reply_send);
  return encoded;
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  const uint32_t startup_version =
      startup_info == nullptr ? 0 : Read32(startup_info);
  if (startup_info == nullptr ||
      (startup_version != kStartupInfoVersion && startup_version != 3) ||
      Read32(startup_info + 4) != 0 || Read32(startup_info + 8) == 0) {
    Fail();
  }
  uint32_t receive_handle = 0;
  uint32_t service_endpoint = 0;
  if (Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&receive_handle),
           reinterpret_cast<uint64_t>(&service_endpoint)) != 0 ||
      !Register(Read32(startup_info + 8), service_endpoint)) {
    Fail();
  }
  for (;;) {
    uint32_t length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, receive_handle,
             reinterpret_cast<uint64_t>(g_request_wire),
             sizeof(g_request_wire), reinterpret_cast<uint64_t>(&length),
             reinterpret_cast<uint64_t>(&sender)) != 0) {
      Fail();
    }
    uint32_t reply_length = 0;
    (void)Handle(g_request_wire, length, sender, &reply_length);
  }
}
