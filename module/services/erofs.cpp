#include <stdint.h>

#include "ooos/boot_image_protocol.h"
#include "ooos/discovery_protocol.h"
#include "ooos/erofs.h"
#include "ooos/filesystem_protocol.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceive = 3;
constexpr uint64_t kClose = 6;
constexpr uint64_t kExit = 7;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandle = 9;
constexpr uint64_t kReceiveWithSender = 10;
constexpr uint64_t kOpenSendHandleWithOwner = 11;
constexpr uint64_t kRegisterFilesystemService = 19;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kStartupInfoVersion = 3;
constexpr uint32_t kStartupInfoHeaderBytes = 12;
constexpr uint32_t kStartupInfoHandleBytes = 4;
constexpr uint32_t kImageCapacity = 8U * 1024U * 1024U;
constexpr uint32_t kMaximumMounts = 16;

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
  return static_cast<uint64_t>(Read32(bytes)) |
         (static_cast<uint64_t>(Read32(bytes + 4)) << 32);
}

[[noreturn]] void Fail() {
  (void)Call(kExit);
  for (;;) __asm__ volatile("pause");
}

struct Mount {
  bool occupied;
  uint32_t id;
};

uint8_t g_image_bytes[kImageCapacity];
ooos::ErofsImage g_image;
Mount g_mounts[kMaximumMounts];
uint64_t g_trusted_vfs_process = 0;

bool LoadImage(uint32_t handle) {
  uint8_t request[ooos::module::kBootImageRequestBytes]{};
  uint8_t reply[ooos::module::kBootImageMaximumReplyBytes]{};
  uint32_t reply_receive = 0;
  uint32_t reply_endpoint = 0;
  if (Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&reply_receive),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    return false;
  }

  uint32_t image_size = 0;
  uint32_t offset = 0;
  while (offset == 0 || offset < image_size) {
    const uint32_t request_id = offset / ooos::module::kBootImageMaximumReadBytes;
    const uint16_t capacity = static_cast<uint16_t>(
        (kImageCapacity - offset) < ooos::module::kBootImageMaximumReadBytes
            ? kImageCapacity - offset
            : ooos::module::kBootImageMaximumReadBytes);
    if (capacity == 0 ||
        !ooos::module::EncodeBootImageReadRequest(
            ooos::module::BootImageReadRequest{request_id, reply_endpoint,
                                                offset, capacity},
            request, sizeof(request)) ||
        Call(kSend, handle, reinterpret_cast<uint64_t>(request),
             sizeof(request)) != 0) {
      (void)Call(kClose, reply_receive);
      return false;
    }
    uint32_t reply_length = 0;
    if (Call(kReceive, reply_receive, reinterpret_cast<uint64_t>(reply),
             sizeof(reply), reinterpret_cast<uint64_t>(&reply_length)) != 0) {
      (void)Call(kClose, reply_receive);
      return false;
    }
    ooos::module::BootImageReadReply decoded{};
    if (!ooos::module::DecodeBootImageReadReply(reply, reply_length,
                                                 &decoded) ||
        decoded.request_id != request_id || decoded.length == 0 ||
        decoded.image_size == 0 || decoded.image_size > kImageCapacity ||
        (image_size != 0 && image_size != decoded.image_size) ||
        decoded.length > decoded.image_size - offset) {
      (void)Call(kClose, reply_receive);
      return false;
    }
    image_size = decoded.image_size;
    for (uint32_t index = 0; index < decoded.length; ++index)
      g_image_bytes[offset + index] = decoded.bytes[index];
    offset += decoded.length;
  }
  (void)Call(kClose, reply_receive);
  return g_image.Initialize(g_image_bytes, image_size) == ooos::ErofsStatus::kOk;
}

bool HasMount(uint32_t id) {
  for (uint32_t index = 0; index < kMaximumMounts; ++index)
    if (g_mounts[index].occupied && g_mounts[index].id == id) return true;
  return false;
}

bool MountImage(uint32_t id) {
  if (HasMount(id)) return true;
  for (uint32_t index = 0; index < kMaximumMounts; ++index) {
    if (!g_mounts[index].occupied) {
      g_mounts[index] = Mount{true, id};
      return true;
    }
  }
  return false;
}

void UnmountImage(uint32_t id) {
  for (uint32_t index = 0; index < kMaximumMounts; ++index)
    if (g_mounts[index].occupied && g_mounts[index].id == id)
      g_mounts[index].occupied = false;
}

bool SamePrefix(const char* path, uint32_t length, const char* parent,
                uint32_t parent_length) {
  if (length <= parent_length) return false;
  for (uint32_t index = 0; index < parent_length; ++index)
    if (path[index] != parent[index]) return false;
  return parent_length == 0 || path[parent_length] == '/';
}

bool SameName(const char* left, uint32_t left_length, const char* right,
              uint32_t right_length) {
  if (left_length != right_length) return false;
  for (uint32_t index = 0; index < left_length; ++index)
    if (left[index] != right[index]) return false;
  return true;
}

bool EntryAt(uint32_t index, char* path, uint32_t* path_length,
             ooos::ErofsFile* file) {
  return g_image.EntryAt(index, file, path, ooos::kErofsMaximumPath + 1,
                         path_length) == ooos::ErofsStatus::kOk;
}

bool Enumerate(const ooos::module::FilesystemRequest& request,
               ooos::module::FilesystemReply* reply) {
  uint32_t parent_length = request.path_length;
  uint32_t scanned = request.offset;
  if (scanned > g_image.FileCount()) return false;
  for (; scanned < g_image.FileCount(); ++scanned) {
    char path[ooos::kErofsMaximumPath + 1]{};
    uint32_t path_length = 0;
    ooos::ErofsFile file{};
    if (!EntryAt(scanned, path, &path_length, &file) ||
        !SamePrefix(path, path_length, request.path, parent_length)) {
      continue;
    }
    uint32_t child_start = parent_length == 0 ? 0 : parent_length + 1;
    uint32_t child_end = child_start;
    while (child_end < path_length && path[child_end] != '/') ++child_end;
    const uint32_t child_length = child_end - child_start;
    if (child_length == 0 || child_length > ooos::module::kFilesystemMaximumName)
      continue;
    bool duplicate = false;
    for (uint32_t prior = 0; prior < scanned && !duplicate; ++prior) {
      char prior_path[ooos::kErofsMaximumPath + 1]{};
      uint32_t prior_length = 0;
      ooos::ErofsFile prior_file{};
      if (!EntryAt(prior, prior_path, &prior_length, &prior_file) ||
          !SamePrefix(prior_path, prior_length, request.path, parent_length))
        continue;
      uint32_t prior_start = parent_length == 0 ? 0 : parent_length + 1;
      uint32_t prior_end = prior_start;
      while (prior_end < prior_length && prior_path[prior_end] != '/') ++prior_end;
      duplicate = SameName(path + child_start, child_length,
                           prior_path + prior_start, prior_end - prior_start);
    }
    if (duplicate) continue;
    const bool directory = child_end < path_length;
    reply->status = ooos::module::FilesystemStatus::kOk;
    reply->entry_type = directory ? ooos::module::FilesystemEntryType::kDirectory
                                  : ooos::module::FilesystemEntryType::kFile;
    reply->cursor = scanned + 1;
    reply->name_length = child_length;
    for (uint32_t index = 0; index < child_length; ++index)
      reply->name[index] = path[child_start + index];
    if (!directory) {
      reply->object = scanned + 1;
      reply->total_length = file.size;
    }
    return true;
  }
  reply->status = ooos::module::FilesystemStatus::kEnd;
  reply->cursor = g_image.FileCount();
  return true;
}

bool Handle(const uint8_t* input, uint32_t input_length, uint8_t* output,
            uint32_t* output_length, uint32_t output_capacity,
            uint64_t sender) {
  ooos::module::FilesystemRequest request{};
  if (ooos::module::DecodeFilesystemRequest(input, input_length, &request) !=
      ooos::module::FilesystemProtocolStatus::kOk) {
    return false;
  }
  uint32_t reply_send = kInvalidHandle;
  uint64_t owner = 0;
  if (request.reply_endpoint == 0 ||
      Call(kOpenSendHandleWithOwner, request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send),
           reinterpret_cast<uint64_t>(&owner)) != 0 || owner != sender) {
    if (reply_send != kInvalidHandle) (void)Call(kClose, reply_send);
    return false;
  }
  ooos::module::FilesystemReply reply{};
  reply.version = ooos::module::kFilesystemProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = ooos::module::FilesystemStatus::kInvalidRequest;
  if (sender != g_trusted_vfs_process) {
    reply.status = ooos::module::FilesystemStatus::kPermissionDenied;
  } else if (request.operation == ooos::module::FilesystemOperation::kMount) {
    reply.status = request.parameter_length == 0 && MountImage(request.mount_instance)
                       ? ooos::module::FilesystemStatus::kOk
                       : ooos::module::FilesystemStatus::kInvalidRequest;
  } else if (!HasMount(request.mount_instance)) {
    reply.status = ooos::module::FilesystemStatus::kNotFound;
  } else if (request.operation == ooos::module::FilesystemOperation::kUnmount) {
    UnmountImage(request.mount_instance);
    reply.status = ooos::module::FilesystemStatus::kOk;
  } else if (request.operation == ooos::module::FilesystemOperation::kEnumerate) {
    if (!Enumerate(request, &reply))
      reply.status = ooos::module::FilesystemStatus::kInvalidRequest;
  } else if (request.operation == ooos::module::FilesystemOperation::kLookup) {
    uint32_t path_length = request.path_length;
    uint32_t needed = path_length + (path_length == 0 ? 0 : 1) + request.name_length;
    if (needed <= ooos::kErofsMaximumPath) {
      char path[ooos::kErofsMaximumPath + 1]{};
      uint32_t cursor = 0;
      for (; cursor < path_length; ++cursor) path[cursor] = request.path[cursor];
      if (cursor != 0) path[cursor++] = '/';
      for (uint32_t index = 0; index < request.name_length; ++index)
        path[cursor++] = request.name[index];
      path[cursor] = '\0';
      ooos::ErofsFile file{};
      if (g_image.Lookup(path, &file) == ooos::ErofsStatus::kOk) {
        reply.status = ooos::module::FilesystemStatus::kOk;
        reply.object = file.index + 1;
        reply.total_length = file.size;
        reply.entry_type = ooos::module::FilesystemEntryType::kFile;
        reply.name_length = request.name_length;
        for (uint32_t index = 0; index < request.name_length; ++index)
          reply.name[index] = request.name[index];
      } else {
        reply.status = ooos::module::FilesystemStatus::kNotFound;
      }
    }
  } else if (request.operation == ooos::module::FilesystemOperation::kRead) {
    char path[ooos::kErofsMaximumPath + 1]{};
    uint32_t path_length = 0;
    ooos::ErofsFile file{};
    if (request.object != 0 &&
        EntryAt(request.object - 1, path, &path_length, &file)) {
      uint32_t length = 0;
      if (g_image.Read(file, request.offset, reply.data,
                       request.maximum_result_length, &length) ==
          ooos::ErofsStatus::kOk) {
        reply.status = ooos::module::FilesystemStatus::kOk;
        reply.object = request.object;
        reply.total_length = file.size;
        reply.data_length = length;
      }
    } else {
      reply.status = ooos::module::FilesystemStatus::kNotFound;
    }
  } else if (request.operation == ooos::module::FilesystemOperation::kFlush) {
    reply.status = ooos::module::FilesystemStatus::kOk;
  } else if (request.operation == ooos::module::FilesystemOperation::kCreate ||
             request.operation == ooos::module::FilesystemOperation::kWrite ||
             request.operation == ooos::module::FilesystemOperation::kCreateDirectory) {
    reply.status = ooos::module::FilesystemStatus::kReadOnly;
  }
  const bool encoded = ooos::module::EncodeFilesystemReply(
                           reply, output, output_capacity, output_length) ==
                       ooos::module::FilesystemProtocolStatus::kOk;
  if (encoded)
    (void)Call(kSend, reply_send, reinterpret_cast<uint64_t>(output),
               *output_length);
  (void)Call(kClose, reply_send);
  return encoded;
}

bool Register(uint32_t discovery_endpoint, uint32_t service_endpoint) {
  uint32_t discovery_send = kInvalidHandle;
  uint32_t receive_handle = 0;
  uint32_t reply_endpoint = 0;
  if (Call(kOpenSendHandle, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send)) != 0 ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&receive_handle),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    return false;
  }
  ooos::DiscoveryRequestMessage request{};
  request.version = ooos::kDiscoveryProtocolVersion;
  request.request_id = 0x45524f01u;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = service_endpoint;
  request.name_length = 4;
  request.name[0] = 'e'; request.name[1] = 'r';
  request.name[2] = 'o'; request.name[3] = 'f';
  uint8_t wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t length = 0;
  if (ooos::EncodeDiscoveryRequest(request, wire, sizeof(wire), &length) !=
          ooos::DiscoveryProtocolStatus::kOk ||
      Call(kSend, discovery_send, reinterpret_cast<uint64_t>(wire), length) != 0) {
    return false;
  }
  uint8_t response[10]{};
  uint32_t response_length = 0;
  const bool received = Call(kReceive, receive_handle,
                             reinterpret_cast<uint64_t>(response),
                             sizeof(response),
                             reinterpret_cast<uint64_t>(&response_length)) == 0;
  ooos::DiscoveryReplyMessage decoded{};
  const bool okay = received &&
      ooos::DecodeDiscoveryReply(response, response_length, &decoded) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      decoded.request_id == request.request_id &&
      decoded.status == ooos::ServiceStatus::kOk &&
      decoded.endpoint == service_endpoint;
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, receive_handle);
  return okay;
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr ||
      Read32(startup_info) != kStartupInfoVersion ||
      Read32(startup_info + 4) != 1 || Read32(startup_info + 8) == 0 ||
      !LoadImage(Read32(startup_info + kStartupInfoHeaderBytes))) {
    Fail();
  }
  g_trusted_vfs_process = Read64(
      startup_info + kStartupInfoHeaderBytes + kStartupInfoHandleBytes);
  if (g_trusted_vfs_process == 0) Fail();
  uint32_t receive_handle = 0;
  uint32_t service_endpoint = 0;
  if (Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&receive_handle),
           reinterpret_cast<uint64_t>(&service_endpoint)) != 0 ||
      Call(kRegisterFilesystemService, service_endpoint) != 0 ||
      !Register(Read32(startup_info + 8), service_endpoint)) {
    Fail();
  }
  uint8_t request[ooos::module::kFilesystemMaximumMessageBytes]{};
  uint8_t reply[ooos::module::kFilesystemReplyHeaderBytes +
                ooos::module::kFilesystemMaximumName +
                ooos::module::kFilesystemMaximumDataBytes]{};
  for (;;) {
    uint32_t length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, receive_handle,
             reinterpret_cast<uint64_t>(request), sizeof(request),
             reinterpret_cast<uint64_t>(&length),
             reinterpret_cast<uint64_t>(&sender)) != 0) {
      Fail();
    }
    uint32_t reply_length = 0;
    (void)Handle(request, length, reply, &reply_length, sizeof(reply), sender);
  }
}
