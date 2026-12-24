#include <stdint.h>

#include "ooos/boot_image_protocol.h"
#include "ooos/discovery_protocol.h"
#include "ooos/folder_protocol.h"
#include "ooos/module_smoke_protocol.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceive = 3;
constexpr uint64_t kClose = 6;
constexpr uint64_t kExit = 7;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandle = 9;
constexpr uint8_t kDiscoveryVersion = 1;
constexpr uint8_t kDiscoveryRegister = 2;
constexpr uint32_t kDiscoveryRequestId = 0x534d4f4bu;

uint64_t Call(uint64_t number, uint64_t first = 0, uint64_t second = 0,
              uint64_t third = 0, uint64_t fourth = 0) {
  register uint64_t r10 __asm__("r10") = fourth;
  __asm__ volatile("int $0x80"
                   : "+a"(number)
                   : "D"(first), "S"(second), "d"(third), "r"(r10)
                   : "memory");
  return number;
}

void Write32(uint8_t* bytes, uint32_t value) {
  ooos::module::WriteLittleEndian32(bytes, value);
}

uint32_t Read32(const uint8_t* bytes) {
  return ooos::module::ReadLittleEndian32(bytes);
}

[[noreturn]] void Fail() {
  for (;;) __asm__ volatile("ud2");
}

[[noreturn]] void Exit() {
  (void)Call(kExit);
  for (;;) __asm__ volatile("pause");
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != 2) Fail();
  const uint32_t startup_handle_count = Read32(startup_info + 4);
  if (startup_handle_count < 1) Fail();
  const uint32_t boot_image_handle = Read32(startup_info + 12);
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  if (discovery_endpoint == 0) Fail();

  uint32_t discovery_send = 0;
  uint32_t service_receive = 0;
  uint32_t service_endpoint = 0;
  uint32_t reply_receive = 0;
  uint32_t reply_endpoint = 0;
  if (Call(kOpenSendHandle, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send)) != 0 ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&service_receive),
           reinterpret_cast<uint64_t>(&service_endpoint)) != 0 ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&reply_receive),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    Fail();
  }

  uint32_t image_reply_receive = 0;
  uint32_t image_reply_endpoint = 0;
  if (Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&image_reply_receive),
           reinterpret_cast<uint64_t>(&image_reply_endpoint)) != 0) {
    Fail();
  }
  uint8_t image_request[ooos::module::kBootImageRequestBytes]{};
  if (!ooos::module::EncodeBootImageReadRequest(
          ooos::module::BootImageReadRequest{0x494d4701u, image_reply_endpoint,
                                             0, 8},
          image_request, sizeof(image_request)) ||
      Call(kSend, boot_image_handle,
           reinterpret_cast<uint64_t>(image_request), sizeof(image_request)) !=
          0) {
    Fail();
  }
  uint8_t image_reply_wire[ooos::module::kBootImageReplyHeaderBytes + 8]{};
  uint32_t image_reply_length = 0;
  if (Call(kReceive, image_reply_receive,
           reinterpret_cast<uint64_t>(image_reply_wire),
           sizeof(image_reply_wire),
           reinterpret_cast<uint64_t>(&image_reply_length)) != 0) {
    Fail();
  }
  ooos::module::BootImageReadReply image_reply{};
  if (!ooos::module::DecodeBootImageReadReply(
          image_reply_wire, image_reply_length, &image_reply) ||
      image_reply.request_id != 0x494d4701u ||
      image_reply.status != ooos::module::BootImageStatus::kOk ||
      image_reply.length != 8 || image_reply.image_size < 8 ||
      image_reply.bytes[0] != 'O' || image_reply.bytes[1] != 'O' ||
      image_reply.bytes[2] != 'O' || image_reply.bytes[3] != 'E' ||
      image_reply.bytes[4] != 'R' || image_reply.bytes[5] != 'O' ||
      image_reply.bytes[6] != 'F' || image_reply.bytes[7] != 'S') {
    Fail();
  }

  constexpr char kServiceName[] = "module-smoke";
  constexpr uint32_t kServiceNameLength = sizeof(kServiceName) - 1;
  uint8_t request[15 + kServiceNameLength]{};
  request[0] = kDiscoveryVersion;
  Write32(request + 1, kDiscoveryRequestId);
  request[5] = kDiscoveryRegister;
  Write32(request + 6, reply_endpoint);
  Write32(request + 10, service_endpoint);
  request[14] = kServiceNameLength;
  for (uint32_t index = 0; index < kServiceNameLength; ++index)
    request[15 + index] = static_cast<uint8_t>(kServiceName[index]);
  if (Call(kSend, discovery_send, reinterpret_cast<uint64_t>(request),
           sizeof(request)) != 0) {
    Fail();
  }

  uint8_t reply[10]{};
  uint32_t reply_length = 0;
  if (Call(kReceive, reply_receive, reinterpret_cast<uint64_t>(reply),
           sizeof(reply), reinterpret_cast<uint64_t>(&reply_length)) != 0 ||
      reply_length != sizeof(reply) || reply[0] != kDiscoveryVersion ||
      Read32(reply + 1) != kDiscoveryRequestId || reply[5] != 0 ||
      Read32(reply + 6) != service_endpoint) {
    Fail();
  }

  uint32_t vfs_endpoint = 0;
  for (uint32_t attempt = 0; attempt < 64 && vfs_endpoint == 0; ++attempt) {
    ooos::DiscoveryRequestMessage vfs_lookup{};
    vfs_lookup.version = ooos::kDiscoveryProtocolVersion;
    vfs_lookup.request_id = 0x534d4f4bu + attempt;
    vfs_lookup.request = ooos::DiscoveryRequest::kLookup;
    vfs_lookup.reply_endpoint = reply_endpoint;
    vfs_lookup.name_length = 3;
    vfs_lookup.name[0] = 'v';
    vfs_lookup.name[1] = 'f';
    vfs_lookup.name[2] = 's';
    uint8_t vfs_lookup_wire[ooos::kMaximumDiscoveryMessageSize]{};
    uint32_t vfs_lookup_length = 0;
    if (ooos::EncodeDiscoveryRequest(vfs_lookup, vfs_lookup_wire,
                                     sizeof(vfs_lookup_wire),
                                     &vfs_lookup_length) !=
            ooos::DiscoveryProtocolStatus::kOk ||
        Call(kSend, discovery_send,
             reinterpret_cast<uint64_t>(vfs_lookup_wire), vfs_lookup_length) !=
            0) {
      Fail();
    }
    uint8_t vfs_lookup_reply_wire[10]{};
    uint32_t vfs_lookup_reply_length = 0;
    if (Call(kReceive, reply_receive,
             reinterpret_cast<uint64_t>(vfs_lookup_reply_wire),
             sizeof(vfs_lookup_reply_wire),
             reinterpret_cast<uint64_t>(&vfs_lookup_reply_length)) != 0) {
      Fail();
    }
    ooos::DiscoveryReplyMessage vfs_lookup_reply{};
    if (ooos::DecodeDiscoveryReply(vfs_lookup_reply_wire,
                                   vfs_lookup_reply_length,
                                   &vfs_lookup_reply) !=
            ooos::DiscoveryProtocolStatus::kOk ||
        vfs_lookup_reply.request_id != vfs_lookup.request_id) {
      Fail();
    }
    if (vfs_lookup_reply.status == ooos::ServiceStatus::kOk) {
      vfs_endpoint = vfs_lookup_reply.endpoint;
    } else if (vfs_lookup_reply.status != ooos::ServiceStatus::kNotFound) {
      Fail();
    }
  }
  if (vfs_endpoint == 0) Fail();
  uint32_t vfs_send = 0;
  if (Call(kOpenSendHandle, vfs_endpoint,
           reinterpret_cast<uint64_t>(&vfs_send)) != 0) {
    Fail();
  }

  // Bad client input must not take down the long-lived VFS process.
  uint8_t malformed_folder_request[ooos::kFolderRequestHeaderBytes]{};
  if (Call(kSend, vfs_send,
           reinterpret_cast<uint64_t>(malformed_folder_request),
           sizeof(malformed_folder_request)) != 0) {
    Fail();
  }

  ooos::FolderRequestMessage invalid_mount{};
  invalid_mount.version = ooos::kFolderProtocolVersion;
  invalid_mount.request_id = 0x56465301u;
  invalid_mount.request = ooos::FolderRequest::kMount;
  invalid_mount.service = vfs_endpoint;
  invalid_mount.reply_endpoint = reply_endpoint;
  uint8_t folder_request_wire[ooos::kMaximumFolderMessageSize]{};
  uint32_t folder_request_length = 0;
  if (ooos::EncodeFolderRequest(invalid_mount, folder_request_wire,
                                sizeof(folder_request_wire),
                                &folder_request_length) !=
          ooos::FolderProtocolStatus::kOk ||
      Call(kSend, vfs_send, reinterpret_cast<uint64_t>(folder_request_wire),
           folder_request_length) != 0) {
    Fail();
  }
  uint8_t folder_reply_wire[18]{};
  uint32_t folder_reply_length = 0;
  if (Call(kReceive, reply_receive,
           reinterpret_cast<uint64_t>(folder_reply_wire),
           sizeof(folder_reply_wire),
           reinterpret_cast<uint64_t>(&folder_reply_length)) != 0) {
    Fail();
  }
  ooos::FolderReplyMessage folder_reply{};
  if (ooos::DecodeFolderReply(folder_reply_wire, folder_reply_length,
                              &folder_reply) !=
          ooos::FolderProtocolStatus::kOk ||
      folder_reply.request_id != invalid_mount.request_id ||
      folder_reply.status != ooos::ServiceStatus::kInvalidMount) {
    Fail();
  }

  ooos::FolderRequestMessage create_folder{};
  create_folder.version = ooos::kFolderProtocolVersion;
  create_folder.request_id = 0x56465302u;
  create_folder.request = ooos::FolderRequest::kCreate;
  create_folder.folder = 1;
  create_folder.reply_endpoint = reply_endpoint;
  create_folder.name_length = 5;
  create_folder.name[0] = 'p';
  create_folder.name[1] = 'r';
  create_folder.name[2] = 'o';
  create_folder.name[3] = 'b';
  create_folder.name[4] = 'e';
  if (ooos::EncodeFolderRequest(create_folder, folder_request_wire,
                                sizeof(folder_request_wire),
                                &folder_request_length) !=
          ooos::FolderProtocolStatus::kOk ||
      Call(kSend, vfs_send, reinterpret_cast<uint64_t>(folder_request_wire),
           folder_request_length) != 0) {
    Fail();
  }
  folder_reply_length = 0;
  if (Call(kReceive, reply_receive,
           reinterpret_cast<uint64_t>(folder_reply_wire),
           sizeof(folder_reply_wire),
           reinterpret_cast<uint64_t>(&folder_reply_length)) != 0) {
    Fail();
  }
  folder_reply = ooos::FolderReplyMessage{};
  if (ooos::DecodeFolderReply(folder_reply_wire, folder_reply_length,
                              &folder_reply) !=
          ooos::FolderProtocolStatus::kOk ||
      folder_reply.request_id != create_folder.request_id ||
      folder_reply.status != ooos::ServiceStatus::kOk ||
      folder_reply.folder != 2) {
    Fail();
  }
  (void)Call(kClose, vfs_send);

  uint8_t echo_request[64]{};
  uint32_t echo_request_length = 0;
  if (Call(kReceive, service_receive, reinterpret_cast<uint64_t>(echo_request),
           sizeof(echo_request),
           reinterpret_cast<uint64_t>(&echo_request_length)) != 0 ||
      echo_request_length < ooos::module::kEchoRequestHeaderBytes) {
    Fail();
  }
  ooos::module::EchoRequestView decoded_request{};
  if (!ooos::module::DecodeEchoRequest(echo_request, echo_request_length,
                                       &decoded_request)) {
    Fail();
  }
  uint32_t reply_send = 0;
  if (Call(kOpenSendHandle, decoded_request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send)) != 0) {
    Fail();
  }
  uint8_t echo_reply[ooos::module::kEchoReplyHeaderBytes +
                     ooos::module::kEchoMaximumPayloadBytes]{};
  uint32_t echo_reply_length = 0;
  if (!ooos::module::EncodeEchoReply(
          decoded_request.payload, decoded_request.payload_length, echo_reply,
          sizeof(echo_reply), &echo_reply_length)) {
    Fail();
  }
  if (Call(kSend, reply_send, reinterpret_cast<uint64_t>(echo_reply),
           echo_reply_length) != 0) {
    Fail();
  }
  Exit();
}
