#include <stdint.h>

#include "ooos/boot_image_protocol.h"
#include "ooos/block_protocol.h"
#include "ooos/discovery_protocol.h"
#include "ooos/folder_protocol.h"
#include "ooos/filesystem_protocol.h"
#include "ooos/module_smoke_protocol.h"
#include "ooos/native_syscall.h"
#include "ooos/vfs_file_protocol.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceive = 3;
constexpr uint64_t kClose = 6;
constexpr uint64_t kExit = 7;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandle = 9;
constexpr uint64_t kDeviceDmaAllocate =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceDmaAllocate);
constexpr uint64_t kDeviceDmaFree =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceDmaFree);
constexpr uint64_t kDevicePciConfigRead = static_cast<uint64_t>(
    ooos::module::NativeSyscall::kDevicePciConfigRead);
constexpr uint64_t kDevicePciSetBusMaster = static_cast<uint64_t>(
    ooos::module::NativeSyscall::kDevicePciSetBusMaster);
constexpr uint64_t kDeviceMmioRead =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceMmioRead);
constexpr uint64_t kDeviceMmioWrite =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceMmioWrite);
constexpr uint8_t kDiscoveryVersion = 1;
constexpr uint8_t kDiscoveryRegister = 2;
constexpr uint32_t kDiscoveryRequestId = 0x534d4f4bu;
constexpr uint64_t kDmaSmokeAddress = 0x803FFF9000ULL;
constexpr uint64_t kQueueDescriptorAddress = 0x803FFF6000ULL;
constexpr uint64_t kQueueAvailableAddress = 0x803FFF7000ULL;
constexpr uint64_t kQueueUsedAddress = 0x803FFF8000ULL;
constexpr uint64_t kDmaSmokePattern = 0x4F4F4F53444D4131ULL;

uint8_t g_block_request_wire[ooos::module::kBlockMaximumMessageBytes]{};
uint8_t g_block_reply_wire[ooos::module::kBlockMaximumMessageBytes]{};
ooos::module::BlockRequest g_block_request{};
ooos::module::BlockReply g_block_reply{};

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

bool MmioRead(uint32_t device_handle, uint32_t offset, uint32_t width,
              uint32_t* value) {
  return Call(kDeviceMmioRead, device_handle, 1, offset, width,
              reinterpret_cast<uint64_t>(value)) == 0;
}

bool MmioWrite(uint32_t device_handle, uint32_t offset, uint32_t width,
               uint32_t value) {
  return Call(kDeviceMmioWrite, device_handle, 1, offset, width, value) == 0;
}

bool AllocateDma(uint32_t device_handle, uint64_t user_address,
                 uint64_t* iova) {
  return Call(kDeviceDmaAllocate, device_handle, user_address,
              reinterpret_cast<uint64_t>(iova)) == 0;
}

bool FreeDma(uint32_t device_handle, uint64_t user_address) {
  return Call(kDeviceDmaFree, device_handle, user_address) == 0;
}

void ClearDmaPage(uint64_t user_address) {
  volatile uint64_t* words = reinterpret_cast<volatile uint64_t*>(user_address);
  for (uint32_t index = 0; index < 512; ++index) words[index] = 0;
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

bool BlockCall(uint32_t send_handle, uint32_t reply_receive,
               const ooos::module::BlockRequest& request,
               ooos::module::BlockReply* reply) {
  uint32_t request_length = 0;
  if (ooos::module::EncodeBlockRequest(
          request, g_block_request_wire, sizeof(g_block_request_wire),
          &request_length) != ooos::module::BlockProtocolStatus::kOk ||
      Call(kSend, send_handle,
           reinterpret_cast<uint64_t>(g_block_request_wire), request_length) !=
          0) {
    return false;
  }
  uint32_t reply_length = 0;
  return Call(kReceive, reply_receive,
              reinterpret_cast<uint64_t>(g_block_reply_wire),
              sizeof(g_block_reply_wire),
              reinterpret_cast<uint64_t>(&reply_length)) == 0 &&
         ooos::module::DecodeBlockReply(g_block_reply_wire, reply_length,
                                         reply) ==
             ooos::module::BlockProtocolStatus::kOk &&
         reply->request_id == request.request_id;
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != 2) Fail();
  const uint32_t startup_handle_count = Read32(startup_info + 4);
  if (startup_handle_count < 1) Fail();
  const uint32_t boot_image_handle = Read32(startup_info + 12);
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  if (discovery_endpoint == 0) Fail();

  if (startup_handle_count >= 2) {
    const uint32_t device_handle = Read32(startup_info + 16);
    uint32_t pci_identity = 0;
    if (Call(kDevicePciConfigRead, device_handle, 0, 4,
             reinterpret_cast<uint64_t>(&pci_identity)) != 0 ||
        (pci_identity & 0xFFFFu) != 0x1AF4u ||
        ((pci_identity >> 16) != 0x1001u &&
         (pci_identity >> 16) != 0x1042u)) {
      Fail();
    }
    uint32_t feature_selector = 0;
    if (Call(kDeviceMmioRead, device_handle, 1, 0, 4,
             reinterpret_cast<uint64_t>(&feature_selector)) != 0 ||
        Call(kDeviceMmioWrite, device_handle, 1, 0, 4,
             feature_selector) != 0 ||
        Call(kDeviceMmioWrite, device_handle, 1, 20, 1, 0) != 0) {
      Fail();
    }
    uint32_t queue_count = 0;
    uint32_t queue_size = 0;
    if (Call(kDeviceMmioRead, device_handle, 1, 18, 2,
             reinterpret_cast<uint64_t>(&queue_count)) != 0 ||
        Call(kDeviceMmioRead, device_handle, 1, 24, 2,
             reinterpret_cast<uint64_t>(&queue_size)) != 0 ||
        queue_count == 0 || queue_size == 0 || queue_size > 256 ||
        (queue_size & (queue_size - 1)) != 0 ||
        Call(kDeviceMmioWrite, device_handle, 1, 22, 2, 0) != 0) {
      Fail();
    }
    // Distinct ring bases are not backed by this process's approved DMA pages.
    // The kernel must reject queue_enable before the value reaches hardware.
    const uint32_t unowned_ring_bases[] = {0x400000, 0, 0x401000, 0,
                                           0x402000, 0};
    for (uint32_t index = 0; index < 6; ++index) {
      if (Call(kDeviceMmioWrite, device_handle, 1, 32 + index * 4, 4,
               unowned_ring_bases[index]) != 0) {
        Fail();
      }
    }
    if (Call(kDeviceMmioWrite, device_handle, 1, 28, 2, 1) == 0) Fail();
    if (Call(kDevicePciSetBusMaster, device_handle, 1) == 0) Fail();
    uint32_t pci_command = 0;
    if (Call(kDevicePciConfigRead, device_handle, 4, 2,
             reinterpret_cast<uint64_t>(&pci_command)) != 0 ||
        (pci_command & 4u) != 0) {
      Fail();
    }
    if (queue_size < 8 || MmioWrite(device_handle, 20, 1, 1) == false ||
        !MmioWrite(device_handle, 20, 1, 3) ||
        !MmioWrite(device_handle, 0, 4, 1)) {
      Fail();
    }
    uint32_t high_device_features = 0;
    if (!MmioRead(device_handle, 4, 4, &high_device_features) ||
        (high_device_features & 3u) != 3u ||
        !MmioWrite(device_handle, 8, 4, 0) ||
        !MmioWrite(device_handle, 12, 4, 0) ||
        !MmioWrite(device_handle, 8, 4, 1) ||
        !MmioWrite(device_handle, 12, 4, 3) ||
        !MmioWrite(device_handle, 20, 1, 11)) {
      Fail();
    }
    uint32_t device_status = 0;
    if (!MmioRead(device_handle, 20, 1, &device_status) ||
        (device_status & 8u) == 0) {
      Fail();
    }

    uint64_t descriptor_iova = 0;
    uint64_t available_iova = 0;
    uint64_t used_iova = 0;
    if (!AllocateDma(device_handle, kQueueDescriptorAddress,
                     &descriptor_iova) ||
        !AllocateDma(device_handle, kQueueAvailableAddress, &available_iova) ||
        !AllocateDma(device_handle, kQueueUsedAddress, &used_iova)) {
      Fail();
    }
    ClearDmaPage(kQueueDescriptorAddress);
    ClearDmaPage(kQueueAvailableAddress);
    ClearDmaPage(kQueueUsedAddress);
    if (!MmioWrite(device_handle, 22, 2, 0) ||
        !MmioWrite(device_handle, 24, 2, 8) ||
        !MmioWrite(device_handle, 32, 4,
                   static_cast<uint32_t>(descriptor_iova)) ||
        !MmioWrite(device_handle, 36, 4,
                   static_cast<uint32_t>(descriptor_iova >> 32)) ||
        !MmioWrite(device_handle, 40, 4,
                   static_cast<uint32_t>(available_iova)) ||
        !MmioWrite(device_handle, 44, 4,
                   static_cast<uint32_t>(available_iova >> 32)) ||
        !MmioWrite(device_handle, 48, 4,
                   static_cast<uint32_t>(used_iova)) ||
        !MmioWrite(device_handle, 52, 4,
                   static_cast<uint32_t>(used_iova >> 32)) ||
        !MmioWrite(device_handle, 28, 2, 1) ||
        !MmioWrite(device_handle, 20, 1, 15) ||
        Call(kDevicePciSetBusMaster, device_handle, 1) != 0) {
      Fail();
    }
    if (Call(kDevicePciConfigRead, device_handle, 4, 2,
             reinterpret_cast<uint64_t>(&pci_command)) != 0 ||
        (pci_command & 4u) == 0 || !MmioWrite(device_handle, 28, 2, 0) ||
        Call(kDevicePciSetBusMaster, device_handle, 0) != 0 ||
        Call(kDevicePciConfigRead, device_handle, 4, 2,
             reinterpret_cast<uint64_t>(&pci_command)) != 0 ||
        (pci_command & 4u) != 0 || !MmioWrite(device_handle, 20, 1, 0) ||
        !FreeDma(device_handle, kQueueDescriptorAddress) ||
        !FreeDma(device_handle, kQueueAvailableAddress) ||
        !FreeDma(device_handle, kQueueUsedAddress)) {
      Fail();
    }
    uint64_t dma_iova = 0;
    if (Call(kDeviceDmaAllocate, device_handle, kDmaSmokeAddress,
             reinterpret_cast<uint64_t>(&dma_iova)) != 0 ||
        dma_iova < 0x200000) {
      Fail();
    }
    volatile uint64_t* dma_page =
        reinterpret_cast<volatile uint64_t*>(kDmaSmokeAddress);
    *dma_page = kDmaSmokePattern;
    if (*dma_page != kDmaSmokePattern ||
        Call(kDeviceDmaFree, device_handle, kDmaSmokeAddress) != 0) {
      Fail();
    }
  }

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

  uint32_t erofs_endpoint = 0;
  for (uint32_t attempt = 0; attempt < 1024 && erofs_endpoint == 0; ++attempt) {
    ooos::DiscoveryRequestMessage lookup{};
    lookup.version = ooos::kDiscoveryProtocolVersion;
    lookup.request_id = 0x45524f00u + attempt;
    lookup.request = ooos::DiscoveryRequest::kLookup;
    lookup.reply_endpoint = reply_endpoint;
    lookup.name_length = 4;
    lookup.name[0] = 'e'; lookup.name[1] = 'r';
    lookup.name[2] = 'o'; lookup.name[3] = 'f';
    uint8_t lookup_wire[ooos::kMaximumDiscoveryMessageSize]{};
    uint32_t lookup_length = 0;
    if (ooos::EncodeDiscoveryRequest(lookup, lookup_wire, sizeof(lookup_wire),
                                     &lookup_length) !=
            ooos::DiscoveryProtocolStatus::kOk ||
        Call(kSend, discovery_send, reinterpret_cast<uint64_t>(lookup_wire),
             lookup_length) != 0) {
      Fail();
    }
    uint8_t lookup_reply_wire[10]{};
    uint32_t lookup_reply_length = 0;
    if (Call(kReceive, reply_receive,
             reinterpret_cast<uint64_t>(lookup_reply_wire),
             sizeof(lookup_reply_wire),
             reinterpret_cast<uint64_t>(&lookup_reply_length)) != 0) {
      Fail();
    }
    ooos::DiscoveryReplyMessage decoded{};
    if (ooos::DecodeDiscoveryReply(lookup_reply_wire, lookup_reply_length,
                                   &decoded) !=
            ooos::DiscoveryProtocolStatus::kOk ||
        decoded.request_id != lookup.request_id) {
      Fail();
    }
    if (decoded.status == ooos::ServiceStatus::kOk)
      erofs_endpoint = decoded.endpoint;
    else if (decoded.status != ooos::ServiceStatus::kNotFound)
      Fail();
  }
  if (erofs_endpoint == 0) Fail();
  uint32_t erofs_send = 0;
  if (Call(kOpenSendHandle, erofs_endpoint,
           reinterpret_cast<uint64_t>(&erofs_send)) != 0) {
    Fail();
  }
  auto FilesystemCall = [&](ooos::module::FilesystemRequest request,
                            ooos::module::FilesystemReply* decoded) {
    request.version = ooos::module::kFilesystemProtocolVersion;
    request.reply_endpoint = reply_endpoint;
    uint8_t wire[ooos::module::kFilesystemMaximumMessageBytes]{};
    uint32_t wire_length = 0;
    if (ooos::module::EncodeFilesystemRequest(request, wire, sizeof(wire),
                                               &wire_length) !=
            ooos::module::FilesystemProtocolStatus::kOk ||
        Call(kSend, erofs_send, reinterpret_cast<uint64_t>(wire), wire_length) !=
            0) {
      return false;
    }
    uint8_t response[ooos::module::kFilesystemReplyHeaderBytes +
                     ooos::module::kFilesystemMaximumName +
                     ooos::module::kFilesystemMaximumDataBytes]{};
    uint32_t response_length = 0;
    return Call(kReceive, reply_receive, reinterpret_cast<uint64_t>(response),
                sizeof(response),
                reinterpret_cast<uint64_t>(&response_length)) == 0 &&
           ooos::module::DecodeFilesystemReply(response, response_length,
                                                decoded) ==
               ooos::module::FilesystemProtocolStatus::kOk &&
           decoded->request_id == request.request_id;
  };
  ooos::module::FilesystemRequest fs_request{};
  fs_request.request_id = 0x45524f10u;
  fs_request.operation = ooos::module::FilesystemOperation::kMount;
  fs_request.mount_instance = 1;
  ooos::module::FilesystemReply fs_reply{};
  if (!FilesystemCall(fs_request, &fs_reply) ||
      fs_reply.status != ooos::module::FilesystemStatus::kOk) {
    Fail();
  }
  fs_request = ooos::module::FilesystemRequest{};
  fs_request.request_id = 0x45524f11u;
  fs_request.operation = ooos::module::FilesystemOperation::kEnumerate;
  fs_request.mount_instance = 1;
  if (!FilesystemCall(fs_request, &fs_reply) ||
      fs_reply.status != ooos::module::FilesystemStatus::kOk ||
      fs_reply.entry_type != ooos::module::FilesystemEntryType::kDirectory ||
      fs_reply.name_length != 4 || fs_reply.name[0] != 'b' ||
      fs_reply.name[1] != 'o' || fs_reply.name[2] != 'o' ||
      fs_reply.name[3] != 't') {
    Fail();
  }
  fs_request = ooos::module::FilesystemRequest{};
  fs_request.request_id = 0x45524f12u;
  fs_request.operation = ooos::module::FilesystemOperation::kLookup;
  fs_request.mount_instance = 1;
  fs_request.path_length = 3;
  fs_request.path[0] = 'e'; fs_request.path[1] = 't'; fs_request.path[2] = 'c';
  fs_request.name_length = 9;
  const char config_name[] = "boot.conf";
  for (uint32_t index = 0; index < fs_request.name_length; ++index)
    fs_request.name[index] = config_name[index];
  if (!FilesystemCall(fs_request, &fs_reply) ||
      fs_reply.status != ooos::module::FilesystemStatus::kOk ||
      fs_reply.total_length != 10 || fs_reply.object == 0) {
    Fail();
  }
  fs_request = ooos::module::FilesystemRequest{};
  fs_request.request_id = 0x45524f13u;
  fs_request.operation = ooos::module::FilesystemOperation::kRead;
  fs_request.mount_instance = 1;
  fs_request.object = fs_reply.object;
  fs_request.maximum_result_length = 10;
  if (!FilesystemCall(fs_request, &fs_reply) ||
      fs_reply.status != ooos::module::FilesystemStatus::kOk ||
      fs_reply.data_length != 10 || fs_reply.data[0] != 'v' ||
      fs_reply.data[9] != '\n') {
    Fail();
  }
  (void)Call(kClose, erofs_send);

  uint32_t ram_block_endpoint = 0;
  for (uint32_t attempt = 0; attempt < 1024 && ram_block_endpoint == 0;
       ++attempt) {
    ooos::DiscoveryRequestMessage lookup{};
    lookup.version = ooos::kDiscoveryProtocolVersion;
    lookup.request_id = 0x52414d10u + attempt;
    lookup.request = ooos::DiscoveryRequest::kLookup;
    lookup.reply_endpoint = reply_endpoint;
    lookup.name_length = 9;
    const char name[] = "ram-block";
    for (uint32_t index = 0; index < lookup.name_length; ++index)
      lookup.name[index] = name[index];
    uint8_t lookup_wire[ooos::kMaximumDiscoveryMessageSize]{};
    uint32_t lookup_length = 0;
    if (ooos::EncodeDiscoveryRequest(lookup, lookup_wire, sizeof(lookup_wire),
                                     &lookup_length) !=
            ooos::DiscoveryProtocolStatus::kOk ||
        Call(kSend, discovery_send, reinterpret_cast<uint64_t>(lookup_wire),
             lookup_length) != 0) {
      Fail();
    }
    uint8_t lookup_reply_wire[10]{};
    uint32_t lookup_reply_length = 0;
    if (Call(kReceive, reply_receive,
             reinterpret_cast<uint64_t>(lookup_reply_wire),
             sizeof(lookup_reply_wire),
             reinterpret_cast<uint64_t>(&lookup_reply_length)) != 0) {
      Fail();
    }
    ooos::DiscoveryReplyMessage decoded{};
    if (ooos::DecodeDiscoveryReply(lookup_reply_wire, lookup_reply_length,
                                   &decoded) !=
            ooos::DiscoveryProtocolStatus::kOk ||
        decoded.request_id != lookup.request_id) {
      Fail();
    }
    if (decoded.status == ooos::ServiceStatus::kOk)
      ram_block_endpoint = decoded.endpoint;
    else if (decoded.status != ooos::ServiceStatus::kNotFound)
      Fail();
  }
  uint32_t ram_block_send = 0;
  if (ram_block_endpoint == 0 ||
      Call(kOpenSendHandle, ram_block_endpoint,
           reinterpret_cast<uint64_t>(&ram_block_send)) != 0) {
    Fail();
  }
  g_block_request = ooos::module::BlockRequest{};
  g_block_request.version = ooos::module::kBlockProtocolVersion;
  g_block_request.request_id = 0x52414d20u;
  g_block_request.operation = ooos::module::BlockOperation::kGeometry;
  g_block_request.reply_endpoint = reply_endpoint;
  if (!BlockCall(ram_block_send, reply_receive, g_block_request,
                 &g_block_reply) ||
      g_block_reply.status != ooos::module::BlockStatus::kOk ||
      g_block_reply.block_size != 512 || g_block_reply.total_blocks != 128) {
    Fail();
  }
  g_block_request = ooos::module::BlockRequest{};
  g_block_request.version = ooos::module::kBlockProtocolVersion;
  g_block_request.request_id = 0x52414d21u;
  g_block_request.operation = ooos::module::BlockOperation::kWrite;
  g_block_request.reply_endpoint = reply_endpoint;
  g_block_request.first_block = 3;
  g_block_request.block_count = 1;
  g_block_request.data_length = 512;
  for (uint32_t index = 0; index < g_block_request.data_length; ++index)
    g_block_request.data[index] = static_cast<uint8_t>(index ^ 0x5A);
  if (!BlockCall(ram_block_send, reply_receive, g_block_request,
                 &g_block_reply) ||
      g_block_reply.status != ooos::module::BlockStatus::kOk ||
      g_block_reply.transferred_bytes != 0) {
    Fail();
  }
  g_block_request = ooos::module::BlockRequest{};
  g_block_request.version = ooos::module::kBlockProtocolVersion;
  g_block_request.request_id = 0x52414d22u;
  g_block_request.operation = ooos::module::BlockOperation::kRead;
  g_block_request.reply_endpoint = reply_endpoint;
  g_block_request.first_block = 3;
  g_block_request.block_count = 1;
  if (!BlockCall(ram_block_send, reply_receive, g_block_request,
                 &g_block_reply) ||
      g_block_reply.status != ooos::module::BlockStatus::kOk ||
      g_block_reply.transferred_bytes != 512) {
    Fail();
  }
  for (uint32_t index = 0; index < 512; ++index) {
    if (g_block_reply.data[index] != static_cast<uint8_t>(index ^ 0x5A))
      Fail();
  }
  (void)Call(kClose, ram_block_send);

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

  ooos::FolderRequestMessage create_erofs_folder{};
  create_erofs_folder.version = ooos::kFolderProtocolVersion;
  create_erofs_folder.request_id = 0x56465305u;
  create_erofs_folder.request = ooos::FolderRequest::kCreate;
  create_erofs_folder.folder = 1;
  create_erofs_folder.reply_endpoint = reply_endpoint;
  create_erofs_folder.name_length = 5;
  create_erofs_folder.name[0] = 'e'; create_erofs_folder.name[1] = 'r';
  create_erofs_folder.name[2] = 'o'; create_erofs_folder.name[3] = 'f';
  create_erofs_folder.name[4] = 's';
  if (ooos::EncodeFolderRequest(create_erofs_folder, folder_request_wire,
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
      folder_reply.request_id != create_erofs_folder.request_id ||
      folder_reply.status != ooos::ServiceStatus::kOk ||
      folder_reply.folder != 3) {
    Fail();
  }

  ooos::FolderRequestMessage mount_erofs{};
  mount_erofs.version = ooos::kFolderProtocolVersion;
  mount_erofs.request_id = 0x56465303u;
  mount_erofs.request = ooos::FolderRequest::kMount;
  mount_erofs.folder = 3;
  mount_erofs.service = erofs_endpoint;
  mount_erofs.reply_endpoint = reply_endpoint;
  if (ooos::EncodeFolderRequest(mount_erofs, folder_request_wire,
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
      folder_reply.request_id != mount_erofs.request_id ||
      folder_reply.status != ooos::ServiceStatus::kOk ||
      folder_reply.folder != mount_erofs.folder ||
      folder_reply.service != erofs_endpoint) {
    Fail();
  }

  ooos::FolderRequestMessage lookup_erofs_path{};
  lookup_erofs_path.version = ooos::kFolderProtocolVersion;
  lookup_erofs_path.request_id = 0x56465304u;
  lookup_erofs_path.request = ooos::FolderRequest::kLookupPath;
  lookup_erofs_path.folder = 1;
  lookup_erofs_path.reply_endpoint = reply_endpoint;
  constexpr char kErofsEtcPath[] = "/erofs/etc";
  lookup_erofs_path.name_length = sizeof(kErofsEtcPath) - 1;
  for (uint32_t index = 0; index < lookup_erofs_path.name_length; ++index)
    lookup_erofs_path.name[index] = kErofsEtcPath[index];
  if (ooos::EncodeFolderRequest(lookup_erofs_path, folder_request_wire,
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
      folder_reply.request_id != lookup_erofs_path.request_id ||
      folder_reply.status != ooos::ServiceStatus::kOk ||
      folder_reply.folder != 5 || folder_reply.service != erofs_endpoint) {
    Fail();
  }

  ooos::module::VfsFileRequest vfs_read{};
  vfs_read.version = ooos::module::kVfsFileProtocolVersion;
  vfs_read.request_id = 0x56465306u;
  vfs_read.operation = ooos::module::VfsFileOperation::kRead;
  vfs_read.reply_endpoint = reply_endpoint;
  vfs_read.path_length = sizeof(kErofsEtcPath) - 1;
  for (uint32_t index = 0; index < vfs_read.path_length; ++index)
    vfs_read.path[index] = kErofsEtcPath[index];
  vfs_read.name_length = sizeof(config_name) - 1;
  for (uint32_t index = 0; index < vfs_read.name_length; ++index)
    vfs_read.name[index] = config_name[index];
  vfs_read.maximum_result_length = ooos::module::kFilesystemMaximumDataBytes;
  uint8_t vfs_read_wire[ooos::module::kVfsFileMaximumMessageBytes]{};
  uint32_t vfs_read_length = 0;
  if (ooos::module::EncodeVfsFileRequest(vfs_read, vfs_read_wire,
                                         sizeof(vfs_read_wire),
                                         &vfs_read_length) !=
          ooos::module::VfsFileProtocolStatus::kOk ||
      Call(kSend, vfs_send, reinterpret_cast<uint64_t>(vfs_read_wire),
           vfs_read_length) != 0) {
    Fail();
  }
  uint8_t vfs_read_reply_wire[ooos::module::kVfsFileReplyHeaderBytes +
                              ooos::module::kFilesystemMaximumDataBytes]{};
  uint32_t vfs_read_reply_length = 0;
  if (Call(kReceive, reply_receive,
           reinterpret_cast<uint64_t>(vfs_read_reply_wire),
           sizeof(vfs_read_reply_wire),
           reinterpret_cast<uint64_t>(&vfs_read_reply_length)) != 0) {
    Fail();
  }
  ooos::module::VfsFileReply vfs_read_reply{};
  if (ooos::module::DecodeVfsFileReply(vfs_read_reply_wire,
                                       vfs_read_reply_length,
                                       &vfs_read_reply) !=
          ooos::module::VfsFileProtocolStatus::kOk ||
      vfs_read_reply.request_id != vfs_read.request_id ||
      vfs_read_reply.status != ooos::module::FilesystemStatus::kOk ||
      vfs_read_reply.total_length != 10 || vfs_read_reply.data_length != 10 ||
      vfs_read_reply.data[0] != 'v' || vfs_read_reply.data[9] != '\n') {
    Fail();
  }
  vfs_read.offset = 7;
  vfs_read.maximum_result_length = 3;
  vfs_read.request_id++;
  if (ooos::module::EncodeVfsFileRequest(vfs_read, vfs_read_wire,
                                         sizeof(vfs_read_wire),
                                         &vfs_read_length) !=
          ooos::module::VfsFileProtocolStatus::kOk ||
      Call(kSend, vfs_send, reinterpret_cast<uint64_t>(vfs_read_wire),
           vfs_read_length) != 0 ||
      Call(kReceive, reply_receive,
           reinterpret_cast<uint64_t>(vfs_read_reply_wire),
           sizeof(vfs_read_reply_wire),
           reinterpret_cast<uint64_t>(&vfs_read_reply_length)) != 0 ||
      ooos::module::DecodeVfsFileReply(vfs_read_reply_wire,
                                       vfs_read_reply_length,
                                       &vfs_read_reply) !=
          ooos::module::VfsFileProtocolStatus::kOk ||
      vfs_read_reply.request_id != vfs_read.request_id ||
      vfs_read_reply.status != ooos::module::FilesystemStatus::kOk ||
      vfs_read_reply.total_length != 10 || vfs_read_reply.data_length != 3 ||
      vfs_read_reply.data[0] != ' ' || vfs_read_reply.data[1] != '1' ||
      vfs_read_reply.data[2] != '\n') {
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
