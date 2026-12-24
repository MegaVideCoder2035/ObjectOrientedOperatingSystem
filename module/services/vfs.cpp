#include <stdint.h>

#include "ooos/discovery_protocol.h"
#include "ooos/folder_protocol.h"
#include "ooos/mount_table.h"
#include "ooos/vfs_namespace.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceive = 3;
constexpr uint64_t kClose = 6;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandle = 9;
constexpr uint64_t kReceiveWithSender = 10;
constexpr uint64_t kOpenSendHandleWithOwner = 11;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kStartupInfoVersion = 2;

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
  for (;;) __asm__ volatile("ud2");
}

struct VfsState {
  ooos::FolderTree folders;
  ooos::MountTable mounts;
};

VfsState g_vfs;

ooos::ServiceStatus FolderService(ooos::FolderId folder,
                                   ooos::ServiceId* service) {
  if (service == nullptr || !g_vfs.folders.IsValid(folder))
    return ooos::ServiceStatus::kInvalidMount;
  ooos::FolderId current = folder;
  while (true) {
    const ooos::ServiceStatus status = g_vfs.mounts.GetMount(current, service);
    if (status == ooos::ServiceStatus::kOk ||
        status == ooos::ServiceStatus::kInvalidMount) {
      return status;
    }
    ooos::FolderId parent = current;
    if (g_vfs.folders.Parent(current, &parent) != ooos::ServiceStatus::kOk ||
        parent == current) {
      return ooos::ServiceStatus::kNotFound;
    }
    current = parent;
  }
}

ooos::ServiceStatus ResolvePath(ooos::FolderId start, const char* path,
                                 ooos::FolderId* folder,
                                 ooos::ServiceId* service) {
  if (path == nullptr || path[0] == '\0' || folder == nullptr)
    return ooos::ServiceStatus::kInvalidName;
  uint32_t path_length = 0;
  while (path[path_length] != '\0') {
    if (path_length >= ooos::kMaximumFolderPath)
      return ooos::ServiceStatus::kInvalidName;
    ++path_length;
  }
  if (!g_vfs.folders.IsValid(start)) return ooos::ServiceStatus::kNotFound;

  ooos::FolderId current = path[0] == '/' ? g_vfs.folders.Root() : start;
  uint32_t index = path[0] == '/' ? 1 : 0;
  while (path[index] != '\0') {
    while (path[index] == '/') ++index;
    if (path[index] == '\0') break;
    const uint32_t component_start = index;
    while (path[index] != '\0' && path[index] != '/') ++index;
    const uint32_t component_length = index - component_start;
    if (component_length > ooos::kMaximumFolderName)
      return ooos::ServiceStatus::kInvalidName;
    if (component_length == 1 && path[component_start] == '.') continue;
    if (component_length == 2 && path[component_start] == '.' &&
        path[component_start + 1] == '.') {
      ooos::FolderId parent = current;
      if (g_vfs.folders.Parent(current, &parent) != ooos::ServiceStatus::kOk)
        return ooos::ServiceStatus::kNotFound;
      current = parent;
      continue;
    }
    ooos::ServiceId mounted = 0;
    const ooos::ServiceStatus mount_status =
        g_vfs.mounts.GetMount(current, &mounted);
    if (mount_status == ooos::ServiceStatus::kInvalidMount)
      return mount_status;
    char component[ooos::kMaximumFolderName + 1]{};
    for (uint32_t offset = 0; offset < component_length; ++offset)
      component[offset] = path[component_start + offset];
    ooos::FolderId next = 0;
    const ooos::ServiceStatus lookup =
        g_vfs.folders.Lookup(current, component, &next);
    if (lookup != ooos::ServiceStatus::kOk) return lookup;
    current = next;
  }
  ooos::ServiceId mounted = 0;
  const ooos::ServiceStatus mount_status =
      g_vfs.mounts.GetMount(current, &mounted);
  if (mount_status == ooos::ServiceStatus::kInvalidMount) return mount_status;
  *folder = current;
  if (service != nullptr) {
    const ooos::ServiceStatus route = FolderService(current, service);
    if (route != ooos::ServiceStatus::kOk &&
        route != ooos::ServiceStatus::kNotFound) {
      return route;
    }
    if (route == ooos::ServiceStatus::kNotFound) *service = 0;
  }
  return ooos::ServiceStatus::kOk;
}

void FillRoute(ooos::FolderId folder, ooos::FolderReplyMessage* reply) {
  ooos::ServiceId endpoint = 0;
  const ooos::ServiceStatus status = FolderService(folder, &endpoint);
  if (status == ooos::ServiceStatus::kOk) {
    reply->service = endpoint;
    reply->endpoint = endpoint;
  } else if (status != ooos::ServiceStatus::kNotFound) {
    reply->status = status;
  }
}

bool HandleRequest(const uint8_t* input, uint32_t input_length,
                   uint8_t* output, uint32_t output_capacity,
                   uint32_t* output_length, ooos::ObjectId sender) {
  ooos::FolderRequestMessage request{};
  if (ooos::DecodeFolderRequest(input, input_length, &request) !=
      ooos::FolderProtocolStatus::kOk) {
    return false;
  }
  uint32_t reply_send = kInvalidHandle;
  uint64_t reply_owner = 0;
  if (request.reply_endpoint == 0 ||
      Call(kOpenSendHandleWithOwner, request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send),
           reinterpret_cast<uint64_t>(&reply_owner)) != 0 ||
      reply_owner != sender) {
    if (reply_send != kInvalidHandle) (void)Call(kClose, reply_send);
    return false;
  }

  ooos::FolderReplyMessage reply{};
  reply.version = ooos::kFolderProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = ooos::ServiceStatus::kInvalidMount;
  switch (request.request) {
    case ooos::FolderRequest::kCreate:
      reply.status = g_vfs.folders.Create(request.folder, request.name,
                                          &reply.folder);
      if (reply.status == ooos::ServiceStatus::kOk) FillRoute(reply.folder, &reply);
      break;
    case ooos::FolderRequest::kLookup:
      reply.status = g_vfs.folders.Lookup(request.folder, request.name,
                                          &reply.folder);
      if (reply.status == ooos::ServiceStatus::kOk) FillRoute(reply.folder, &reply);
      break;
    case ooos::FolderRequest::kMount:
      reply.status = g_vfs.folders.IsValid(request.folder)
                         ? g_vfs.mounts.Mount(
                               request.folder, request.service,
                               request.parameters, request.parameter_length,
                               nullptr)
                         : ooos::ServiceStatus::kInvalidMount;
      reply.folder = request.folder;
      if (reply.status == ooos::ServiceStatus::kOk) FillRoute(reply.folder, &reply);
      break;
    case ooos::FolderRequest::kLookupPath:
      reply.status = ResolvePath(request.folder, request.name, &reply.folder,
                                 &reply.service);
      if (reply.status == ooos::ServiceStatus::kOk)
        reply.endpoint = reply.service;
      break;
  }
  const bool encoded =
      ooos::EncodeFolderReply(reply, output, output_capacity, output_length) ==
      ooos::FolderProtocolStatus::kOk;
  if (encoded)
    (void)Call(kSend, reply_send, reinterpret_cast<uint64_t>(output),
               *output_length);
  (void)Call(kClose, reply_send);
  return encoded;
}

bool RegisterVfs(uint32_t discovery_endpoint, uint32_t service_endpoint) {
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
  request.request_id = 0x56465301u;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = service_endpoint;
  request.name_length = 3;
  request.name[0] = 'v';
  request.name[1] = 'f';
  request.name[2] = 's';
  request.reply_endpoint = reply_endpoint;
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
  if (Call(kReceive, reply_receive, reinterpret_cast<uint64_t>(reply_wire),
           sizeof(reply_wire), reinterpret_cast<uint64_t>(&reply_length)) != 0) {
    return false;
  }
  ooos::DiscoveryReplyMessage decoded{};
  const bool success =
      ooos::DecodeDiscoveryReply(reply_wire, reply_length, &decoded) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      decoded.request_id == request.request_id &&
      decoded.status == ooos::ServiceStatus::kOk &&
      decoded.endpoint == service_endpoint;
  (void)Call(kClose, discovery_send);
  (void)Call(kClose, reply_receive);
  return success;
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != kStartupInfoVersion ||
      Read32(startup_info + 4) != 0) {
    Fail();
  }
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  if (discovery_endpoint == 0) Fail();

  g_vfs.folders.Initialize();
  g_vfs.mounts.Initialize();
  uint32_t receive_handle = 0;
  uint32_t service_endpoint = 0;
  if (Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&receive_handle),
           reinterpret_cast<uint64_t>(&service_endpoint)) != 0 ||
      !RegisterVfs(discovery_endpoint, service_endpoint)) {
    Fail();
  }

  uint8_t request[ooos::kMaximumFolderMessageSize]{};
  uint8_t reply[ooos::kMaximumFolderMessageSize]{};
  for (;;) {
    uint32_t length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, receive_handle,
             reinterpret_cast<uint64_t>(request), sizeof(request),
             reinterpret_cast<uint64_t>(&length),
             reinterpret_cast<uint64_t>(&sender)) != 0) {
      Fail();
    }
    // Malformed requests and inaccessible reply endpoints are client errors.
    // Drop them and keep the long-lived VFS service available.
    (void)HandleRequest(request, length, reply, sizeof(reply), &length, sender);
  }
}
