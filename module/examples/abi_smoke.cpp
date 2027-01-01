#include <stdint.h>

#include "ooos/boot_image_protocol.h"
#include "ooos/block_protocol.h"
#include "ooos/discovery_protocol.h"
#include "ooos/folder_protocol.h"
#include "ooos/filesystem_protocol.h"
#include "ooos/filesystem_v2_protocol.h"
#include "ooos/module_smoke_protocol.h"
#include "ooos/serialization.h"
#include "ooos/vfs_file_protocol.h"
#include "ooos/vfs_object_protocol.h"
#include "ooos/vfs_object_operations.h"
#include "ooos/wire.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceive = 3;
constexpr uint64_t kClose = 6;
constexpr uint64_t kExit = 7;
constexpr uint64_t kYield = 1;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandle = 9;
constexpr uint8_t kDiscoveryVersion = 1;
constexpr uint8_t kDiscoveryRegister = 2;
constexpr uint32_t kDiscoveryRequestId = 0x534d4f4bu;
constexpr uint64_t kOofsTestVolumeSectorCount = 1024;
constexpr char kConfigurationName[] = "configuration";
constexpr char kUserDatabaseName[] = "users.oov";
constexpr char kConfigurationProofName[] = "vfs-proof";
constexpr uint32_t kVfsObjectComponentPayloadHeaderBytes =
    sizeof(uint32_t) + sizeof(uint8_t);
constexpr uint32_t kPersistentMetadataValueBytes = 96;

void BuildPersistentMetadataValue(
    uint8_t (&value)[ooos::kValueHeaderBytes +
                     kPersistentMetadataValueBytes]) {
  value[0] = static_cast<uint8_t>(ooos::ValueType::kBytes);
  ooos::wire::Write32(value + 1, kPersistentMetadataValueBytes);
  for (uint32_t index = 0; index < kPersistentMetadataValueBytes; ++index)
    value[ooos::kValueHeaderBytes + index] =
        static_cast<uint8_t>('A' + index % 26);
}

uint8_t g_block_request_wire[ooos::module::kBlockMaximumMessageBytes]{};
uint8_t g_block_reply_wire[ooos::module::kBlockMaximumMessageBytes]{};
ooos::module::BlockRequest g_block_request{};
ooos::module::BlockReply g_block_reply{};
uint8_t g_vfs_object_request_wire[
    ooos::module::kVfsObjectMaximumMessageBytes]{};
uint8_t g_vfs_object_reply_wire[
    ooos::module::kVfsObjectMaximumMessageBytes]{};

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

bool VfsObjectCall(uint32_t send_handle, uint32_t reply_receive,
                   const ooos::module::VfsObjectRequest& request,
                   ooos::module::VfsObjectReply* reply) {
  uint32_t request_length = 0;
  if (ooos::module::EncodeVfsObjectRequest(
          request, g_vfs_object_request_wire,
          sizeof(g_vfs_object_request_wire), &request_length) !=
          ooos::module::VfsObjectProtocolStatus::kOk ||
      Call(kSend, send_handle,
           reinterpret_cast<uint64_t>(g_vfs_object_request_wire),
           request_length) != 0) {
    return false;
  }
  uint32_t reply_length = 0;
  return Call(kReceive, reply_receive,
              reinterpret_cast<uint64_t>(g_vfs_object_reply_wire),
              sizeof(g_vfs_object_reply_wire),
              reinterpret_cast<uint64_t>(&reply_length)) == 0 &&
         ooos::module::DecodeVfsObjectReply(g_vfs_object_reply_wire,
                                            reply_length, reply) ==
             ooos::module::VfsObjectProtocolStatus::kOk &&
         reply->request_id == request.request_id;
}

bool VfsObjectComponentCall(
    uint32_t send_handle, uint32_t reply_receive, uint32_t reply_endpoint,
    uint32_t request_id,
    ooos::module::VfsObjectOperation operation, uint32_t folder_id,
    const char* name, ooos::module::VfsObjectReply* reply) {
  uint32_t name_length = 0;
  while (name[name_length] != '\0') ++name_length;
  uint8_t payload[kVfsObjectComponentPayloadHeaderBytes +
                  ooos::module::kVfsObjectMaximumComponentBytes]{};
  Write32(payload, folder_id);
  payload[sizeof(uint32_t)] = static_cast<uint8_t>(name_length);
  for (uint32_t index = 0; index < name_length; ++index)
    payload[kVfsObjectComponentPayloadHeaderBytes + index] =
        static_cast<uint8_t>(name[index]);
  ooos::module::VfsObjectRequest request{};
  request.version = ooos::module::kVfsObjectProtocolVersion;
  request.request_id = request_id;
  request.operation = operation;
  request.reply_endpoint = reply_endpoint;
  request.payload_length = kVfsObjectComponentPayloadHeaderBytes + name_length;
  request.payload = payload;
  return VfsObjectCall(send_handle, reply_receive, request, reply);
}

bool VfsObjectMoveCall(uint32_t send_handle, uint32_t reply_receive,
                       uint32_t reply_endpoint, uint32_t request_id,
                       uint32_t source_folder_id, const char* source_name,
                       uint32_t destination_folder_id,
                       const char* destination_name,
                       ooos::module::VfsObjectReply* reply) {
  uint32_t source_name_length = 0;
  while (source_name[source_name_length] != '\0') ++source_name_length;
  uint32_t destination_name_length = 0;
  while (destination_name[destination_name_length] != '\0')
    ++destination_name_length;
  if (source_name_length == 0 ||
      source_name_length > ooos::module::kVfsObjectMaximumComponentBytes ||
      destination_name_length == 0 ||
      destination_name_length > ooos::module::kVfsObjectMaximumComponentBytes)
    return false;
  uint8_t payload[2 * (kVfsObjectComponentPayloadHeaderBytes +
                       ooos::module::kVfsObjectMaximumComponentBytes)]{};
  Write32(payload, source_folder_id);
  payload[sizeof(uint32_t)] = static_cast<uint8_t>(source_name_length);
  uint32_t destination_folder_offset =
      kVfsObjectComponentPayloadHeaderBytes + source_name_length;
  for (uint32_t index = 0; index < source_name_length; ++index)
    payload[kVfsObjectComponentPayloadHeaderBytes + index] =
        static_cast<uint8_t>(source_name[index]);
  Write32(payload + destination_folder_offset, destination_folder_id);
  payload[destination_folder_offset + sizeof(uint32_t)] =
      static_cast<uint8_t>(destination_name_length);
  const uint32_t destination_name_offset =
      destination_folder_offset + kVfsObjectComponentPayloadHeaderBytes;
  for (uint32_t index = 0; index < destination_name_length; ++index)
    payload[destination_name_offset + index] =
        static_cast<uint8_t>(destination_name[index]);

  ooos::module::VfsObjectRequest request{};
  request.version = ooos::module::kVfsObjectProtocolVersion;
  request.request_id = request_id;
  request.operation = ooos::module::VfsObjectOperation::kMove;
  request.reply_endpoint = reply_endpoint;
  request.payload = payload;
  request.payload_length = destination_name_offset + destination_name_length;
  return VfsObjectCall(send_handle, reply_receive, request, reply);
}

template <uint32_t kContentStorageBytes>
bool VerifyPersistentFile(uint32_t send_handle, uint32_t reply_receive,
                          uint32_t reply_endpoint,
                          uint32_t first_request_id, uint32_t folder_id,
                          const char* name,
                          const char (&contents)[kContentStorageBytes]) {
  constexpr uint32_t kContentBytes = kContentStorageBytes - 1;
  if (kContentBytes == 0 ||
      kContentBytes > ooos::module::kVfsObjectMaximumRangeBytes) {
    return false;
  }

  uint32_t request_id = first_request_id;
  ooos::module::VfsObjectReply reply{};
  if (!VfsObjectComponentCall(
          send_handle, reply_receive, reply_endpoint, request_id++,
          ooos::module::VfsObjectOperation::kLookup, folder_id, name, &reply)) {
    return false;
  }

  bool created = false;
  if (reply.status == ooos::module::VfsObjectStatus::kNotFound) {
    if (!VfsObjectComponentCall(
            send_handle, reply_receive, reply_endpoint, request_id++,
            ooos::module::VfsObjectOperation::kCreateFile, folder_id, name,
            &reply) ||
        reply.status != ooos::module::VfsObjectStatus::kOk) {
      return false;
    }
    created = true;
  } else if (reply.status != ooos::module::VfsObjectStatus::kOk ||
             reply.payload_length !=
                 ooos::module::kVfsObjectLookupResultBytes ||
             reply.payload[0] != static_cast<uint8_t>(
                 ooos::module::VfsObjectTargetKind::kFile)) {
    return false;
  }

  if (!VfsObjectComponentCall(
          send_handle, reply_receive, reply_endpoint, request_id++,
          ooos::module::VfsObjectOperation::kOpen, folder_id, name, &reply) ||
      reply.status != ooos::module::VfsObjectStatus::kOk ||
      reply.payload_length != ooos::module::kVfsObjectOpenResultBytes) {
    return false;
  }
  const uint64_t token = ooos::wire::Read64(reply.payload);
  const uint64_t size = ooos::wire::Read64(reply.payload + 8);
  const uint64_t revision = ooos::wire::Read64(reply.payload + 16);
  if (token == 0 || revision == 0) return false;

  if (created || size == 0) {
    uint8_t write_payload[
        ooos::module::kVfsObjectWriteRangeHeaderBytes + kContentBytes]{};
    ooos::wire::Write64(write_payload, token);
    ooos::wire::Write64(write_payload + 8, revision);
    ooos::wire::Write64(write_payload + 16, 0);
    for (uint32_t index = 0; index < kContentBytes; ++index)
      write_payload[ooos::module::kVfsObjectWriteRangeHeaderBytes + index] =
          static_cast<uint8_t>(contents[index]);
    ooos::module::VfsObjectRequest write{};
    write.version = ooos::module::kVfsObjectProtocolVersion;
    write.request_id = request_id++;
    write.operation = ooos::module::VfsObjectOperation::kWriteRange;
    write.reply_endpoint = reply_endpoint;
    write.payload_length = sizeof(write_payload);
    write.payload = write_payload;
    if (!VfsObjectCall(send_handle, reply_receive, write, &reply) ||
        reply.status != ooos::module::VfsObjectStatus::kOk ||
        reply.payload_length != ooos::module::kVfsObjectMutationResultBytes) {
      return false;
    }
  } else if (size != kContentBytes) {
    return false;
  }

  uint8_t read_payload[ooos::module::kVfsObjectReadRangeRequestBytes]{};
  ooos::wire::Write64(read_payload, token);
  ooos::wire::Write64(read_payload + 8, 0);
  ooos::wire::Write32(read_payload + 16, kContentBytes);
  ooos::module::VfsObjectRequest read{};
  read.version = ooos::module::kVfsObjectProtocolVersion;
  read.request_id = request_id++;
  read.operation = ooos::module::VfsObjectOperation::kReadRange;
  read.reply_endpoint = reply_endpoint;
  read.payload_length = sizeof(read_payload);
  read.payload = read_payload;
  if (!VfsObjectCall(send_handle, reply_receive, read, &reply) ||
      reply.status != ooos::module::VfsObjectStatus::kOk ||
      reply.payload_length != kContentBytes) {
    return false;
  }
  for (uint32_t index = 0; index < kContentBytes; ++index) {
    if (reply.payload[index] != static_cast<uint8_t>(contents[index]))
      return false;
  }

  uint8_t close_payload[ooos::module::kVfsObjectTokenBytes]{};
  ooos::wire::Write64(close_payload, token);
  ooos::module::VfsObjectRequest close{};
  close.version = ooos::module::kVfsObjectProtocolVersion;
  close.request_id = request_id;
  close.operation = ooos::module::VfsObjectOperation::kClose;
  close.reply_endpoint = reply_endpoint;
  close.payload_length = sizeof(close_payload);
  close.payload = close_payload;
  return VfsObjectCall(send_handle, reply_receive, close, &reply) &&
         reply.status == ooos::module::VfsObjectStatus::kOk;
}

bool VerifyPersistentMetadataField(uint32_t send_handle, uint32_t reply_receive,
                                   uint32_t reply_endpoint,
                                   uint32_t request_id, uint32_t folder_id,
                                   const char* name) {
  ooos::module::VfsObjectReply reply{};
  if (!VfsObjectComponentCall(
          send_handle, reply_receive, reply_endpoint, request_id++,
          ooos::module::VfsObjectOperation::kOpen, folder_id, name, &reply) ||
      reply.status != ooos::module::VfsObjectStatus::kOk ||
      reply.payload_length != ooos::module::kVfsObjectOpenResultBytes) {
    return false;
  }
  const uint64_t token = ooos::wire::Read64(reply.payload);
  uint64_t revision = ooos::wire::Read64(reply.payload + 16);
  if (token == 0 || revision == 0) return false;

  constexpr uint8_t kFieldName[] = "demo.note";
  uint8_t expected_value[ooos::kValueHeaderBytes +
                         kPersistentMetadataValueBytes]{};
  BuildPersistentMetadataValue(expected_value);
  uint8_t get_payload[10 + sizeof(kFieldName)]{};
  ooos::wire::Write64(get_payload, token);
  ooos::wire::Write16(get_payload + 8, sizeof(kFieldName) - 1);
  for (uint32_t index = 0; index < sizeof(kFieldName) - 1; ++index)
    get_payload[10 + index] = kFieldName[index];
  ooos::module::VfsObjectRequest get{};
  get.version = ooos::module::kVfsObjectProtocolVersion;
  get.request_id = request_id++;
  get.operation = ooos::module::VfsObjectOperation::kGet;
  get.reply_endpoint = reply_endpoint;
  get.payload = get_payload;
  get.payload_length = sizeof(get_payload) - 1;
  ooos::module::VfsObjectGetResult decoded{};
  if (!VfsObjectCall(send_handle, reply_receive, get, &reply)) return false;
  if (reply.status == ooos::module::VfsObjectStatus::kNotFound) {
    uint8_t set_payload[18 + sizeof(kFieldName) - 1 + sizeof(expected_value)]{};
    ooos::wire::Write64(set_payload, token);
    ooos::wire::Write64(set_payload + 8, revision);
    ooos::wire::Write16(set_payload + 16, sizeof(kFieldName) - 1);
    for (uint32_t index = 0; index < sizeof(kFieldName) - 1; ++index)
      set_payload[18 + index] = kFieldName[index];
    for (uint32_t index = 0; index < sizeof(expected_value); ++index)
      set_payload[18 + sizeof(kFieldName) - 1 + index] = expected_value[index];
    ooos::module::VfsObjectRequest set{};
    set.version = ooos::module::kVfsObjectProtocolVersion;
    set.request_id = request_id++;
    set.operation = ooos::module::VfsObjectOperation::kSet;
    set.reply_endpoint = reply_endpoint;
    set.payload = set_payload;
    set.payload_length = sizeof(set_payload);
    if (!VfsObjectCall(send_handle, reply_receive, set, &reply) ||
        reply.status != ooos::module::VfsObjectStatus::kOk ||
        reply.payload_length != ooos::module::kVfsObjectMutationResultBytes ||
        ooos::wire::Read64(reply.payload) <= revision) {
      return false;
    }
  } else if (reply.status == ooos::module::VfsObjectStatus::kOk) {
    if (ooos::module::DecodeVfsObjectGetResult(
            reply.payload, reply.payload_length, &decoded) !=
            ooos::module::VfsObjectStatus::kOk ||
        decoded.revision < revision ||
        decoded.encoded_value_length != sizeof(expected_value)) {
      return false;
    }
    for (uint32_t index = 0; index < sizeof(expected_value); ++index) {
      if (decoded.encoded_value[index] != expected_value[index]) return false;
    }
  } else {
    return false;
  }
  uint8_t close_payload[ooos::module::kVfsObjectTokenBytes]{};
  ooos::wire::Write64(close_payload, token);
  ooos::module::VfsObjectRequest close{};
  close.version = ooos::module::kVfsObjectProtocolVersion;
  close.request_id = request_id;
  close.operation = ooos::module::VfsObjectOperation::kClose;
  close.reply_endpoint = reply_endpoint;
  close.payload = close_payload;
  close.payload_length = sizeof(close_payload);
  return VfsObjectCall(send_handle, reply_receive, close, &reply) &&
         reply.status == ooos::module::VfsObjectStatus::kOk;
}

bool VfsObjectListCall(uint32_t send_handle, uint32_t reply_receive,
                       uint32_t reply_endpoint, uint32_t request_id,
                       uint32_t folder_id,
                       uint64_t cursor, uint16_t maximum_entries,
                       ooos::module::VfsObjectReply* reply) {
  uint8_t payload[ooos::module::kVfsObjectListRequestBytes]{};
  Write32(payload, folder_id);
  ooos::wire::Write64(payload + 4, cursor);
  ooos::wire::Write16(payload + 12, maximum_entries);
  ooos::module::VfsObjectRequest request{};
  request.version = ooos::module::kVfsObjectProtocolVersion;
  request.request_id = request_id;
  request.operation = ooos::module::VfsObjectOperation::kList;
  request.reply_endpoint = reply_endpoint;
  request.payload_length = sizeof(payload);
  request.payload = payload;
  return VfsObjectCall(send_handle, reply_receive, request, reply);
}

bool LookupServiceEndpoint(uint32_t discovery_send, uint32_t reply_receive,
                           uint32_t reply_endpoint, const char* name,
                           uint32_t* endpoint) {
  if (name == nullptr || endpoint == nullptr) return false;
  uint32_t name_length = 0;
  while (name[name_length] != '\0') ++name_length;
  if (name_length == 0 || name_length > ooos::kMaximumServiceName) return false;
  for (uint32_t attempt = 0; attempt < 128; ++attempt) {
    ooos::DiscoveryRequestMessage request{};
    request.version = ooos::kDiscoveryProtocolVersion;
    request.request_id = 0x50535400u + attempt;
    request.request = ooos::DiscoveryRequest::kLookup;
    request.reply_endpoint = reply_endpoint;
    request.name_length = name_length;
    for (uint32_t index = 0; index < name_length; ++index)
      request.name[index] = name[index];
    uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
    uint32_t request_length = 0;
    if (ooos::EncodeDiscoveryRequest(request, request_wire,
                                     sizeof(request_wire), &request_length) !=
            ooos::DiscoveryProtocolStatus::kOk ||
        Call(kSend, discovery_send, reinterpret_cast<uint64_t>(request_wire),
             request_length) != 0) return false;
    uint8_t reply_wire[ooos::kMaximumDiscoveryMessageSize]{};
    uint32_t reply_length = 0;
    if (Call(kReceive, reply_receive, reinterpret_cast<uint64_t>(reply_wire),
             sizeof(reply_wire),
             reinterpret_cast<uint64_t>(&reply_length)) != 0) return false;
    ooos::DiscoveryReplyMessage reply{};
    if (ooos::DecodeDiscoveryReply(reply_wire, reply_length, &reply) !=
            ooos::DiscoveryProtocolStatus::kOk ||
        reply.request_id != request.request_id) return false;
    if (reply.status == ooos::ServiceStatus::kOk) {
      *endpoint = reply.endpoint;
      return *endpoint != 0;
    }
    if (reply.status != ooos::ServiceStatus::kNotFound || Call(kYield) != 0)
      return false;
  }
  return false;
}

bool FolderCall(uint32_t send_handle, uint32_t reply_receive,
                uint32_t reply_endpoint, ooos::FolderRequestMessage request,
                ooos::FolderReplyMessage* reply) {
  request.version = ooos::kFolderProtocolVersion;
  request.reply_endpoint = reply_endpoint;
  uint8_t request_wire[ooos::kMaximumFolderMessageSize]{};
  uint32_t request_length = 0;
  if (ooos::EncodeFolderRequest(request, request_wire, sizeof(request_wire),
                                &request_length) !=
          ooos::FolderProtocolStatus::kOk ||
      Call(kSend, send_handle, reinterpret_cast<uint64_t>(request_wire),
           request_length) != 0) return false;
  uint8_t reply_wire[18]{};
  uint32_t reply_length = 0;
  return Call(kReceive, reply_receive, reinterpret_cast<uint64_t>(reply_wire),
              sizeof(reply_wire), reinterpret_cast<uint64_t>(&reply_length)) ==
             0 &&
         ooos::DecodeFolderReply(reply_wire, reply_length, reply) ==
             ooos::FolderProtocolStatus::kOk &&
         reply->request_id == request.request_id;
}

bool MountFolderWhenBindingsArrive(uint32_t send_handle,
                                   uint32_t reply_receive,
                                   uint32_t reply_endpoint,
                                   ooos::FolderRequestMessage request,
                                   ooos::FolderReplyMessage* reply) {
  if (reply == nullptr) return false;
  for (uint32_t attempt = 0; attempt < 128; ++attempt) {
    request.request_id = 0x50535403u + attempt;
    if (!FolderCall(send_handle, reply_receive, reply_endpoint, request,
                    reply)) {
      return false;
    }
    if (reply->status != ooos::ServiceStatus::kInvalidMount) return true;
    if (Call(kYield) != 0) return false;
  }
  return true;
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr ||
      (Read32(startup_info) != 2 && Read32(startup_info) != 3)) {
    Fail();
  }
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
  ooos::module::FilesystemRequest direct_erofs_request{};
  direct_erofs_request.version = ooos::module::kFilesystemProtocolVersion;
  direct_erofs_request.request_id = 0x45524f10u;
  direct_erofs_request.operation = ooos::module::FilesystemOperation::kMount;
  direct_erofs_request.mount_instance = 1;
  direct_erofs_request.reply_endpoint = reply_endpoint;
  uint8_t direct_erofs_wire[
      ooos::module::kFilesystemMaximumMessageBytes]{};
  uint32_t direct_erofs_wire_length = 0;
  if (ooos::module::EncodeFilesystemRequest(
          direct_erofs_request, direct_erofs_wire, sizeof(direct_erofs_wire),
          &direct_erofs_wire_length) !=
          ooos::module::FilesystemProtocolStatus::kOk ||
      Call(kSend, erofs_send, reinterpret_cast<uint64_t>(direct_erofs_wire),
           direct_erofs_wire_length) != 0) {
    Fail();
  }
  uint8_t direct_erofs_reply_wire[
      ooos::module::kFilesystemReplyHeaderBytes +
      ooos::module::kFilesystemMaximumName +
      ooos::module::kFilesystemMaximumDataBytes]{};
  uint32_t direct_erofs_reply_length = 0;
  ooos::module::FilesystemReply direct_erofs_reply{};
  if (Call(kReceive, reply_receive,
           reinterpret_cast<uint64_t>(direct_erofs_reply_wire),
           sizeof(direct_erofs_reply_wire),
           reinterpret_cast<uint64_t>(&direct_erofs_reply_length)) != 0 ||
      ooos::module::DecodeFilesystemReply(
          direct_erofs_reply_wire, direct_erofs_reply_length,
          &direct_erofs_reply) !=
          ooos::module::FilesystemProtocolStatus::kOk ||
      direct_erofs_reply.request_id != direct_erofs_request.request_id ||
      direct_erofs_reply.status !=
          ooos::module::FilesystemStatus::kPermissionDenied) {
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

  uint32_t virtio_block_endpoint = 0;
  for (uint32_t attempt = 0;
       attempt < 128 && virtio_block_endpoint == 0; ++attempt) {
    ooos::DiscoveryRequestMessage lookup{};
    lookup.version = ooos::kDiscoveryProtocolVersion;
    lookup.request_id = 0x56424c10u + attempt;
    lookup.request = ooos::DiscoveryRequest::kLookup;
    lookup.reply_endpoint = reply_endpoint;
    constexpr char kVirtioBlockName[] = "virtio-blk";
    lookup.name_length = sizeof(kVirtioBlockName) - 1;
    for (uint32_t index = 0; index < lookup.name_length; ++index)
      lookup.name[index] = kVirtioBlockName[index];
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
      virtio_block_endpoint = decoded.endpoint;
    else if (decoded.status == ooos::ServiceStatus::kNotFound) {
      if (Call(kYield) != 0) Fail();
    } else {
      Fail();
    }
  }
  uint32_t virtio_block_send = 0;
  if (virtio_block_endpoint == 0 ||
      Call(kOpenSendHandle, virtio_block_endpoint,
           reinterpret_cast<uint64_t>(&virtio_block_send)) != 0) {
    Fail();
  }
  g_block_request = ooos::module::BlockRequest{};
  g_block_request.version = ooos::module::kBlockProtocolVersion;
  g_block_request.request_id = 0x56424c20u;
  g_block_request.operation = ooos::module::BlockOperation::kGeometry;
  g_block_request.reply_endpoint = reply_endpoint;
  if (!BlockCall(virtio_block_send, reply_receive, g_block_request,
                 &g_block_reply) ||
      g_block_reply.status !=
          ooos::module::BlockStatus::kPermissionDenied) {
    Fail();
  }
  (void)Call(kClose, virtio_block_send);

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

  // Object v4 uses the same VFS endpoint as folder v3 and file-read v1.
  ooos::module::VfsObjectReply object_reply{};
  uint64_t probe_folder_id = 0;
  if (!VfsObjectComponentCall(vfs_send, reply_receive, reply_endpoint,
                              0x4F4F5301u,
                              ooos::module::VfsObjectOperation::kLookup, 1,
                              "probe", &object_reply) ||
      object_reply.status != ooos::module::VfsObjectStatus::kOk ||
      object_reply.payload_length !=
          ooos::module::kVfsObjectLookupResultBytes ||
      object_reply.payload[0] != static_cast<uint8_t>(
          ooos::module::VfsObjectTargetKind::kDirectory) ||
      (probe_folder_id = ooos::wire::Read64(object_reply.payload + 1)) == 0) {
    Fail();
  }
  uint64_t maps_folder_id = 0;
  if (!VfsObjectComponentCall(vfs_send, reply_receive, reply_endpoint,
                              0x4F4F5302u,
                              ooos::module::VfsObjectOperation::kCreateDirectory,
                              1, "maps", &object_reply) ||
      object_reply.status != ooos::module::VfsObjectStatus::kOk ||
      object_reply.payload_length != sizeof(uint32_t) ||
      (maps_folder_id = Read32(object_reply.payload)) == 0) {
    Fail();
  }
  if (!VfsObjectComponentCall(vfs_send, reply_receive, reply_endpoint,
                              0x4F4F5303u,
                              ooos::module::VfsObjectOperation::kCreateDirectory,
                              3, "denied", &object_reply) ||
      object_reply.status != ooos::module::VfsObjectStatus::kReadOnly ||
      object_reply.payload_length != 0) {
    Fail();
  }

  uint64_t list_cursor = 0;
  constexpr char kExpectedNames[][6] = {"probe", "erofs", "maps"};
  constexpr uint8_t kExpectedNameLengths[] = {5, 5, 4};
  const uint64_t kExpectedFolderIds[] = {probe_folder_id, 3, maps_folder_id};
  for (uint32_t item = 0; item < 3; ++item) {
    if (!VfsObjectListCall(vfs_send, reply_receive, reply_endpoint,
                           0x4F4F5310u + item, 1, list_cursor, 1,
                           &object_reply) ||
        object_reply.status != ooos::module::VfsObjectStatus::kOk ||
        object_reply.payload_length <
            ooos::module::kVfsObjectListResultHeaderBytes +
                ooos::module::kVfsObjectListEntryHeaderBytes +
                kExpectedNameLengths[item] ||
        ooos::wire::Read16(object_reply.payload) != 1) {
      Fail();
    }
    list_cursor = ooos::wire::Read64(object_reply.payload + 2);
    const uint8_t* entry = object_reply.payload +
                           ooos::module::kVfsObjectListResultHeaderBytes;
    if (list_cursor == 0 ||
        entry[0] != static_cast<uint8_t>(
                        ooos::module::VfsObjectTargetKind::kDirectory) ||
        entry[1] != kExpectedNameLengths[item] ||
        ooos::wire::Read64(entry + 2) != kExpectedFolderIds[item]) {
      Fail();
    }
    for (uint32_t index = 0; index < kExpectedNameLengths[item]; ++index) {
      if (entry[ooos::module::kVfsObjectListEntryHeaderBytes + index] !=
          static_cast<uint8_t>(kExpectedNames[item][index])) {
        Fail();
      }
    }
  }
  if (!VfsObjectListCall(vfs_send, reply_receive, reply_endpoint,
                         0x4F4F5313u, 1, list_cursor, 1, &object_reply) ||
      object_reply.status != ooos::module::VfsObjectStatus::kOk ||
      object_reply.payload_length !=
          ooos::module::kVfsObjectListResultHeaderBytes ||
      ooos::wire::Read16(object_reply.payload) != 0 ||
      ooos::wire::Read64(object_reply.payload + 2) != 0) {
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
      folder_reply.folder == 0 || folder_reply.service != erofs_endpoint) {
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
  constexpr char config_name[] = "boot.conf";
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

  uint32_t oofs_endpoint = 0;
  uint32_t block_endpoint = 0;
  if (!LookupServiceEndpoint(discovery_send, reply_receive, reply_endpoint,
                             "oofs", &oofs_endpoint) ||
      !LookupServiceEndpoint(discovery_send, reply_receive, reply_endpoint,
                             "virtio-blk", &block_endpoint)) {
    Fail();
  }
  ooos::FolderRequestMessage create_storage{};
  create_storage.request_id = 0x50535401u;
  create_storage.request = ooos::FolderRequest::kCreate;
  create_storage.folder = 1;
  create_storage.name_length = 7;
  constexpr char kStorageName[] = "storage";
  for (uint32_t index = 0; index < create_storage.name_length; ++index)
    create_storage.name[index] = kStorageName[index];
  ooos::FolderReplyMessage storage_reply{};
  if (!FolderCall(vfs_send, reply_receive, reply_endpoint, create_storage,
                  &storage_reply) ||
      storage_reply.status != ooos::ServiceStatus::kOk) {
    Fail();
  }

  uint8_t mount_parameters[ooos::module::kOofsV2MountParameterBytes]{};
  ooos::module::OofsV2MountParameters storage_parameters{
      block_endpoint, 0, kOofsTestVolumeSectorCount};
  uint16_t storage_parameter_length = 0;
  if (ooos::module::EncodeOofsV2MountParameters(
          storage_parameters, mount_parameters, sizeof(mount_parameters),
          &storage_parameter_length) !=
      ooos::module::FilesystemV2CodecStatus::kOk)
    Fail();
  ooos::FolderRequestMessage mount_storage{};
  mount_storage.request_id = 0x50535403u;
  mount_storage.request = ooos::FolderRequest::kMount;
  mount_storage.folder = storage_reply.folder;
  mount_storage.service = oofs_endpoint;
  mount_storage.parameter_length = storage_parameter_length;
  for (uint32_t index = 0; index < storage_parameter_length; ++index)
    mount_storage.parameters[index] = mount_parameters[index];
  ooos::FolderReplyMessage mount_reply{};
  if (!MountFolderWhenBindingsArrive(vfs_send, reply_receive, reply_endpoint,
                                     mount_storage, &mount_reply) ||
      mount_reply.status != ooos::ServiceStatus::kOk) {
    Fail();
  }
  ooos::FolderRequestMessage configuration_folder{};
  configuration_folder.request_id = 0x50535409u;
  configuration_folder.request = ooos::FolderRequest::kLookup;
  configuration_folder.folder = 1;
  configuration_folder.name_length = sizeof(kConfigurationName) - 1;
  for (uint32_t index = 0; index < configuration_folder.name_length; ++index)
    configuration_folder.name[index] = kConfigurationName[index];
  ooos::FolderReplyMessage configuration_reply{};
  if (!FolderCall(vfs_send, reply_receive, reply_endpoint,
                  configuration_folder, &configuration_reply))
    Fail();
  if (configuration_reply.status == ooos::ServiceStatus::kNotFound) {
    configuration_folder.request_id++;
    configuration_folder.request = ooos::FolderRequest::kCreate;
    if (!FolderCall(vfs_send, reply_receive, reply_endpoint,
                    configuration_folder, &configuration_reply))
      Fail();
  }
  if (configuration_reply.status != ooos::ServiceStatus::kOk) Fail();
  uint8_t configuration_parameters[
      ooos::module::kOofsV2MountParameterBytes]{};
  ooos::module::OofsV2MountParameters persistent_parameters{
      block_endpoint, kOofsTestVolumeSectorCount,
      kOofsTestVolumeSectorCount};
  uint16_t configuration_parameter_length = 0;
  if (ooos::module::EncodeOofsV2MountParameters(
          persistent_parameters, configuration_parameters,
          sizeof(configuration_parameters),
          &configuration_parameter_length) !=
      ooos::module::FilesystemV2CodecStatus::kOk)
    Fail();
  ooos::FolderRequestMessage mount_configuration{};
  mount_configuration.request_id = 0x5053540Au;
  mount_configuration.request = ooos::FolderRequest::kMount;
  mount_configuration.folder = configuration_reply.folder;
  mount_configuration.service = oofs_endpoint;
  mount_configuration.parameter_length = configuration_parameter_length;
  for (uint32_t index = 0; index < configuration_parameter_length; ++index)
    mount_configuration.parameters[index] = configuration_parameters[index];
  ooos::FolderReplyMessage configuration_mount_reply{};
  if (!FolderCall(vfs_send, reply_receive, reply_endpoint,
                  mount_configuration, &configuration_mount_reply))
    Fail();
  if (configuration_mount_reply.status != ooos::ServiceStatus::kOk) Fail();
  ooos::module::VfsObjectReply user_database_reply{};
  if (!VfsObjectComponentCall(
          vfs_send, reply_receive, reply_endpoint, 0x5053540Bu,
          ooos::module::VfsObjectOperation::kLookup,
          configuration_reply.folder, kUserDatabaseName,
          &user_database_reply) ||
      user_database_reply.status != ooos::module::VfsObjectStatus::kOk ||
      user_database_reply.payload_length !=
          ooos::module::kVfsObjectLookupResultBytes ||
      user_database_reply.payload[0] != static_cast<uint8_t>(
          ooos::module::VfsObjectTargetKind::kFile))
    Fail();

  constexpr char kStorageProofName[] = "proof";
  constexpr char kStorageProofContents[] = "OOOS disk survived restart\n";
  constexpr char kConfigurationProofContents[] =
      "OOOS configuration volume survived restart\n";
  if (!VerifyPersistentFile(vfs_send, reply_receive, reply_endpoint,
                            0x50535404u, storage_reply.folder,
                            kStorageProofName, kStorageProofContents) ||
      !VerifyPersistentFile(vfs_send, reply_receive, reply_endpoint,
                            0x50535420u, configuration_reply.folder,
                            kConfigurationProofName,
                            kConfigurationProofContents) ||
      !VerifyPersistentMetadataField(
          vfs_send, reply_receive, reply_endpoint, 0x50535430u,
          configuration_reply.folder, kConfigurationProofName)) {
    Fail();
  }

  constexpr char kMoveSourceName[] = "move-source";
  constexpr char kMoveDestinationName[] = "move-destination";
  ooos::module::VfsObjectReply move_source_reply{};
  ooos::module::VfsObjectReply move_destination_reply{};
  if (!VfsObjectComponentCall(
          vfs_send, reply_receive, reply_endpoint, 0x50535440u,
          ooos::module::VfsObjectOperation::kLookup, storage_reply.folder,
          kMoveSourceName, &move_source_reply) ||
      !VfsObjectComponentCall(
          vfs_send, reply_receive, reply_endpoint, 0x50535441u,
          ooos::module::VfsObjectOperation::kLookup, storage_reply.folder,
          kMoveDestinationName, &move_destination_reply)) {
    Fail();
  }
  if (move_source_reply.status == ooos::module::VfsObjectStatus::kNotFound &&
      move_destination_reply.status ==
          ooos::module::VfsObjectStatus::kNotFound) {
    if (!VfsObjectComponentCall(
            vfs_send, reply_receive, reply_endpoint, 0x50535442u,
            ooos::module::VfsObjectOperation::kCreateDirectory,
            storage_reply.folder, kMoveSourceName, &move_source_reply) ||
        move_source_reply.status != ooos::module::VfsObjectStatus::kOk ||
        !VfsObjectMoveCall(vfs_send, reply_receive, reply_endpoint,
                           0x50535443u, storage_reply.folder, kMoveSourceName,
                           storage_reply.folder, kMoveDestinationName,
                           &move_destination_reply) ||
        move_destination_reply.status != ooos::module::VfsObjectStatus::kOk) {
      Fail();
    }
  } else if (move_source_reply.status !=
                 ooos::module::VfsObjectStatus::kNotFound ||
             move_destination_reply.status !=
                 ooos::module::VfsObjectStatus::kOk ||
             move_destination_reply.payload_length !=
                 ooos::module::kVfsObjectLookupResultBytes ||
             move_destination_reply.payload[0] != static_cast<uint8_t>(
                 ooos::module::VfsObjectTargetKind::kDirectory)) {
    Fail();
  }
  if (!VfsObjectComponentCall(
          vfs_send, reply_receive, reply_endpoint, 0x50535444u,
          ooos::module::VfsObjectOperation::kLookup, storage_reply.folder,
          kMoveSourceName, &move_source_reply) ||
      move_source_reply.status != ooos::module::VfsObjectStatus::kNotFound ||
      !VfsObjectComponentCall(
          vfs_send, reply_receive, reply_endpoint, 0x50535445u,
          ooos::module::VfsObjectOperation::kLookup, storage_reply.folder,
          kMoveDestinationName, &move_destination_reply) ||
      move_destination_reply.status != ooos::module::VfsObjectStatus::kOk ||
      move_destination_reply.payload_length !=
          ooos::module::kVfsObjectLookupResultBytes ||
      move_destination_reply.payload[0] != static_cast<uint8_t>(
          ooos::module::VfsObjectTargetKind::kDirectory)) {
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
