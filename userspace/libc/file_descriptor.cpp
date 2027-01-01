#include "ooos/file_descriptor.h"

#include <stddef.h>
#include <stdint.h>
#include <limits.h>

#include "errno.h"
#include "fcntl.h"
#include "ooos/discovery_protocol.h"
#include "ooos/native_syscall.h"
#include "ooos/terminal.h"
#include "ooos/user_syscall.h"
#include "ooos/vfs_object_operations.h"
#include "ooos/vfs_object_protocol.h"
#include "ooos/wire.h"
#include "stdlib.h"
#include "sys/stat.h"
#include "unistd.h"

namespace ooos::userspace {
namespace {

constexpr int kFirstDescriptor = 3;
constexpr uint32_t kMaximumPathBytes = 4096;
constexpr uint32_t kMaximumReadBytes =
    module::kVfsObjectMaximumRangeBytes;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint64_t kUseCurrentTransaction = UINT64_MAX;

struct Descriptor {
  bool occupied = false;
  uint64_t token = 0;
  uint64_t size = 0;
  uint64_t offset = 0;
  uint64_t revision = 0;
  uint64_t identity = 0;
  uint32_t mount_instance = 0;
  int flags = O_RDONLY;
};

Descriptor* g_descriptors = nullptr;
uint32_t g_descriptor_capacity = 0;
uint32_t g_discovery_endpoint = 0;
uint32_t g_vfs_send_handle = kInvalidHandle;
uint32_t g_reply_receive_handle = kInvalidHandle;
uint32_t g_reply_endpoint = 0;
uint64_t g_vfs_owner = 0;
uint32_t g_next_request_id = 1;
uint64_t g_current_transaction = 0;
bool g_standard_descriptor_open[3] = {true, true, true};

uint32_t NextRequestId() {
  uint32_t result = g_next_request_id++;
  if (result == 0) result = g_next_request_id++;
  if (g_next_request_id == 0) g_next_request_id = 1;
  return result;
}

void ClearDescriptors() {
  for (uint32_t index = 0; index < g_descriptor_capacity; ++index)
    g_descriptors[index] = Descriptor{};
}

void DisconnectVfs() {
  if (g_vfs_send_handle != kInvalidHandle) {
    (void)NativeCall(module::NativeSyscall::kClose, g_vfs_send_handle);
  }
  if (g_reply_receive_handle != kInvalidHandle) {
    (void)NativeCall(module::NativeSyscall::kClose,
                     g_reply_receive_handle);
  }
  g_vfs_send_handle = kInvalidHandle;
  g_reply_receive_handle = kInvalidHandle;
  g_reply_endpoint = 0;
  g_vfs_owner = 0;
  ClearDescriptors();
}

int StatusErrno(module::VfsObjectStatus status) {
  switch (status) {
    case module::VfsObjectStatus::kOk: return 0;
    case module::VfsObjectStatus::kInvalidRequest: return EINVAL;
    case module::VfsObjectStatus::kNotFound: return ENOENT;
    case module::VfsObjectStatus::kAlreadyExists: return EEXIST;
    case module::VfsObjectStatus::kPermissionDenied: return EACCES;
    case module::VfsObjectStatus::kNoSpace: return ENOSPC;
    case module::VfsObjectStatus::kStaleToken: return EBADF;
    case module::VfsObjectStatus::kConflict: return EAGAIN;
    case module::VfsObjectStatus::kInvalidMount: return EIO;
    case module::VfsObjectStatus::kTransactionTooLarge: return EFBIG;
    case module::VfsObjectStatus::kOutcomeUnknown: return EIO;
    case module::VfsObjectStatus::kUnsupported: return ENOSYS;
    case module::VfsObjectStatus::kIoError: return EIO;
    case module::VfsObjectStatus::kReadOnly: return EROFS;
    case module::VfsObjectStatus::kTableFull: return EMFILE;
    case module::VfsObjectStatus::kDirectoryNotEmpty: return ENOTEMPTY;
  }
  return EIO;
}

bool ConnectToVfs() {
  if (g_vfs_send_handle != kInvalidHandle &&
      g_reply_receive_handle != kInvalidHandle) {
    return true;
  }
  if (g_discovery_endpoint == 0) {
    errno = ENOSYS;
    return false;
  }

  uint32_t discovery_send = kInvalidHandle;
  uint64_t discovery_owner = 0;
  if (NativeCall(module::NativeSyscall::kOpenSendHandleWithOwner,
                 g_discovery_endpoint,
                 reinterpret_cast<uint64_t>(&discovery_send),
                 reinterpret_cast<uint64_t>(&discovery_owner)) != 0 ||
      discovery_owner == 0) {
    if (discovery_send != kInvalidHandle)
      (void)NativeCall(module::NativeSyscall::kClose, discovery_send);
    errno = EIO;
    return false;
  }

  uint32_t reply_receive = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  if (NativeCall(module::NativeSyscall::kCreateEndpoint, 1,
                 reinterpret_cast<uint64_t>(&reply_receive),
                 reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    (void)NativeCall(module::NativeSyscall::kClose, discovery_send);
    errno = EIO;
    return false;
  }

  DiscoveryRequestMessage request{};
  request.version = kDiscoveryProtocolVersion;
  request.request_id = NextRequestId();
  request.request = DiscoveryRequest::kLookup;
  request.reply_endpoint = reply_endpoint;
  request.name_length = 3;
  request.name[0] = 'v';
  request.name[1] = 'f';
  request.name[2] = 's';
  uint8_t request_wire[kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  const bool encoded =
      EncodeDiscoveryRequest(request, request_wire, sizeof(request_wire),
                             &request_length) ==
      DiscoveryProtocolStatus::kOk;
  bool sent = false;
  if (encoded) {
    sent = NativeCall(module::NativeSyscall::kSend, discovery_send,
                      reinterpret_cast<uint64_t>(request_wire),
                      request_length) == 0;
  }
  uint8_t reply_wire[10]{};
  uint32_t reply_length = 0;
  uint64_t reply_sender = 0;
  const bool received = sent &&
      NativeCall(module::NativeSyscall::kReceiveWithSender, reply_receive,
                 reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
                 reinterpret_cast<uint64_t>(&reply_length),
                 reinterpret_cast<uint64_t>(&reply_sender)) == 0 &&
      reply_sender == discovery_owner;
  DiscoveryReplyMessage reply{};
  const bool decoded = received &&
      DecodeDiscoveryReply(reply_wire, reply_length, &reply) ==
          DiscoveryProtocolStatus::kOk &&
      reply.request_id == request.request_id &&
      reply.status == ServiceStatus::kOk;
  (void)NativeCall(module::NativeSyscall::kClose, discovery_send);
  if (!decoded) {
    (void)NativeCall(module::NativeSyscall::kClose, reply_receive);
    errno = received ? ENOENT : EIO;
    return false;
  }

  uint32_t vfs_send = kInvalidHandle;
  uint64_t vfs_owner = 0;
  if (NativeCall(module::NativeSyscall::kOpenSendHandleWithOwner,
                 reply.endpoint, reinterpret_cast<uint64_t>(&vfs_send),
                 reinterpret_cast<uint64_t>(&vfs_owner)) != 0 ||
      vfs_owner == 0) {
    if (vfs_send != kInvalidHandle)
      (void)NativeCall(module::NativeSyscall::kClose, vfs_send);
    (void)NativeCall(module::NativeSyscall::kClose, reply_receive);
    errno = EIO;
    return false;
  }
  g_vfs_send_handle = vfs_send;
  g_reply_receive_handle = reply_receive;
  g_reply_endpoint = reply_endpoint;
  g_vfs_owner = vfs_owner;
  return true;
}

bool VfsCall(module::VfsObjectOperation operation, const uint8_t* payload,
             uint32_t payload_length, uint8_t* reply_payload,
             uint32_t reply_capacity, uint32_t* reply_length,
             uint64_t transaction_id = kUseCurrentTransaction) {
  if (reply_length == nullptr ||
      (reply_capacity != 0 && reply_payload == nullptr) ||
      payload_length > module::kVfsObjectMaximumPayloadBytes ||
      (payload_length != 0 && payload == nullptr) ||
      reply_capacity > module::kVfsObjectMaximumMessageBytes -
                           module::kVfsObjectReplyHeaderBytes) {
    errno = EINVAL;
    return false;
  }
  if (!ConnectToVfs()) return false;
  if (transaction_id == kUseCurrentTransaction)
    transaction_id = g_current_transaction;

  const uint32_t request_capacity =
      module::kVfsObjectRequestHeaderBytes + payload_length;
  auto* request_wire = static_cast<uint8_t*>(malloc(request_capacity));
  if (request_wire == nullptr) {
    errno = ENOMEM;
    return false;
  }
  uint32_t encoded_length = 0;
  const uint32_t request_id = NextRequestId();
  const module::VfsObjectRequest request{
      module::kVfsObjectProtocolVersion, request_id, operation,
      g_reply_endpoint, transaction_id, payload_length, payload};
  if (module::EncodeVfsObjectRequest(
          request, request_wire, request_capacity, &encoded_length) !=
      module::VfsObjectProtocolStatus::kOk) {
    free(request_wire);
    errno = EINVAL;
    return false;
  }
  const uint32_t capacity = reply_capacity +
                            module::kVfsObjectReplyHeaderBytes;
  auto* reply_wire = static_cast<uint8_t*>(malloc(capacity));
  if (reply_wire == nullptr) {
    free(request_wire);
    errno = ENOMEM;
    return false;
  }
  if (NativeCall(module::NativeSyscall::kSend, g_vfs_send_handle,
                 reinterpret_cast<uint64_t>(request_wire), encoded_length) !=
      0) {
    free(request_wire);
    free(reply_wire);
    DisconnectVfs();
    errno = EIO;
    return false;
  }
  free(request_wire);

  uint32_t received_length = 0;
  uint64_t response_sender = 0;
  const bool received =
      NativeCall(module::NativeSyscall::kReceiveWithSender,
                 g_reply_receive_handle,
                 reinterpret_cast<uint64_t>(reply_wire), capacity,
                 reinterpret_cast<uint64_t>(&received_length),
                 reinterpret_cast<uint64_t>(&response_sender)) == 0 &&
      response_sender == g_vfs_owner;
  module::VfsObjectReply reply{};
  const bool decoded = received &&
      module::DecodeVfsObjectReply(reply_wire, received_length, &reply) ==
          module::VfsObjectProtocolStatus::kOk &&
      reply.request_id == request_id;
  if (!decoded) {
    free(reply_wire);
    DisconnectVfs();
    errno = EIO;
    return false;
  }
  if (reply.status != module::VfsObjectStatus::kOk) {
    free(reply_wire);
    errno = StatusErrno(reply.status);
    return false;
  }
  if (reply.payload_length > reply_capacity) {
    free(reply_wire);
    DisconnectVfs();
    errno = EIO;
    return false;
  }
  for (uint32_t index = 0; index < reply.payload_length; ++index)
    reply_payload[index] = reply.payload[index];
  *reply_length = reply.payload_length;
  free(reply_wire);
  return true;
}

bool LookupComponent(uint32_t folder, const char* component,
                     uint32_t component_length, uint8_t* kind,
                     uint64_t* identity) {
  uint8_t request_payload[5 + module::kVfsObjectMaximumComponentBytes]{};
  wire::Write32(request_payload, folder);
  request_payload[4] = static_cast<uint8_t>(component_length);
  for (uint32_t index = 0; index < component_length; ++index)
    request_payload[5 + index] = static_cast<uint8_t>(component[index]);
  uint8_t result[module::kVfsObjectLookupResultBytes]{};
  uint32_t result_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kLookup, request_payload,
               5 + component_length, result, sizeof(result), &result_length)) {
    return false;
  }
  if (result_length != sizeof(result) ||
      result[0] < static_cast<uint8_t>(module::VfsObjectTargetKind::kDirectory) ||
      result[0] > static_cast<uint8_t>(module::VfsObjectTargetKind::kFile)) {
    errno = EIO;
    return false;
  }
  *kind = result[0];
  *identity = wire::Read64(result + 1);
  if (*identity == 0) {
    errno = EIO;
    return false;
  }
  return true;
}

bool ResolveDirectoryPathBytes(const char* path, uint32_t path_length,
                               uint32_t* folder_id) {
  if (path == nullptr || folder_id == nullptr || path_length == 0 ||
      path[0] != '/') {
    errno = EINVAL;
    return false;
  }
  uint32_t folder = 1;
  uint32_t cursor = 1;
  while (cursor < path_length) {
    while (cursor < path_length && path[cursor] == '/') ++cursor;
    if (cursor == path_length) break;
    const uint32_t start = cursor;
    while (cursor < path_length && path[cursor] != '/') ++cursor;
    const uint32_t length = cursor - start;
    if (length == 1 && path[start] == '.') continue;
    if (length == 2 && path[start] == '.' && path[start + 1] == '.') {
      errno = EINVAL;
      return false;
    }
    if (length > module::kVfsObjectMaximumComponentBytes) {
      errno = ENAMETOOLONG;
      return false;
    }
    uint8_t kind = 0;
    uint64_t identity = 0;
    if (!LookupComponent(folder, path + start, length, &kind, &identity))
      return false;
    if (kind != static_cast<uint8_t>(module::VfsObjectTargetKind::kDirectory) ||
        identity > UINT32_MAX) {
      errno = ENOTDIR;
      return false;
    }
    folder = static_cast<uint32_t>(identity);
  }
  *folder_id = folder;
  return true;
}

bool RefreshDescriptor(Descriptor* entry) {
  uint8_t request_payload[module::kVfsObjectTokenBytes]{};
  wire::Write64(request_payload, entry->token);
  uint8_t result[module::kVfsObjectDescribeResultBytes]{};
  uint32_t result_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kDescribe, request_payload,
               sizeof(request_payload), result, sizeof(result),
               &result_length)) {
    return false;
  }
  if (result_length != sizeof(result)) {
    errno = EIO;
    return false;
  }
  entry->size = wire::Read64(result);
  entry->revision = wire::Read64(result + 8);
  entry->identity = wire::Read64(result + 16);
  const uint64_t mount_instance = wire::Read64(result + 24);
  if (entry->identity == 0 || mount_instance == 0 ||
      mount_instance > UINT32_MAX) {
    errno = EIO;
    return false;
  }
  entry->mount_instance = static_cast<uint32_t>(mount_instance);
  return true;
}

bool ResizeDescriptor(Descriptor* entry, uint64_t size) {
  uint8_t payload[module::kVfsObjectResizeRequestBytes]{};
  wire::Write64(payload, entry->token);
  wire::Write64(payload + 8, entry->revision);
  wire::Write64(payload + 16, size);
  uint8_t result[module::kVfsObjectMutationResultBytes]{};
  uint32_t result_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kResize, payload, sizeof(payload),
               result, sizeof(result), &result_length)) {
    return false;
  }
  if (result_length != sizeof(result)) {
    errno = EIO;
    return false;
  }
  entry->revision = wire::Read64(result);
  entry->size = wire::Read64(result + 8);
  return true;
}

ssize_t WriteRangeAt(Descriptor* entry, const void* buffer, size_t count,
                     uint64_t offset, uint64_t expected_revision) {
  const uint32_t amount = count > kMaximumReadBytes
                              ? kMaximumReadBytes
                              : static_cast<uint32_t>(count);
  if (offset > static_cast<uint64_t>(LONG_MAX)) {
    errno = EFBIG;
    return -1;
  }
  const uint64_t remaining_off_t =
      static_cast<uint64_t>(LONG_MAX) - offset;
  const uint32_t bounded_amount =
      remaining_off_t < amount ? static_cast<uint32_t>(remaining_off_t) : amount;
  if (bounded_amount == 0) {
    errno = EFBIG;
    return -1;
  }
  const uint32_t payload_length =
      module::kVfsObjectWriteRangeHeaderBytes + bounded_amount;
  auto* payload = static_cast<uint8_t*>(malloc(payload_length));
  if (payload == nullptr) {
    errno = ENOMEM;
    return -1;
  }
  wire::Write64(payload, entry->token);
  wire::Write64(payload + 8, expected_revision);
  wire::Write64(payload + 16, offset);
  for (uint32_t index = 0; index < bounded_amount; ++index)
    payload[module::kVfsObjectWriteRangeHeaderBytes + index] =
        static_cast<const uint8_t*>(buffer)[index];
  uint8_t result[module::kVfsObjectMutationResultBytes]{};
  uint32_t result_length = 0;
  const bool written = VfsCall(module::VfsObjectOperation::kWriteRange,
                               payload, payload_length, result, sizeof(result),
                               &result_length);
  free(payload);
  if (!written) return -1;
  if (result_length != sizeof(result)) {
    errno = EIO;
    return -1;
  }
  entry->revision = wire::Read64(result);
  entry->size = wire::Read64(result + 8);
  return static_cast<ssize_t>(bounded_amount);
}

int FindFreeDescriptor() {
  for (uint32_t index = 0; index < g_descriptor_capacity; ++index) {
    if (!g_descriptors[index].occupied)
      return kFirstDescriptor + static_cast<int>(index);
  }
  if (g_descriptor_capacity >=
      static_cast<uint32_t>(INT_MAX - kFirstDescriptor + 1)) {
    errno = EMFILE;
    return -1;
  }
  const uint32_t old_capacity = g_descriptor_capacity;
  uint32_t new_capacity = old_capacity == 0 ? 8 : old_capacity * 2;
  const uint32_t maximum_capacity =
      static_cast<uint32_t>(INT_MAX - kFirstDescriptor + 1);
  if (new_capacity < old_capacity || new_capacity > maximum_capacity)
    new_capacity = maximum_capacity;
  if (new_capacity <= old_capacity) {
    errno = EMFILE;
    return -1;
  }
  auto* grown = static_cast<Descriptor*>(
      realloc(g_descriptors, static_cast<size_t>(new_capacity) *
                                 sizeof(Descriptor)));
  if (grown == nullptr) {
    errno = ENOMEM;
    return -1;
  }
  g_descriptors = grown;
  for (uint32_t index = old_capacity; index < new_capacity; ++index)
    g_descriptors[index] = Descriptor{};
  g_descriptor_capacity = new_capacity;
  return kFirstDescriptor + static_cast<int>(old_capacity);
}

Descriptor* FindDescriptor(int descriptor) {
  if (descriptor < kFirstDescriptor ||
      static_cast<uint32_t>(descriptor - kFirstDescriptor) >=
          g_descriptor_capacity) {
    return nullptr;
  }
  Descriptor& entry = g_descriptors[descriptor - kFirstDescriptor];
  return entry.occupied ? &entry : nullptr;
}

}  // namespace

bool ResolveDirectoryPath(const char* path, uint32_t* folder_id) {
  if (path == nullptr || folder_id == nullptr) {
    errno = EINVAL;
    return false;
  }
  uint32_t path_length = 0;
  while (path_length < kMaximumPathBytes && path[path_length] != '\0')
    ++path_length;
  if (path_length == 0) {
    errno = ENOENT;
    return false;
  }
  if (path_length == kMaximumPathBytes) {
    errno = ENAMETOOLONG;
    return false;
  }
  return ResolveDirectoryPathBytes(path, path_length, folder_id);
}

int RemovePath(const char* path, bool require_directory, bool require_file) {
  if (path == nullptr || (require_directory && require_file)) {
    errno = EINVAL;
    return -1;
  }
  uint32_t path_length = 0;
  while (path_length < kMaximumPathBytes && path[path_length] != '\0')
    ++path_length;
  if (path_length == 0) {
    errno = ENOENT;
    return -1;
  }
  if (path_length == kMaximumPathBytes) {
    errno = ENAMETOOLONG;
    return -1;
  }
  if (path[0] != '/') {
    errno = EINVAL;
    return -1;
  }

  uint32_t end = path_length;
  while (end > 1 && path[end - 1] == '/') --end;
  const bool had_trailing_separator = end != path_length;
  if (end == 1) {
    errno = EBUSY;
    return -1;
  }
  if (require_file && end != path_length) {
    errno = ENOTDIR;
    return -1;
  }
  uint32_t component_start = end;
  while (component_start > 0 && path[component_start - 1] != '/')
    --component_start;
  const uint32_t component_length = end - component_start;
  if (component_length == 0) {
    errno = EINVAL;
    return -1;
  }
  if (component_length > module::kVfsObjectMaximumComponentBytes) {
    errno = ENAMETOOLONG;
    return -1;
  }
  if ((component_length == 1 && path[component_start] == '.') ||
      (component_length == 2 && path[component_start] == '.' &&
       path[component_start + 1] == '.')) {
    errno = EINVAL;
    return -1;
  }

  uint32_t folder = 0;
  const uint32_t parent_length = component_start == 0 ? 1 : component_start;
  if (!ResolveDirectoryPathBytes(path, parent_length, &folder)) return -1;

  uint8_t target_kind = 0;
  uint64_t target_identity = 0;
  if (!LookupComponent(folder, path + component_start, component_length,
                       &target_kind, &target_identity)) {
    return -1;
  }
  (void)target_identity;
  const bool is_directory =
      target_kind == static_cast<uint8_t>(module::VfsObjectTargetKind::kDirectory);
  if (require_directory && !is_directory) {
    errno = ENOTDIR;
    return -1;
  }
  if (require_file && is_directory) {
    errno = EISDIR;
    return -1;
  }
  if (had_trailing_separator && !is_directory) {
    errno = ENOTDIR;
    return -1;
  }

  uint8_t payload[5 + module::kVfsObjectMaximumComponentBytes]{};
  wire::Write32(payload, folder);
  payload[4] = static_cast<uint8_t>(component_length);
  for (uint32_t index = 0; index < component_length; ++index)
    payload[5 + index] = static_cast<uint8_t>(path[component_start + index]);
  uint32_t reply_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kRemove, payload,
               5 + component_length, nullptr, 0, &reply_length)) {
    return -1;
  }
  if (reply_length != 0) {
    errno = EIO;
    return -1;
  }
  return 0;
}

int SetObjectPermissions(int descriptor, const uint8_t* encoded_value,
                         uint16_t encoded_value_length) {
  if (encoded_value == nullptr || encoded_value_length == 0) {
    errno = EINVAL;
    return -1;
  }
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  constexpr char kPermissionsField[] = "oo.permissions";
  const uint32_t payload_length =
      module::kVfsObjectSetRequestHeaderBytes + sizeof(kPermissionsField) - 1 +
      encoded_value_length;
  if (payload_length > module::kVfsObjectMaximumPayloadBytes) {
    errno = EINVAL;
    return -1;
  }
  auto* payload = static_cast<uint8_t*>(malloc(payload_length));
  if (payload == nullptr) {
    errno = ENOMEM;
    return -1;
  }
  wire::Write64(payload, entry->token);
  wire::Write64(payload + 8, entry->revision);
  wire::Write16(payload + module::kVfsObjectSetFieldLengthOffsetBytes,
                sizeof(kPermissionsField) - 1);
  for (uint32_t index = 0; index < sizeof(kPermissionsField) - 1; ++index)
    payload[module::kVfsObjectSetRequestHeaderBytes + index] =
        static_cast<uint8_t>(kPermissionsField[index]);
  for (uint32_t index = 0; index < encoded_value_length; ++index)
    payload[module::kVfsObjectSetRequestHeaderBytes +
            sizeof(kPermissionsField) - 1 + index] = encoded_value[index];
  uint8_t result[module::kVfsObjectMutationResultBytes]{};
  uint32_t result_length = 0;
  const bool updated = VfsCall(module::VfsObjectOperation::kSetPermissions,
                               payload, payload_length, result, sizeof(result),
                               &result_length);
  free(payload);
  if (!updated) return -1;
  if (result_length != sizeof(result)) {
    errno = EIO;
    return -1;
  }
  entry->revision = wire::Read64(result);
  entry->size = wire::Read64(result + 8);
  return 0;
}

bool ListDirectoryPage(uint32_t folder_id, uint64_t cursor,
                       uint16_t maximum_entries, uint8_t* result,
                       uint32_t result_capacity, uint32_t* result_length) {
  if (folder_id == 0 || maximum_entries == 0 ||
      maximum_entries > module::kVfsObjectMaximumListEntries) {
    errno = EINVAL;
    return false;
  }
  uint8_t payload[module::kVfsObjectListRequestBytes]{};
  wire::Write32(payload, folder_id);
  wire::Write64(payload + 4, cursor);
  wire::Write16(payload + 12, maximum_entries);
  return VfsCall(module::VfsObjectOperation::kList, payload, sizeof(payload),
                 result, result_capacity, result_length);
}

bool CloseDirectoryList(uint64_t cursor) {
  if (cursor == 0) return true;
  uint8_t payload[module::kVfsObjectTokenBytes]{};
  wire::Write64(payload, cursor);
  uint32_t result_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kCloseList, payload,
               sizeof(payload), nullptr, 0, &result_length)) {
    return false;
  }
  if (result_length != 0) {
    errno = EIO;
    return false;
  }
  return true;
}

bool BeginObjectTransaction(uint32_t folder_id, const uint8_t save_id[16],
                            uint64_t* token) {
  if (folder_id == 0 || save_id == nullptr || token == nullptr) {
    errno = EINVAL;
    return false;
  }
  if (g_current_transaction != 0) {
    errno = EBUSY;
    return false;
  }
  uint8_t payload[module::kVfsObjectBeginRequestBytes]{};
  wire::Write32(payload, folder_id);
  for (uint32_t index = 0; index < module::kVfsObjectSaveIdBytes; ++index)
    payload[sizeof(uint32_t) + index] = save_id[index];
  uint8_t result[sizeof(uint64_t)]{};
  uint32_t result_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kBegin, payload, sizeof(payload),
               result, sizeof(result), &result_length, 0)) {
    return false;
  }
  if (result_length != sizeof(result)) {
    errno = EIO;
    return false;
  }
  const uint64_t issued = wire::Read64(result);
  if (issued == 0) {
    errno = EIO;
    return false;
  }
  g_current_transaction = issued;
  *token = issued;
  return true;
}

bool QueryObjectSave(uint32_t folder_id, const uint8_t save_id[16],
                     uint8_t fingerprint[16], ObjectSaveOutcome* outcome) {
  if (folder_id == 0 || save_id == nullptr || fingerprint == nullptr ||
      outcome == nullptr) {
    errno = EINVAL;
    return false;
  }
  uint8_t payload[module::kVfsObjectBeginRequestBytes]{};
  wire::Write32(payload, folder_id);
  for (uint32_t index = 0; index < module::kVfsObjectSaveIdBytes; ++index)
    payload[sizeof(uint32_t) + index] = save_id[index];
  uint8_t result[module::kVfsObjectSaveReceiptBytes]{};
  uint32_t result_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kQuerySave, payload,
               sizeof(payload), result, sizeof(result), &result_length, 0)) {
    return false;
  }
  if (result_length != sizeof(result) ||
      (result[module::kVfsObjectSaveFingerprintBytes] !=
           static_cast<uint8_t>(ObjectSaveOutcome::kCommitted) &&
       result[module::kVfsObjectSaveFingerprintBytes] !=
           static_cast<uint8_t>(ObjectSaveOutcome::kAborted))) {
    errno = EIO;
    return false;
  }
  for (uint32_t index = 0; index < module::kVfsObjectSaveFingerprintBytes;
       ++index) {
    fingerprint[index] = result[index];
  }
  *outcome = static_cast<ObjectSaveOutcome>(
      result[module::kVfsObjectSaveFingerprintBytes]);
  return true;
}

bool FinishObjectTransaction(uint64_t token,
                             module::VfsObjectOperation operation) {
  if (token == 0 || g_current_transaction != token ||
      (operation != module::VfsObjectOperation::kCommit &&
       operation != module::VfsObjectOperation::kAbort)) {
    errno = EINVAL;
    return false;
  }
  uint32_t result_length = 0;
  const bool finished =
      VfsCall(operation, nullptr, 0, nullptr, 0, &result_length, token);
  if (!finished) return false;
  if (result_length != 0) {
    errno = EIO;
    return false;
  }
  g_current_transaction = 0;
  return true;
}

bool CommitObjectTransaction(uint64_t token) {
  return FinishObjectTransaction(token, module::VfsObjectOperation::kCommit);
}

bool AbortObjectTransaction(uint64_t token) {
  return FinishObjectTransaction(token, module::VfsObjectOperation::kAbort);
}

void InitializeFileDescriptors(uint32_t discovery_endpoint) {
  g_discovery_endpoint = discovery_endpoint;
}

int WriteObjectRangeAtRevision(int descriptor, const void* bytes,
                               uint32_t length, uint64_t offset,
                               uint64_t expected_revision) {
  if (length == 0 || length > module::kVfsObjectMaximumRangeBytes ||
      bytes == nullptr || expected_revision == 0) {
    errno = EINVAL;
    return -1;
  }
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  if ((entry->flags & O_ACCMODE) == O_RDONLY) {
    errno = EBADF;
    return -1;
  }
  const ssize_t written = WriteRangeAt(entry, bytes, length, offset,
                                       expected_revision);
  if (written < 0) return -1;
  if (static_cast<uint32_t>(written) != length) {
    errno = EIO;
    return -1;
  }
  return 0;
}

}  // namespace ooos::userspace

extern "C" int open(const char* path, int flags, ...) {
  using namespace ooos;
  using namespace ooos::userspace;
  if (path == nullptr) {
    errno = EINVAL;
    return -1;
  }
  const int access_mode = flags & O_ACCMODE;
  if (access_mode == O_ACCMODE ||
      ((flags & O_APPEND) != 0 && access_mode == O_RDONLY) ||
      ((flags & O_EXCL) != 0 && (flags & O_CREAT) == 0) ||
      ((flags & O_TRUNC) != 0 && access_mode == O_RDONLY)) {
    errno = EINVAL;
    return -1;
  }
  if ((flags & ~(O_ACCMODE | O_APPEND | O_CREAT | O_EXCL | O_TRUNC)) != 0) {
    errno = ENOSYS;
    return -1;
  }
  const int descriptor = FindFreeDescriptor();
  if (descriptor < 0) {
    errno = EMFILE;
    return -1;
  }

  uint32_t path_length = 0;
  while (path_length < kMaximumPathBytes && path[path_length] != '\0')
    ++path_length;
  if (path_length == 0) {
    errno = ENOENT;
    return -1;
  }
  if (path_length == kMaximumPathBytes) {
    errno = ENAMETOOLONG;
    return -1;
  }
  if (path[0] != '/') {
    errno = EINVAL;
    return -1;
  }
  if (path[path_length - 1] == '/') {
    errno = EISDIR;
    return -1;
  }

  uint32_t folder = 1;
  uint32_t cursor = 0;
  uint32_t final_component_offset = 0;
  uint32_t final_component_length = 0;
  while (cursor < path_length) {
    while (cursor < path_length && path[cursor] == '/') ++cursor;
    if (cursor == path_length) break;
    const uint32_t start = cursor;
    while (cursor < path_length && path[cursor] != '/') ++cursor;
    const uint32_t length = cursor - start;
    uint32_t after_separator = cursor;
    while (after_separator < path_length && path[after_separator] == '/')
      ++after_separator;
    if (length == 1 && path[start] == '.') {
      if (after_separator == path_length) {
        errno = EISDIR;
        return -1;
      }
      cursor = after_separator;
      continue;
    }
    if (length == 2 && path[start] == '.' && path[start + 1] == '.') {
      errno = EINVAL;
      return -1;
    }
    if (length > module::kVfsObjectMaximumComponentBytes) {
      errno = ENAMETOOLONG;
      return -1;
    }
    if (after_separator == path_length) {
      final_component_offset = start;
      final_component_length = length;
      break;
    }
    uint8_t kind = 0;
    uint64_t identity = 0;
    if (!LookupComponent(folder, path + start, length, &kind, &identity))
      return -1;
    if (kind != 1 || identity > UINT32_MAX) {
      errno = ENOTDIR;
      return -1;
    }
    folder = static_cast<uint32_t>(identity);
    cursor = after_separator;
  }
  if (final_component_length == 0) {
    errno = EISDIR;
    return -1;
  }

  uint8_t request_payload[5 + module::kVfsObjectMaximumComponentBytes]{};
  wire::Write32(request_payload, folder);
  request_payload[4] = static_cast<uint8_t>(final_component_length);
  for (uint32_t index = 0; index < final_component_length; ++index)
    request_payload[5 + index] =
        static_cast<uint8_t>(path[final_component_offset + index]);
  uint8_t kind = 0;
  uint64_t identity = 0;
  const bool exists = LookupComponent(folder, path + final_component_offset,
                                      final_component_length, &kind, &identity);
  if (!exists && errno != ENOENT) return -1;
  if ((flags & O_CREAT) != 0) {
    if (exists) {
      if ((flags & O_EXCL) != 0) {
        errno = EEXIST;
        return -1;
      }
      if (kind != static_cast<uint8_t>(module::VfsObjectTargetKind::kFile)) {
        errno = EISDIR;
        return -1;
      }
    } else if (errno == ENOENT) {
      uint8_t create_result[module::kVfsObjectLookupResultBytes]{};
      uint32_t create_result_length = 0;
      if (!VfsCall(module::VfsObjectOperation::kCreateFile, request_payload,
                   5 + final_component_length, create_result,
                   sizeof(create_result), &create_result_length)) {
        if (errno != EEXIST || (flags & O_EXCL) != 0) return -1;
      } else if (create_result_length != sizeof(create_result) ||
                 create_result[0] != static_cast<uint8_t>(
                                         module::VfsObjectTargetKind::kFile) ||
                 wire::Read64(create_result + 1) == 0) {
        errno = EIO;
        return -1;
      }
    } else {
      return -1;
    }
  } else {
    if (!exists) return -1;
    if (kind != static_cast<uint8_t>(module::VfsObjectTargetKind::kFile)) {
      errno = EISDIR;
      return -1;
    }
  }
  uint8_t result[module::kVfsObjectOpenResultBytes]{};
  uint32_t result_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kOpen, request_payload,
               5 + final_component_length, result, sizeof(result),
               &result_length)) {
    return -1;
  }
  if (result_length != sizeof(result) || wire::Read64(result) == 0) {
    errno = EIO;
    return -1;
  }
  g_descriptors[descriptor - kFirstDescriptor] =
      Descriptor{true, wire::Read64(result), wire::Read64(result + 8), 0,
                 wire::Read64(result + 16), 0, 0, flags};
  if ((flags & O_TRUNC) != 0 &&
      g_descriptors[descriptor - kFirstDescriptor].size != 0 &&
      !ResizeDescriptor(&g_descriptors[descriptor - kFirstDescriptor], 0)) {
    const int saved_errno = errno;
    (void)close(descriptor);
    errno = saved_errno;
    return -1;
  }
  return descriptor;
}

extern "C" int close(int descriptor) {
  using namespace ooos;
  using namespace ooos::userspace;
  if (descriptor >= 0 && descriptor < 3) {
    if (!g_standard_descriptor_open[descriptor]) {
      errno = EBADF;
      return -1;
    }
    g_standard_descriptor_open[descriptor] = false;
    return 0;
  }
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  uint8_t payload[8]{};
  wire::Write64(payload, entry->token);
  uint32_t reply_length = 0;
  const bool closed = VfsCall(module::VfsObjectOperation::kClose, payload,
                              sizeof(payload), nullptr, 0, &reply_length);
  *entry = Descriptor{};
  if (!closed) return -1;
  if (reply_length != 0) {
    errno = EIO;
    return -1;
  }
  return 0;
}

extern "C" int remove(const char* path) {
  return ooos::userspace::RemovePath(path, false, false);
}

extern "C" int unlink(const char* path) {
  return ooos::userspace::RemovePath(path, false, true);
}

extern "C" int rmdir(const char* path) {
  return ooos::userspace::RemovePath(path, true, false);
}

extern "C" int fstat(int descriptor, struct stat* information) {
  using namespace ooos::userspace;
  if (information == nullptr) {
    errno = EINVAL;
    return -1;
  }
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  if (!RefreshDescriptor(entry)) return -1;
  if (entry->size > static_cast<uint64_t>(INT64_MAX)) {
    errno = EOVERFLOW;
    return -1;
  }
  *information = {};
  information->st_dev = entry->mount_instance;
  information->st_ino = entry->identity;
  information->st_mode = S_IFREG;
  information->st_nlink = 1;
  information->st_size = static_cast<int64_t>(entry->size);
  information->st_revision = entry->revision;
  return 0;
}

extern "C" int stat(const char* path, struct stat* information) {
  if (information == nullptr) {
    errno = EINVAL;
    return -1;
  }
  const int descriptor = open(path, O_RDONLY);
  if (descriptor < 0) return -1;
  const int result = fstat(descriptor, information);
  const int saved_errno = errno;
  if (close(descriptor) != 0 && result == 0) return -1;
  if (result != 0) errno = saved_errno;
  return result;
}

extern "C" ssize_t pread(int descriptor, void* buffer, size_t count,
                          off_t offset) {
  using namespace ooos;
  using namespace ooos::userspace;
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  if (offset < 0 || (count != 0 && buffer == nullptr)) {
    errno = EINVAL;
    return -1;
  }
  if ((entry->flags & O_ACCMODE) == O_WRONLY) {
    errno = EBADF;
    return -1;
  }
  if (count == 0) return 0;
  if (!RefreshDescriptor(entry)) return -1;
  if (static_cast<uint64_t>(offset) >= entry->size) return 0;
  const uint32_t requested =
      count > kMaximumReadBytes
          ? kMaximumReadBytes
          : static_cast<uint32_t>(count);
  const uint64_t available = entry->size - static_cast<uint64_t>(offset);
  const uint32_t bounded_request =
      available < requested ? static_cast<uint32_t>(available) : requested;
  uint8_t payload[module::kVfsObjectReadRangeRequestBytes]{};
  wire::Write64(payload, entry->token);
  wire::Write64(payload + 8, static_cast<uint64_t>(offset));
  wire::Write32(payload + 16, bounded_request);
  uint32_t reply_length = 0;
  if (!VfsCall(module::VfsObjectOperation::kReadRange, payload,
               sizeof(payload), static_cast<uint8_t*>(buffer), bounded_request,
               &reply_length)) {
    return -1;
  }
  return static_cast<ssize_t>(reply_length);
}

extern "C" ssize_t pwrite(int descriptor, const void* buffer, size_t count,
                           off_t offset) {
  using namespace ooos;
  using namespace ooos::userspace;
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  if ((entry->flags & O_ACCMODE) == O_RDONLY) {
    errno = EBADF;
    return -1;
  }
  if (offset < 0 || (count != 0 && buffer == nullptr)) {
    errno = EINVAL;
    return -1;
  }
  if (count == 0) return 0;
  if (!RefreshDescriptor(entry)) return -1;
  return WriteRangeAt(entry, buffer, count, static_cast<uint64_t>(offset),
                      entry->revision);
}

extern "C" ssize_t write(int descriptor, const void* buffer, size_t count) {
  using namespace ooos;
  using namespace ooos::userspace;
  if (descriptor == 1 || descriptor == 2) {
    if (!g_standard_descriptor_open[descriptor]) {
      errno = EBADF;
      return -1;
    }
    return static_cast<ssize_t>(TerminalWrite(buffer, count));
  }
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  if ((entry->flags & O_ACCMODE) == O_RDONLY) {
    errno = EBADF;
    return -1;
  }
  if (count != 0 && buffer == nullptr) {
    errno = EINVAL;
    return -1;
  }
  if (count == 0) return 0;
  if (!RefreshDescriptor(entry)) return -1;
  const uint64_t write_offset =
      (entry->flags & O_APPEND) != 0 ? entry->size : entry->offset;
  if (write_offset > static_cast<uint64_t>(LONG_MAX)) {
    errno = EOVERFLOW;
    return -1;
  }
  const ssize_t result = WriteRangeAt(entry, buffer, count, write_offset,
                                      entry->revision);
  if (result > 0) entry->offset = write_offset + static_cast<uint64_t>(result);
  return result;
}

extern "C" ssize_t read(int descriptor, void* buffer, size_t count) {
  using namespace ooos;
  using namespace ooos::userspace;
  if (descriptor == 0) {
    if (!g_standard_descriptor_open[0]) {
      errno = EBADF;
      return -1;
    }
    if (count == 0) return 0;
    if (buffer == nullptr) {
      errno = EINVAL;
      return -1;
    }
    return static_cast<ssize_t>(TerminalRead(buffer, count));
  }
  if (descriptor == 1 || descriptor == 2) {
    errno = EBADF;
    return -1;
  }
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  if (entry->offset > static_cast<uint64_t>(LONG_MAX)) {
    errno = EOVERFLOW;
    return -1;
  }
  const ssize_t result = pread(descriptor, buffer, count,
                               static_cast<off_t>(entry->offset));
  if (result > 0) entry->offset += static_cast<uint64_t>(result);
  return result;
}

extern "C" off_t lseek(int descriptor, off_t offset, int whence) {
  using namespace ooos;
  using namespace ooos::userspace;
  Descriptor* entry = FindDescriptor(descriptor);
  if (entry == nullptr) {
    errno = EBADF;
    return -1;
  }
  uint64_t base = 0;
  if (whence == SEEK_CUR) {
    base = entry->offset;
  } else if (whence == SEEK_END) {
    base = entry->size;
  } else if (whence != SEEK_SET) {
    errno = EINVAL;
    return -1;
  }
  if (base > static_cast<uint64_t>(LONG_MAX)) {
    errno = EOVERFLOW;
    return -1;
  }
  const int64_t signed_base = static_cast<int64_t>(base);
  if ((offset > 0 && signed_base > INT64_MAX - offset) ||
      (offset < 0 && offset < -signed_base)) {
    errno = EOVERFLOW;
    return -1;
  }
  const int64_t result = signed_base + offset;
  if (result < 0) {
    errno = EINVAL;
    return -1;
  }
  entry->offset = static_cast<uint64_t>(result);
  return static_cast<off_t>(result);
}
