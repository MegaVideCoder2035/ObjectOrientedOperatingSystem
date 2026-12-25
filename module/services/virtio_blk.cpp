#include <stdint.h>

#include "ooos/block_protocol.h"
#include "ooos/discovery_protocol.h"
#include "ooos/native_syscall.h"

namespace {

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
    static_cast<uint64_t>(ooos::module::NativeSyscall::kOpenSendHandleWithOwner);
constexpr uint64_t kDeviceDmaAllocate =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceDmaAllocate);
constexpr uint64_t kDeviceDmaFree =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceDmaFree);
constexpr uint64_t kDevicePciConfigRead =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDevicePciConfigRead);
constexpr uint64_t kDevicePciSetBusMaster =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDevicePciSetBusMaster);
constexpr uint64_t kDeviceMmioRead =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceMmioRead);
constexpr uint64_t kDeviceMmioWrite =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kDeviceMmioWrite);

constexpr uint32_t kStartupInfoVersion = 2;
constexpr uint32_t kQueueSize = 8;
constexpr uint64_t kDescriptorAddress = 0x803FFF6000ULL;
constexpr uint64_t kAvailableAddress = 0x803FFF7000ULL;
constexpr uint64_t kUsedAddress = 0x803FFF8000ULL;
constexpr uint64_t kScratchAddress = 0x803FFF9000ULL;
constexpr uint8_t kDeviceConfigRegion = 4;
constexpr uint8_t kCommonConfigRegion = 1;

uint8_t g_request_wire[ooos::module::kBlockMaximumMessageBytes]{};
uint8_t g_reply_wire[ooos::module::kBlockMaximumMessageBytes]{};
ooos::module::BlockRequest g_request{};
ooos::module::BlockReply g_reply{};
uint64_t g_total_blocks = 0;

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

void ClearPage(uint64_t address) {
  volatile uint64_t* words = reinterpret_cast<volatile uint64_t*>(address);
  for (uint32_t index = 0; index < 512; ++index) words[index] = 0;
}

bool MmioRead(uint32_t device_handle, uint8_t region, uint32_t offset,
              uint8_t width, uint32_t* value) {
  return Call(kDeviceMmioRead, device_handle, region, offset, width,
              reinterpret_cast<uint64_t>(value)) == 0;
}

bool MmioWrite(uint32_t device_handle, uint8_t region, uint32_t offset,
               uint8_t width, uint32_t value) {
  return Call(kDeviceMmioWrite, device_handle, region, offset, width, value) ==
         0;
}

bool AllocateDma(uint32_t device_handle, uint64_t address, uint64_t* iova) {
  return Call(kDeviceDmaAllocate, device_handle, address,
              reinterpret_cast<uint64_t>(iova)) == 0;
}

bool FreeDma(uint32_t device_handle, uint64_t address) {
  return Call(kDeviceDmaFree, device_handle, address) == 0;
}

bool WriteCommon64(uint32_t device_handle, uint32_t offset, uint64_t value) {
  return MmioWrite(device_handle, kCommonConfigRegion, offset, 4,
                   static_cast<uint32_t>(value)) &&
         MmioWrite(device_handle, kCommonConfigRegion, offset + 4, 4,
                   static_cast<uint32_t>(value >> 32));
}

bool RegisterService(uint32_t discovery_endpoint, uint32_t service_endpoint) {
  uint32_t discovery_send = 0;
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
  request.request_id = 0x56424c01u;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = service_endpoint;
  constexpr char kName[] = "virtio-blk";
  request.name_length = sizeof(kName) - 1;
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = kName[index];

  uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  if (ooos::EncodeDiscoveryRequest(request, request_wire,
                                   sizeof(request_wire), &request_length) !=
          ooos::DiscoveryProtocolStatus::kOk ||
      Call(kSend, discovery_send, reinterpret_cast<uint64_t>(request_wire),
           request_length) != 0) {
    return false;
  }

  uint8_t reply_wire[10]{};
  uint32_t reply_length = 0;
  const bool received =
      Call(kReceive, reply_receive,
           reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
           reinterpret_cast<uint64_t>(&reply_length)) == 0;
  ooos::DiscoveryReplyMessage reply{};
  const bool registered =
      received &&
      ooos::DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      reply.request_id == request.request_id &&
      reply.status == ooos::ServiceStatus::kOk &&
      reply.endpoint == service_endpoint;
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, reply_receive);
  return registered;
}

bool InitializeDevice(uint32_t device_handle) {
  uint32_t identity = 0;
  uint32_t feature_selector = 0;
  if (Call(kDevicePciConfigRead, device_handle, 0, 4,
           reinterpret_cast<uint64_t>(&identity)) != 0 ||
      (identity & 0xFFFFu) != 0x1AF4u ||
      ((identity >> 16) != 0x1001u && (identity >> 16) != 0x1042u) ||
      !MmioRead(device_handle, kCommonConfigRegion, 0, 4,
                &feature_selector) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 0, 4, feature_selector)) {
    return false;
  }

  // Prove the kernel rejects queue rings that are not backed by this
  // process's approved DMA pages before configuring the real queue.
  if (!MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 0)) return false;
  uint32_t queue_count = 0;
  uint32_t queue_maximum = 0;
  if (!MmioRead(device_handle, kCommonConfigRegion, 18, 2, &queue_count) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 22, 2, 0) ||
      !MmioRead(device_handle, kCommonConfigRegion, 24, 2, &queue_maximum) ||
      queue_count == 0 || queue_maximum < kQueueSize) {
    return false;
  }
  constexpr uint32_t kUnownedRingBases[] = {0x400000, 0, 0x401000,
                                             0, 0x402000, 0};
  for (uint32_t index = 0; index < 6; ++index) {
    if (!MmioWrite(device_handle, kCommonConfigRegion, 32 + index * 4, 4,
                   kUnownedRingBases[index])) {
      return false;
    }
  }
  if (MmioWrite(device_handle, kCommonConfigRegion, 28, 2, 1) ||
      Call(kDevicePciSetBusMaster, device_handle, 1) == 0) {
    return false;
  }
  uint32_t command = 0;
  if (Call(kDevicePciConfigRead, device_handle, 4, 2,
           reinterpret_cast<uint64_t>(&command)) != 0 ||
      (command & 4u) != 0) {
    return false;
  }

  uint32_t status = 0;
  uint32_t feature_high = 0;
  if (!MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 1) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 3) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 0, 4, 1) ||
      !MmioRead(device_handle, kCommonConfigRegion, 4, 4, &feature_high) ||
      (feature_high & 3u) != 3u ||
      !MmioWrite(device_handle, kCommonConfigRegion, 8, 4, 0) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 12, 4, 0) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 8, 4, 1) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 12, 4, 3) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 11) ||
      !MmioRead(device_handle, kCommonConfigRegion, 20, 1, &status) ||
      (status & 8u) == 0) {
    return false;
  }

  uint64_t descriptor_iova = 0;
  uint64_t available_iova = 0;
  uint64_t used_iova = 0;
  if (!AllocateDma(device_handle, kDescriptorAddress, &descriptor_iova) ||
      !AllocateDma(device_handle, kAvailableAddress, &available_iova) ||
      !AllocateDma(device_handle, kUsedAddress, &used_iova)) {
    return false;
  }
  ClearPage(kDescriptorAddress);
  ClearPage(kAvailableAddress);
  ClearPage(kUsedAddress);
  // Exercise allocation and revocation while bus mastering is still off.
  uint64_t scratch_iova = 0;
  if (!AllocateDma(device_handle, kScratchAddress, &scratch_iova) ||
      scratch_iova == 0 || !FreeDma(device_handle, kScratchAddress)) {
    return false;
  }
  if (!MmioWrite(device_handle, kCommonConfigRegion, 22, 2, 0) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 24, 2, kQueueSize) ||
      !WriteCommon64(device_handle, 32, descriptor_iova) ||
      !WriteCommon64(device_handle, 40, available_iova) ||
      !WriteCommon64(device_handle, 48, used_iova) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 28, 2, 1) ||
      !MmioWrite(device_handle, kCommonConfigRegion, 20, 1, 15) ||
      Call(kDevicePciSetBusMaster, device_handle, 1) != 0) {
    return false;
  }
  if (Call(kDevicePciConfigRead, device_handle, 4, 2,
           reinterpret_cast<uint64_t>(&command)) != 0 ||
      (command & 4u) == 0) {
    return false;
  }

  uint32_t capacity_low = 0;
  uint32_t capacity_high = 0;
  if (!MmioRead(device_handle, kDeviceConfigRegion, 0, 4, &capacity_low) ||
      !MmioRead(device_handle, kDeviceConfigRegion, 4, 4, &capacity_high)) {
    return false;
  }
  g_total_blocks = (static_cast<uint64_t>(capacity_high) << 32) | capacity_low;
  if (g_total_blocks == 0) return false;
  return true;
}

void HandleRequest(const uint8_t* wire, uint32_t length, uint64_t sender) {
  if (ooos::module::DecodeBlockRequest(wire, length, &g_request) !=
      ooos::module::BlockProtocolStatus::kOk) {
    return;
  }
  uint32_t reply_send = UINT32_MAX;
  uint64_t reply_owner = 0;
  if (Call(kOpenSendHandleWithOwner, g_request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send),
           reinterpret_cast<uint64_t>(&reply_owner)) != 0 ||
      reply_owner != sender) {
    if (reply_send != UINT32_MAX) (void)Call(kClose, reply_send);
    return;
  }

  g_reply = ooos::module::BlockReply{};
  g_reply.version = ooos::module::kBlockProtocolVersion;
  g_reply.request_id = g_request.request_id;
  g_reply.status = ooos::module::BlockStatus::kUnsupported;
  if (g_request.operation == ooos::module::BlockOperation::kGeometry) {
    g_reply.status = ooos::module::BlockStatus::kOk;
    g_reply.block_size = 512;
    g_reply.total_blocks = g_total_blocks;
  }
  uint32_t reply_length = 0;
  if (ooos::module::EncodeBlockReply(g_reply, g_reply_wire,
                                     sizeof(g_reply_wire), &reply_length) ==
      ooos::module::BlockProtocolStatus::kOk) {
    (void)Call(kSend, reply_send, reinterpret_cast<uint64_t>(g_reply_wire),
               reply_length);
  }
  (void)Call(kClose, reply_send);
}

[[noreturn]] void Fail() {
  (void)Call(kExit);
  for (;;) __asm__ volatile("pause");
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != kStartupInfoVersion ||
      Read32(startup_info + 4) < 1 || Read32(startup_info + 8) == 0) {
    Fail();
  }
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  const uint32_t device_handle = Read32(startup_info + 12);
  uint32_t receive_handle = 0;
  uint32_t service_endpoint = 0;
  if (!InitializeDevice(device_handle) ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&receive_handle),
           reinterpret_cast<uint64_t>(&service_endpoint)) != 0 ||
      !RegisterService(discovery_endpoint, service_endpoint)) {
    Fail();
  }

  for (;;) {
    uint32_t request_length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, receive_handle,
             reinterpret_cast<uint64_t>(g_request_wire),
             sizeof(g_request_wire),
             reinterpret_cast<uint64_t>(&request_length),
             reinterpret_cast<uint64_t>(&sender)) != 0) {
      Fail();
    }
    HandleRequest(g_request_wire, request_length, sender);
  }
}
