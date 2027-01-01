#include <stddef.h>
#include <stdint.h>

#include "core/allocator.h"
#include "ooos/request_fingerprint.h"
#include "ooos/discovery_protocol.h"
#include "ooos/filesystem_protocol.h"
#include "ooos/filesystem_v2_protocol.h"
#include "ooos/folder_protocol.h"
#include "ooos/mount_table.h"
#include "ooos/kernel_event_protocol.h"
#include "ooos/object.h"
#include "ooos/permissions.h"
#include "ooos/serialization.h"
#include "ooos/user_database.h"
#include "ooos/vfs_authorization.h"
#include "ooos/vfs_file_protocol.h"
#include "ooos/vfs_object_dispatcher.h"
#include "ooos/vfs_object_operations.h"
#include "ooos/vfs_object_protocol.h"
#include "ooos/vfs_namespace.h"
#include "ooos/vfs_credentials.h"
#include "ooos/wire.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceive = 3;
constexpr uint64_t kClose = 6;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandle = 9;
constexpr uint64_t kReceiveWithSender = 10;
constexpr uint64_t kOpenSendHandleWithOwner = 11;
constexpr uint64_t kHeapExpand = 18;
constexpr uint64_t kConfigurationAllocatorArenaBytes = ooos::core::kMiB;
constexpr uint64_t kYield = 1;
constexpr uint64_t kPoll = 4;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint32_t kStartupInfoVersion = 2;
constexpr uint32_t kMaximumOpenTokens = 32;
constexpr uint32_t kMaximumTransactions = 16;
constexpr uint32_t kMaximumTransactionObjects = 64;
constexpr uint32_t kMaximumFilesystemHandles = 16;
constexpr uint32_t kMaximumFilesystemBindings = 16;
constexpr uint32_t kMaximumBlockServiceBindings = 16;
constexpr uint32_t kMaximumFileIdentities = 256;
constexpr uint32_t kMaximumV2FolderIdentities = 512;
constexpr uint32_t kMaximumConfigurationFileBytes = 64 * 1024;
constexpr char kConfigurationDirectoryName[] = "configuration";
constexpr char kPermissionConfigurationName[] = "permissions.oov";
constexpr char kUserConfigurationName[] = "users.oov";
constexpr char kObjectPermissionsField[] = "oo.permissions";
constexpr char kObjectOwnerField[] = "oo.owner";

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
  ooos::FolderTree staged_folders;
  ooos::MountTable mounts;
};

constexpr uint32_t kMaximumListCursors = 16;

struct ListCursorState {
  bool occupied;
  uint64_t token;
  uint64_t owner;
  ooos::FolderId folder;
  bool mounted;
  ooos::ServiceId service;
  uint32_t mount_instance;
  uint64_t filesystem_cursor;
  uint32_t child_index;
};

struct OpenTokenState {
  bool occupied;
  uint64_t token;
  uint64_t owner;
  ooos::FolderId parent_folder;
  ooos::FolderId mount_folder;
  ooos::ServiceId service;
  uint32_t mount_instance;
  uint64_t object;
  uint64_t size;
  uint64_t revision;
};

struct TransactionState {
  bool occupied;
  uint64_t token;
  uint64_t owner;
  ooos::FolderId mount_folder;
  ooos::ServiceId service;
  uint32_t mount_instance;
  uint64_t driver_transaction_id;
  uint8_t save_id[ooos::module::kVfsObjectSaveIdBytes];
  uint8_t fingerprint[16];
};

struct TransactionObjectState {
  bool occupied;
  uint64_t transaction_token;
  uint64_t owner;
  ooos::FolderId parent_folder;
  ooos::ServiceId service;
  uint32_t mount_instance;
  uint64_t object;
  uint64_t identity;
  uint64_t size;
  uint64_t revision;
  uint8_t name_length;
  char name[ooos::module::kVfsObjectMaximumComponentBytes];
};

struct FileIdentityState {
  bool occupied;
  uint64_t identity;
  ooos::FolderId mount_folder;
  ooos::ServiceId service;
  uint32_t mount_instance;
  uint64_t object;
  uint64_t size;
};

struct V2FolderIdentityState {
  bool occupied;
  ooos::ServiceId service;
  uint32_t mount_instance;
  ooos::FolderId folder;
  uint64_t object;
};

struct FilesystemHandleState {
  bool occupied;
  ooos::ServiceId service;
  uint32_t send_handle;
  uint64_t owner;
};

struct TrustedFilesystemBindingState {
  bool occupied;
  uint32_t endpoint;
  uint64_t owner;
  uint16_t protocol_version;
  uint64_t binding_id;
};

struct TrustedBlockServiceBindingState {
  bool occupied;
  uint32_t endpoint;
  uint64_t owner;
  uint16_t protocol_version;
  uint64_t device_identity;
  uint64_t binding_id;
};

VfsState g_vfs;
ListCursorState g_list_cursors[kMaximumListCursors];
OpenTokenState g_open_tokens[kMaximumOpenTokens];
TransactionState g_transactions[kMaximumTransactions];
TransactionObjectState g_transaction_objects[kMaximumTransactionObjects];
FileIdentityState g_file_identities[kMaximumFileIdentities];
V2FolderIdentityState g_v2_folder_identities[kMaximumV2FolderIdentities];
FilesystemHandleState g_filesystem_handles[kMaximumFilesystemHandles];
TrustedFilesystemBindingState g_filesystem_bindings[kMaximumFilesystemBindings];
TrustedBlockServiceBindingState
    g_block_service_bindings[kMaximumBlockServiceBindings];
ooos::module::VfsCredentialTable g_process_credentials;
uint32_t g_filesystem_reply_receive = kInvalidHandle;
uint32_t g_filesystem_reply_endpoint = 0;
uint64_t g_next_list_token = 1;
uint64_t g_next_open_token = 1;
uint64_t g_next_transaction_token = 1;
uint64_t g_next_file_identity = 1;
uint32_t g_next_internal_request_id = 0x80000000u;
ooos::ServiceId g_boot_erofs_service = 0;
uint32_t g_boot_erofs_instance = 0;
ooos::PermissionPolicy g_permission_policy{};
ooos::ValueDocument g_permission_document{};
bool g_permission_policy_loaded = false;
ooos::ValueDocument g_user_database_document{};
bool g_user_database_loaded = false;
ooos::core::Allocator g_configuration_allocator{};
uint8_t g_request_buffer[ooos::module::kVfsObjectMaximumMessageBytes];
uint8_t g_reply_buffer[ooos::module::kVfsObjectMaximumMessageBytes];
uint8_t g_object_reply_payload[
    ooos::module::kVfsObjectMaximumMessageBytes -
    ooos::module::kVfsObjectReplyHeaderBytes];
uint8_t g_range_reply_payload[ooos::module::kVfsObjectMaximumRangeBytes];
uint8_t g_filesystem_v2_request[
    ooos::module::kFilesystemV2MaximumMessageBytes];
uint8_t g_filesystem_v2_response[
    ooos::module::kFilesystemV2MaximumMessageBytes];

ooos::ServiceStatus FindMount(ooos::FolderId folder,
                              ooos::MountInfo* mount);
const TrustedFilesystemBindingState* FindAnyFilesystemBinding(
    uint32_t endpoint);
const TrustedBlockServiceBindingState* FindBlockServiceBinding(
    uint32_t endpoint);
bool FilesystemV2Call(
    ooos::ServiceId service_endpoint,
    const ooos::module::FilesystemV2Request& request,
    ooos::module::FilesystemV2Reply* reply);
uint32_t NextInternalRequestId();
void* AllocatePolicyDocument(void* context, uint64_t size,
                             uint64_t alignment);
void ReleasePolicyDocument(void* context, void* memory, uint64_t size,
                           uint64_t alignment);

int FindOpenToken(uint64_t token) {
  for (uint32_t index = 0; index < kMaximumOpenTokens; ++index) {
    if (g_open_tokens[index].occupied && g_open_tokens[index].token == token)
      return static_cast<int>(index);
  }
  return -1;
}

int FindFreeOpenToken() {
  for (uint32_t index = 0; index < kMaximumOpenTokens; ++index) {
    if (!g_open_tokens[index].occupied) return static_cast<int>(index);
  }
  return -1;
}

int FindTransaction(uint64_t token) {
  if (token == 0) return -1;
  for (uint32_t index = 0; index < kMaximumTransactions; ++index) {
    if (g_transactions[index].occupied &&
        g_transactions[index].token == token) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

int FindFreeTransaction() {
  for (uint32_t index = 0; index < kMaximumTransactions; ++index) {
    if (!g_transactions[index].occupied) return static_cast<int>(index);
  }
  return -1;
}

int FindTransactionObject(uint64_t transaction_token, uint64_t owner,
                          ooos::FolderId parent, const char* name,
                          uint8_t name_length) {
  for (uint32_t index = 0; index < kMaximumTransactionObjects; ++index) {
    const TransactionObjectState& object = g_transaction_objects[index];
    if (!object.occupied || object.transaction_token != transaction_token ||
        object.owner != owner || object.parent_folder != parent ||
        object.name_length != name_length) {
      continue;
    }
    bool equal = true;
    for (uint32_t byte = 0; byte < name_length; ++byte)
      equal &= object.name[byte] == name[byte];
    if (equal) return static_cast<int>(index);
  }
  return -1;
}

int FindFreeTransactionObject() {
  for (uint32_t index = 0; index < kMaximumTransactionObjects; ++index) {
    if (!g_transaction_objects[index].occupied) return static_cast<int>(index);
  }
  return -1;
}

void ClearTransactionObjects(uint64_t transaction_token) {
  for (TransactionObjectState& object : g_transaction_objects) {
    if (object.occupied && object.transaction_token == transaction_token)
      object = TransactionObjectState{};
  }
}

bool HasTransactionForMount(ooos::ServiceId service,
                            uint32_t mount_instance);

ooos::module::VfsObjectStatus ResolveDriverTransaction(
    uint64_t sender, uint64_t client_token, ooos::ServiceId service,
    uint32_t mount_instance, uint64_t* driver_token) {
  if (driver_token == nullptr || service == 0 || mount_instance == 0)
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  *driver_token = 0;
  if (client_token == 0) {
    return HasTransactionForMount(service, mount_instance)
               ? ooos::module::VfsObjectStatus::kConflict
               : ooos::module::VfsObjectStatus::kOk;
  }
  const int slot = FindTransaction(client_token);
  if (slot < 0 || g_transactions[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  const TransactionState& transaction = g_transactions[slot];
  if (transaction.service != service ||
      transaction.mount_instance != mount_instance) {
    return ooos::module::VfsObjectStatus::kInvalidMount;
  }
  *driver_token = transaction.driver_transaction_id;
  return ooos::module::VfsObjectStatus::kOk;
}

void InvalidateMountFileTokens(ooos::ServiceId service,
                               uint32_t mount_instance) {
  for (OpenTokenState& token : g_open_tokens) {
    if (token.occupied && token.service == service &&
        token.mount_instance == mount_instance) {
      token = OpenTokenState{};
    }
  }
  for (FileIdentityState& identity : g_file_identities) {
    if (identity.occupied && identity.service == service &&
        identity.mount_instance == mount_instance) {
      identity = FileIdentityState{};
    }
  }
}

bool HasTransactionForMount(ooos::ServiceId service,
                            uint32_t mount_instance) {
  for (const TransactionState& transaction : g_transactions) {
    if (transaction.occupied && transaction.service == service &&
        transaction.mount_instance == mount_instance) {
      return true;
    }
  }
  return false;
}

bool IsTransactionalMutation(ooos::module::VfsObjectOperation operation) {
  using ooos::module::VfsObjectOperation;
  return operation == VfsObjectOperation::kCreateFile ||
         operation == VfsObjectOperation::kSet ||
         operation == VfsObjectOperation::kSetPermissions ||
         operation == VfsObjectOperation::kPatch ||
         operation == VfsObjectOperation::kWriteRange ||
         operation == VfsObjectOperation::kResize ||
         operation == VfsObjectOperation::kMove ||
         operation == VfsObjectOperation::kRemove;
}

void AddTransactionalRequestFingerprint(
    TransactionState& transaction,
    const ooos::module::VfsObjectRequest& request) {
  ooos::RequestFingerprint fingerprint{
      ooos::wire::Read64(transaction.fingerprint),
      ooos::wire::Read64(transaction.fingerprint + sizeof(uint64_t))};
  const uint8_t operation = static_cast<uint8_t>(request.operation);
  fingerprint = ooos::ExtendRequestFingerprint(fingerprint, &operation, 1);
  uint8_t length_bytes[sizeof(uint32_t)];
  ooos::wire::Write32(length_bytes, request.payload_length);
  fingerprint = ooos::ExtendRequestFingerprint(
      fingerprint, length_bytes, sizeof(length_bytes));
  fingerprint = ooos::ExtendRequestFingerprint(
      fingerprint, request.payload, request.payload_length);
  ooos::wire::Write64(transaction.fingerprint, fingerprint.first);
  ooos::wire::Write64(transaction.fingerprint + sizeof(uint64_t),
                      fingerprint.second);
}

ooos::module::VfsObjectStatus GetFileIdentity(
    const ooos::MountInfo& mount, uint64_t object, uint64_t size,
    uint64_t* identity) {
  if (identity == nullptr || object == 0)
    return ooos::module::VfsObjectStatus::kIoError;
  int free_slot = -1;
  for (uint32_t index = 0; index < kMaximumFileIdentities; ++index) {
    FileIdentityState& entry = g_file_identities[index];
    if (!entry.occupied) {
      if (free_slot < 0) free_slot = static_cast<int>(index);
      continue;
    }
    if (entry.mount_folder == mount.folder &&
        entry.service == mount.filesystem_service &&
        entry.mount_instance == mount.instance_id && entry.object == object) {
      entry.size = size;
      *identity = entry.identity;
      return ooos::module::VfsObjectStatus::kOk;
    }
  }
  if (free_slot < 0 || g_next_file_identity == 0)
    return ooos::module::VfsObjectStatus::kTableFull;
  FileIdentityState& entry = g_file_identities[free_slot];
  entry = FileIdentityState{true, g_next_file_identity++, mount.folder,
                            mount.filesystem_service, mount.instance_id,
                            object, size};
  *identity = entry.identity;
  return ooos::module::VfsObjectStatus::kOk;
}

bool HasFreeFileIdentitySlot() {
  if (g_next_file_identity == 0) return false;
  for (const FileIdentityState& entry : g_file_identities)
    if (!entry.occupied) return true;
  return false;
}

bool SetV2FolderIdentity(const ooos::MountInfo& mount,
                         ooos::FolderId folder, uint64_t object) {
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2 ||
      mount.instance_id == 0 || folder == 0 || object == 0) {
    return false;
  }
  int free_slot = -1;
  for (uint32_t index = 0; index < kMaximumV2FolderIdentities; ++index) {
    V2FolderIdentityState& entry = g_v2_folder_identities[index];
    if (!entry.occupied) {
      if (free_slot < 0) free_slot = static_cast<int>(index);
      continue;
    }
    if (entry.service == mount.filesystem_service &&
        entry.mount_instance == mount.instance_id && entry.folder == folder) {
      entry.object = object;
      return true;
    }
  }
  if (free_slot < 0) return false;
  g_v2_folder_identities[free_slot] =
      V2FolderIdentityState{true, mount.filesystem_service, mount.instance_id,
                            folder, object};
  return true;
}

bool GetV2FolderObject(const ooos::MountInfo& mount, ooos::FolderId folder,
                       uint64_t* object) {
  if (object == nullptr ||
      mount.protocol_version != ooos::kFilesystemProtocolVersion2) {
    return false;
  }
  for (const V2FolderIdentityState& entry : g_v2_folder_identities) {
    if (entry.occupied && entry.service == mount.filesystem_service &&
        entry.mount_instance == mount.instance_id && entry.folder == folder) {
      *object = entry.object;
      return true;
    }
  }
  return false;
}

bool HasFreeV2FolderIdentitySlot() {
  for (const V2FolderIdentityState& entry : g_v2_folder_identities)
    if (!entry.occupied) return true;
  return false;
}

void ClearV2FolderIdentities(uint32_t mount_instance) {
  for (V2FolderIdentityState& entry : g_v2_folder_identities) {
    if (entry.occupied && entry.mount_instance == mount_instance)
      entry = V2FolderIdentityState{};
  }
}

void ClearV2FolderIdentitiesForService(ooos::ServiceId service) {
  for (V2FolderIdentityState& entry : g_v2_folder_identities) {
    if (entry.occupied && entry.service == service)
      entry = V2FolderIdentityState{};
  }
}

bool CurrentTokenMount(const OpenTokenState& token, ooos::MountInfo* mount) {
  if (mount == nullptr ||
      FindMount(token.parent_folder, mount) != ooos::ServiceStatus::kOk) {
    return false;
  }
  return mount->folder == token.mount_folder &&
         mount->filesystem_service == token.service &&
         mount->instance_id == token.mount_instance;
}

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

ooos::ServiceStatus FindMount(ooos::FolderId folder,
                              ooos::MountInfo* mount) {
  if (mount == nullptr || !g_vfs.folders.IsValid(folder))
    return ooos::ServiceStatus::kInvalidMount;
  ooos::FolderId current = folder;
  while (true) {
    const ooos::ServiceStatus status =
        g_vfs.mounts.GetMountInfo(current, mount);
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

bool FilesystemCall(ooos::ServiceId service_endpoint,
                    const ooos::module::FilesystemRequest& request,
                    ooos::module::FilesystemReply* reply);
bool LoadPermissionPolicyFromMount(ooos::ServiceId service_endpoint,
                                   uint32_t mount_instance);
bool LoadUserDatabaseFromMount(ooos::ServiceId service_endpoint,
                               uint32_t mount_instance);
bool SeedWritableConfigurationMount(ooos::ServiceId service_endpoint,
                                    uint32_t mount_instance);
bool ReadConfigurationFileFromMount(ooos::ServiceId service_endpoint,
                                    uint32_t mount_instance,
                                    const char* name, uint32_t name_length,
                                    uint8_t** output_bytes,
                                    uint32_t* output_length);
bool PopulateDirectory(ooos::ServiceId service, uint32_t mount_instance,
                       ooos::FolderTree* folders, ooos::FolderId folder,
                       const char* path,
                       uint32_t path_length, uint32_t depth);

ooos::module::VfsObjectStatus MapFolderStatus(ooos::ServiceStatus status) {
  switch (status) {
    case ooos::ServiceStatus::kOk:
      return ooos::module::VfsObjectStatus::kOk;
    case ooos::ServiceStatus::kInvalidName:
      return ooos::module::VfsObjectStatus::kInvalidRequest;
    case ooos::ServiceStatus::kNotFound:
      return ooos::module::VfsObjectStatus::kNotFound;
    case ooos::ServiceStatus::kAlreadyRegistered:
      return ooos::module::VfsObjectStatus::kAlreadyExists;
    case ooos::ServiceStatus::kTableFull:
      return ooos::module::VfsObjectStatus::kTableFull;
    case ooos::ServiceStatus::kPermissionDenied:
      return ooos::module::VfsObjectStatus::kPermissionDenied;
    case ooos::ServiceStatus::kAlreadyMounted:
      return ooos::module::VfsObjectStatus::kConflict;
    case ooos::ServiceStatus::kInvalidMount:
      return ooos::module::VfsObjectStatus::kInvalidMount;
    case ooos::ServiceStatus::kDirectoryNotEmpty:
      return ooos::module::VfsObjectStatus::kDirectoryNotEmpty;
  }
  return ooos::module::VfsObjectStatus::kIoError;
}

ooos::module::VfsObjectStatus MapFilesystemStatus(
    ooos::module::FilesystemStatus status) {
  switch (status) {
    case ooos::module::FilesystemStatus::kOk:
      return ooos::module::VfsObjectStatus::kOk;
    case ooos::module::FilesystemStatus::kEnd:
    case ooos::module::FilesystemStatus::kNotFound:
      return ooos::module::VfsObjectStatus::kNotFound;
    case ooos::module::FilesystemStatus::kInvalidRequest:
      return ooos::module::VfsObjectStatus::kInvalidRequest;
    case ooos::module::FilesystemStatus::kAlreadyExists:
      return ooos::module::VfsObjectStatus::kAlreadyExists;
    case ooos::module::FilesystemStatus::kReadOnly:
      return ooos::module::VfsObjectStatus::kReadOnly;
    case ooos::module::FilesystemStatus::kNoSpace:
      return ooos::module::VfsObjectStatus::kNoSpace;
    case ooos::module::FilesystemStatus::kIoError:
      return ooos::module::VfsObjectStatus::kIoError;
    case ooos::module::FilesystemStatus::kPermissionDenied:
      return ooos::module::VfsObjectStatus::kPermissionDenied;
  }
  return ooos::module::VfsObjectStatus::kIoError;
}

ooos::module::VfsObjectStatus MapFilesystemV2Status(
    ooos::module::FilesystemV2Status status) {
  using DriverStatus = ooos::module::FilesystemV2Status;
  using VfsStatus = ooos::module::VfsObjectStatus;
  switch (status) {
    case DriverStatus::kOk: return VfsStatus::kOk;
    case DriverStatus::kEnd:
    case DriverStatus::kNotFound: return VfsStatus::kNotFound;
    case DriverStatus::kInvalidRequest: return VfsStatus::kInvalidRequest;
    case DriverStatus::kAlreadyExists: return VfsStatus::kAlreadyExists;
    case DriverStatus::kReadOnly: return VfsStatus::kReadOnly;
    case DriverStatus::kNoSpace: return VfsStatus::kNoSpace;
    case DriverStatus::kConflict: return VfsStatus::kConflict;
    case DriverStatus::kUnsupported: return VfsStatus::kUnsupported;
    case DriverStatus::kIoError: return VfsStatus::kIoError;
    case DriverStatus::kPermissionDenied:
      return VfsStatus::kPermissionDenied;
    case DriverStatus::kTransactionTooLarge:
      return VfsStatus::kTransactionTooLarge;
    case DriverStatus::kOutcomeUnknown: return VfsStatus::kOutcomeUnknown;
    case DriverStatus::kInvalidMount: return VfsStatus::kInvalidMount;
    case DriverStatus::kTableFull: return VfsStatus::kTableFull;
    case DriverStatus::kDirectoryNotEmpty:
      return VfsStatus::kDirectoryNotEmpty;
  }
  return VfsStatus::kIoError;
}

bool HasEffectiveVfsPermission(uint64_t sender,
                               ooos::PermissionKind permission) {
  if (!g_permission_policy_loaded ||
      (permission != ooos::PermissionKind::kRead &&
       permission != ooos::PermissionKind::kWrite &&
       permission != ooos::PermissionKind::kExecute)) {
    return false;
  }
  const auto* credentials = g_process_credentials.Find(sender);
  if (credentials == nullptr) return false;
  const ooos::PermissionTokenId implicit_grant =
      g_permission_policy.order.Weakest();
  const ooos::PermissionTokenId* grant = &implicit_grant;
  return ooos::HasEffectivePermission(
      g_permission_policy.order, credentials->user_tokens,
      credentials->user_token_count, credentials->process_tokens,
      credentials->process_token_count, grant, 1);
}

bool HasEffectiveVfsPermissions(uint64_t sender, uint8_t required) {
  if (!ooos::module::IsValidVfsPermissionMask(required)) return false;
  return ((required & ooos::module::kVfsNeedsRead) == 0 ||
          HasEffectiveVfsPermission(sender, ooos::PermissionKind::kRead)) &&
         ((required & ooos::module::kVfsNeedsWrite) == 0 ||
          HasEffectiveVfsPermission(sender, ooos::PermissionKind::kWrite)) &&
         ((required & ooos::module::kVfsNeedsExecute) == 0 ||
          HasEffectiveVfsPermission(sender, ooos::PermissionKind::kExecute));
}

bool HasEffectiveObjectPermission(uint64_t sender,
                                  const ooos::MountInfo& mount,
                                  uint64_t object_id, uint8_t required,
                                  uint64_t driver_transaction_id = 0) {
  if (!ooos::module::IsValidVfsPermissionMask(required) ||
      !HasEffectiveVfsPermissions(sender, required)) {
    return false;
  }
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2 ||
      object_id == 0) {
    return true;
  }
  const auto* credentials = g_process_credentials.Find(sender);
  if (credentials == nullptr) return false;

  uint8_t field_payload[sizeof(uint16_t) + sizeof(kObjectPermissionsField) - 1]{};
  uint16_t field_payload_length = 0;
  if (ooos::module::EncodeFilesystemV2GetPayload(
          reinterpret_cast<const uint8_t*>(kObjectPermissionsField),
          sizeof(kObjectPermissionsField) - 1, field_payload,
          sizeof(field_payload), &field_payload_length) !=
      ooos::module::FilesystemV2CodecStatus::kOk) {
    return false;
  }
  const uint32_t request_id = NextInternalRequestId();
  if (request_id == 0) return false;
  ooos::module::FilesystemV2Request get{};
  get.request_id = request_id;
  get.operation = ooos::module::FilesystemV2Operation::kGet;
  get.mount_instance = mount.instance_id;
  get.object_id = object_id;
  get.transaction_id = driver_transaction_id;
  get.payload = field_payload;
  get.payload_length = field_payload_length;
  ooos::module::FilesystemV2Reply result{};
  if (!FilesystemV2Call(mount.filesystem_service, get, &result)) return false;

  const ooos::Value* encoded_policy = nullptr;
  ooos::ValueDocument document{};
  const ooos::ValueAllocator allocator{nullptr, AllocatePolicyDocument,
                                       ReleasePolicyDocument};
  if (result.status == ooos::module::FilesystemV2Status::kOk) {
    const ooos::SerializationLimits limits{8, 512};
    if (result.object_id != object_id || result.revision == 0 ||
        result.payload == nullptr || result.payload_length == 0) {
      return false;
    }
    if (ooos::DeserializeValue(result.payload, result.payload_length,
                               allocator, &document, limits) !=
        ooos::SerializationStatus::kOk) {
      ooos::ReleaseValueDocument(allocator, &document);
      return false;
    }
    encoded_policy = &document.root;
  } else if (result.status != ooos::module::FilesystemV2Status::kNotFound) {
    return false;
  }

  ooos::ObjectPermissionPolicy policy{};
  const bool decoded = ooos::DecodeObjectPermissionPolicy(
      g_permission_policy.order, encoded_policy, &policy);
  if (encoded_policy != nullptr)
    ooos::ReleaseValueDocument(allocator, &document);
  if (!decoded) return false;

  auto check = [&](uint8_t bit, const ooos::PermissionTokenSet& grant) {
    return (required & bit) == 0 ||
           ooos::HasEffectivePermission(
               g_permission_policy.order, credentials->user_tokens,
               credentials->user_token_count, credentials->process_tokens,
               credentials->process_token_count, grant.tokens, grant.count);
  };
  return check(ooos::module::kVfsNeedsRead, policy.read) &&
         check(ooos::module::kVfsNeedsWrite, policy.write) &&
         check(ooos::module::kVfsNeedsExecute, policy.execute);
}

bool GetObjectOwner(const ooos::MountInfo& mount, uint64_t object_id,
                    uint64_t* owner_user_id) {
  if (owner_user_id == nullptr || object_id == 0 ||
      mount.protocol_version != ooos::kFilesystemProtocolVersion2) {
    return false;
  }
  uint8_t payload[sizeof(uint16_t) + sizeof(kObjectOwnerField) - 1]{};
  uint16_t payload_length = 0;
  if (ooos::module::EncodeFilesystemV2GetPayload(
          reinterpret_cast<const uint8_t*>(kObjectOwnerField),
          sizeof(kObjectOwnerField) - 1, payload, sizeof(payload),
          &payload_length) != ooos::module::FilesystemV2CodecStatus::kOk) {
    return false;
  }
  ooos::module::FilesystemV2Request get{};
  get.request_id = NextInternalRequestId();
  get.operation = ooos::module::FilesystemV2Operation::kGet;
  get.mount_instance = mount.instance_id;
  get.object_id = object_id;
  get.payload = payload;
  get.payload_length = payload_length;
  ooos::module::FilesystemV2Reply result{};
  if (get.request_id == 0 ||
      !FilesystemV2Call(mount.filesystem_service, get, &result)) {
    return false;
  }
  if (result.status == ooos::module::FilesystemV2Status::kNotFound) {
    *owner_user_id = ooos::kRootUserId;
    return true;
  }
  if (result.status != ooos::module::FilesystemV2Status::kOk ||
      result.object_id != object_id || result.revision == 0 ||
      result.payload == nullptr || result.payload_length == 0) {
    return false;
  }
  const ooos::ValueAllocator allocator{nullptr, AllocatePolicyDocument,
                                       ReleasePolicyDocument};
  ooos::ValueDocument document{};
  if (ooos::DeserializeValue(result.payload, result.payload_length, allocator,
                             &document) != ooos::SerializationStatus::kOk) {
    ooos::ReleaseValueDocument(allocator, &document);
    return false;
  }
  const bool valid = document.root.type == ooos::ValueType::kBytes &&
                     document.root.length == sizeof(uint64_t) &&
                     document.root.bytes != nullptr;
  uint64_t owner = 0;
  if (valid) owner = ooos::wire::Read64(document.root.bytes);
  ooos::ReleaseValueDocument(allocator, &document);
  if (!valid || owner == 0) return false;
  *owner_user_id = owner;
  return true;
}

bool IsPermissionAdministrator(uint64_t sender,
                               const ooos::MountInfo& mount,
                               uint64_t object_id) {
  const auto* credentials = g_process_credentials.Find(sender);
  if (credentials == nullptr) return false;
  uint64_t owner_user_id = 0;
  if (!GetObjectOwner(mount, object_id, &owner_user_id)) return false;
  const ooos::PermissionTokenId strongest =
      g_permission_policy.order.Strongest();
  const bool is_superuser = ooos::HasEffectivePermission(
      g_permission_policy.order, credentials->user_tokens,
      credentials->user_token_count, credentials->process_tokens,
      credentials->process_token_count, &strongest, 1);
  return ooos::CanManageObjectPermissions(credentials->user_id,
                                          owner_user_id, is_superuser);
}

bool HasEffectiveFolderPermission(uint64_t sender, ooos::FolderId folder,
                                  uint8_t required,
                                  uint64_t driver_transaction_id = 0) {
  if (!g_vfs.folders.IsValid(folder) ||
      !ooos::module::IsValidVfsPermissionMask(required)) {
    return false;
  }
  ooos::FolderId current = folder;
  for (uint32_t depth = 0; depth < ooos::FolderTree::kMaximumFolders;
       ++depth) {
    const uint8_t current_required =
        depth == 0 ? required : ooos::module::kVfsNeedsExecute;
    ooos::MountInfo mount{};
    const ooos::ServiceStatus route = FindMount(current, &mount);
    if (route == ooos::ServiceStatus::kNotFound) {
      if (!HasEffectiveVfsPermissions(sender, current_required)) return false;
    } else if (route != ooos::ServiceStatus::kOk) {
      return false;
    } else if (mount.protocol_version ==
               ooos::kFilesystemProtocolVersion2) {
      uint64_t object_id = 0;
      if (!GetV2FolderObject(mount, current, &object_id) ||
          !HasEffectiveObjectPermission(sender, mount, object_id,
                                        current_required,
                                        driver_transaction_id)) {
        return false;
      }
    } else if (!HasEffectiveVfsPermissions(sender, current_required)) {
      return false;
    }

    if (current == g_vfs.folders.Root()) return true;
    ooos::FolderId parent = 0;
    if (g_vfs.folders.Parent(current, &parent) != ooos::ServiceStatus::kOk ||
        parent == 0 || parent == current) {
      return false;
    }
    current = parent;
  }
  return false;
}

uint8_t RequiredFolderPermissions(ooos::FolderRequest request) {
  switch (request) {
    case ooos::FolderRequest::kCreate:
      return ooos::module::kVfsNeedsWrite | ooos::module::kVfsNeedsExecute;
    case ooos::FolderRequest::kLookup:
    case ooos::FolderRequest::kLookupPath:
      return ooos::module::kVfsNeedsExecute;
    case ooos::FolderRequest::kMount:
      return ooos::module::kVfsNeedsWrite | ooos::module::kVfsNeedsExecute;
  }
  return ooos::module::kVfsNeedsRead | ooos::module::kVfsNeedsWrite |
         ooos::module::kVfsNeedsExecute;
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
  const bool policy_independent_namespace_request =
      request.request == ooos::FolderRequest::kCreate ||
      request.request == ooos::FolderRequest::kLookup ||
      request.request == ooos::FolderRequest::kMount ||
      request.request == ooos::FolderRequest::kLookupPath;
  if (g_process_credentials.Find(sender) == nullptr ||
      ((!g_permission_policy_loaded || !g_user_database_loaded) &&
       !policy_independent_namespace_request) ||
      (g_permission_policy_loaded &&
       !HasEffectiveVfsPermissions(
           sender, RequiredFolderPermissions(request.request)))) {
    reply.status = ooos::ServiceStatus::kPermissionDenied;
  } else {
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
      if (!g_vfs.folders.IsValid(request.folder)) {
        reply.status = ooos::ServiceStatus::kInvalidMount;
        break;
      }
      {
        const TrustedFilesystemBindingState* binding =
            FindAnyFilesystemBinding(request.service);
        if (binding == nullptr) {
          reply.status = ooos::ServiceStatus::kInvalidMount;
          break;
        }
        const TrustedBlockServiceBindingState* block_binding = nullptr;
        if (binding->protocol_version ==
            ooos::kFilesystemProtocolVersion2) {
          ooos::module::OofsV2MountParameters parameters{};
          if (ooos::module::DecodeOofsV2MountParameters(
                  request.parameters, request.parameter_length, &parameters) !=
                  ooos::module::FilesystemV2CodecStatus::kOk) {
            reply.status = ooos::ServiceStatus::kInvalidMount;
            break;
          }
          block_binding = FindBlockServiceBinding(
              parameters.block_service_endpoint);
          if (block_binding == nullptr) {
            reply.status = ooos::ServiceStatus::kInvalidMount;
            break;
          }
        } else if (binding->protocol_version !=
                   ooos::kFilesystemProtocolVersion1) {
          reply.status = ooos::ServiceStatus::kInvalidMount;
          break;
        }
        uint32_t instance = 0;
        reply.status = g_vfs.mounts.Mount(
            request.folder, request.service, request.parameters,
            request.parameter_length, &instance, binding->protocol_version,
            block_binding == nullptr ? 0 : block_binding->device_identity);
        if (reply.status != ooos::ServiceStatus::kOk) break;
        bool mounted = false;
        if (binding->protocol_version ==
            ooos::kFilesystemProtocolVersion2) {
          // The legacy path fills this staging tree while enumerating. Native
          // mounts keep the namespace lazy, so carry the current synthetic
          // namespace forward before publishing the mount route.
          g_vfs.staged_folders = g_vfs.folders;
          ooos::module::FilesystemV2Request mount{};
          mount.request_id = request.request_id;
          mount.operation = ooos::module::FilesystemV2Operation::kMount;
          mount.mount_instance = instance;
          mount.payload = request.parameters;
          mount.payload_length =
              static_cast<uint16_t>(request.parameter_length);
          ooos::module::FilesystemV2Reply mount_reply{};
          mounted = FilesystemV2Call(request.service, mount, &mount_reply) &&
                    mount_reply.status ==
                        ooos::module::FilesystemV2Status::kOk;
          if (mounted) {
            ooos::MountInfo mounted_info{};
            mounted = g_vfs.mounts.GetMountInfo(request.folder,
                                                &mounted_info) ==
                          ooos::ServiceStatus::kOk &&
                      SetV2FolderIdentity(mounted_info, request.folder, 1);
          }
        } else {
          ooos::module::FilesystemRequest mount{};
          mount.request_id = request.request_id;
          mount.operation = ooos::module::FilesystemOperation::kMount;
          mount.mount_instance = instance;
          mount.parameter_length = request.parameter_length;
          for (uint32_t index = 0; index < request.parameter_length; ++index)
            mount.parameters[index] = request.parameters[index];
          ooos::module::FilesystemReply mount_reply{};
          mounted = FilesystemCall(request.service, mount, &mount_reply) &&
                    mount_reply.status ==
                        ooos::module::FilesystemStatus::kOk;
          if (mounted) {
            g_vfs.staged_folders = g_vfs.folders;
            mounted = PopulateDirectory(request.service, instance,
                                        &g_vfs.staged_folders, request.folder,
                                        "", 0, 0);
          }
        }
        if (mounted && binding->protocol_version ==
                           ooos::kFilesystemProtocolVersion1) {
          char mount_path[ooos::module::kFilesystemMaximumPath + 1]{};
          uint32_t mount_path_length = 0;
          const bool is_boot_mount =
              g_vfs.folders.RelativePath(
                  g_vfs.folders.Root(), request.folder, mount_path,
                  sizeof(mount_path), &mount_path_length) ==
                  ooos::ServiceStatus::kOk &&
              mount_path_length == 5 && mount_path[0] == 'e' &&
              mount_path[1] == 'r' && mount_path[2] == 'o' &&
              mount_path[3] == 'f' && mount_path[4] == 's';
          if (is_boot_mount) {
            mounted =
                LoadPermissionPolicyFromMount(request.service, instance) &&
                LoadUserDatabaseFromMount(request.service, instance);
            if (mounted) {
              g_boot_erofs_service = request.service;
              g_boot_erofs_instance = instance;
            }
          }
        } else if (mounted && binding->protocol_version ==
                                  ooos::kFilesystemProtocolVersion2) {
          char mount_path[ooos::module::kFilesystemMaximumPath + 1]{};
          uint32_t mount_path_length = 0;
          const bool has_configuration_path =
              g_vfs.folders.RelativePath(
                  g_vfs.folders.Root(), request.folder, mount_path,
                  sizeof(mount_path), &mount_path_length) ==
                  ooos::ServiceStatus::kOk &&
              mount_path_length == sizeof(kConfigurationDirectoryName) - 1;
          bool is_configuration_mount = has_configuration_path;
          for (uint32_t index = 0;
               is_configuration_mount &&
               index < sizeof(kConfigurationDirectoryName) - 1;
               ++index) {
            is_configuration_mount =
                mount_path[index] == kConfigurationDirectoryName[index];
          }
          if (is_configuration_mount &&
              (g_boot_erofs_service == 0 ||
               !SeedWritableConfigurationMount(request.service, instance))) {
            mounted = false;
            g_permission_policy_loaded = false;
            g_user_database_loaded = false;
          }
        }
        if (!mounted) {
          if (binding->protocol_version ==
              ooos::kFilesystemProtocolVersion2) {
            ooos::module::FilesystemV2Request unmount{};
            unmount.request_id = request.request_id + 1;
            unmount.operation = ooos::module::FilesystemV2Operation::kUnmount;
            unmount.mount_instance = instance;
            ooos::module::FilesystemV2Reply ignored{};
            (void)FilesystemV2Call(request.service, unmount, &ignored);
          } else {
            ooos::module::FilesystemRequest unmount{};
            unmount.request_id = request.request_id + 1;
            unmount.operation = ooos::module::FilesystemOperation::kUnmount;
            unmount.mount_instance = instance;
            ooos::module::FilesystemReply ignored{};
            (void)FilesystemCall(request.service, unmount, &ignored);
          }
          ClearV2FolderIdentities(instance);
          (void)g_vfs.mounts.Unmount(request.folder);
          reply.status = ooos::ServiceStatus::kInvalidMount;
          break;
        }
        g_vfs.folders = g_vfs.staged_folders;
      }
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

bool HandleFileRequest(const uint8_t* input, uint32_t input_length,
                       uint8_t* output, uint32_t output_capacity,
                       uint32_t* output_length, uint64_t sender) {
  ooos::module::VfsFileRequest request{};
  if (ooos::module::DecodeVfsFileRequest(input, input_length, &request) !=
      ooos::module::VfsFileProtocolStatus::kOk) {
    return false;
  }
  uint32_t reply_send = kInvalidHandle;
  uint64_t reply_owner = 0;
  if (Call(kOpenSendHandleWithOwner, request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send),
           reinterpret_cast<uint64_t>(&reply_owner)) != 0 ||
      reply_owner != sender) {
    if (reply_send != kInvalidHandle) (void)Call(kClose, reply_send);
    return false;
  }

  ooos::module::VfsFileReply reply{};
  reply.version = ooos::module::kVfsFileProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = !g_permission_policy_loaded || !g_user_database_loaded ||
                         !HasEffectiveVfsPermissions(
                             sender, ooos::module::kVfsNeedsRead |
                                         ooos::module::kVfsNeedsExecute)
                     ? ooos::module::FilesystemStatus::kPermissionDenied
                     : ooos::module::FilesystemStatus::kNotFound;
  ooos::FolderId folder = 0;
  if (reply.status == ooos::module::FilesystemStatus::kNotFound &&
      ResolvePath(g_vfs.folders.Root(), request.path, &folder, nullptr) ==
      ooos::ServiceStatus::kOk) {
    ooos::MountInfo mount{};
    if (FindMount(folder, &mount) == ooos::ServiceStatus::kOk) {
      char relative_path[ooos::kMaximumFolderPath + 1]{};
      uint32_t relative_length = 0;
      if (g_vfs.folders.RelativePath(mount.folder, folder, relative_path,
                                     sizeof(relative_path), &relative_length) ==
          ooos::ServiceStatus::kOk) {
        ooos::module::FilesystemRequest lookup{};
        lookup.request_id = request.request_id;
        lookup.operation = ooos::module::FilesystemOperation::kLookup;
        lookup.mount_instance = mount.instance_id;
        lookup.path_length = relative_length;
        for (uint32_t index = 0; index < relative_length; ++index)
          lookup.path[index] = relative_path[index];
        lookup.name_length = request.name_length;
        for (uint32_t index = 0; index < request.name_length; ++index)
          lookup.name[index] = request.name[index];
        ooos::module::FilesystemReply lookup_reply{};
        if (!FilesystemCall(mount.filesystem_service, lookup, &lookup_reply)) {
          reply.status = ooos::module::FilesystemStatus::kIoError;
        } else if (lookup_reply.status == ooos::module::FilesystemStatus::kOk) {
          ooos::module::FilesystemRequest read{};
          read.request_id = request.request_id + 1;
          read.operation = ooos::module::FilesystemOperation::kRead;
          read.mount_instance = mount.instance_id;
          read.object = lookup_reply.object;
          read.offset = request.offset;
          read.maximum_result_length = request.maximum_result_length;
          ooos::module::FilesystemReply read_reply{};
          if (!FilesystemCall(mount.filesystem_service, read, &read_reply)) {
            reply.status = ooos::module::FilesystemStatus::kIoError;
          } else if (read_reply.data_length >
                     request.maximum_result_length) {
            reply.status = ooos::module::FilesystemStatus::kIoError;
          } else {
            reply.status = read_reply.status;
            reply.total_length = read_reply.total_length;
            reply.data_length = read_reply.data_length;
            for (uint32_t index = 0; index < read_reply.data_length; ++index)
              reply.data[index] = read_reply.data[index];
          }
        } else {
          reply.status = lookup_reply.status;
        }
      } else {
        reply.status = ooos::module::FilesystemStatus::kInvalidRequest;
      }
    }
  }
  const bool encoded = ooos::module::EncodeVfsFileReply(
                           reply, output, output_capacity, output_length) ==
                       ooos::module::VfsFileProtocolStatus::kOk;
  if (encoded)
    (void)Call(kSend, reply_send, reinterpret_cast<uint64_t>(output),
               *output_length);
  (void)Call(kClose, reply_send);
  return encoded;
}

bool AppendListEntry(uint32_t* length, uint8_t kind, uint64_t identity,
                     uint64_t size, const char* name, uint32_t name_length) {
  if (length == nullptr || name == nullptr || name_length == 0 ||
      name_length > ooos::module::kVfsObjectMaximumComponentBytes ||
      *length > sizeof(g_object_reply_payload) ||
      sizeof(g_object_reply_payload) - *length <
          ooos::module::kVfsObjectListEntryHeaderBytes + name_length) {
    return false;
  }
  uint8_t* output = g_object_reply_payload + *length;
  output[0] = kind;
  output[1] = static_cast<uint8_t>(name_length);
  ooos::wire::Write64(output + 2, identity);
  ooos::wire::Write64(output + 10, size);
  for (uint32_t index = 0; index < name_length; ++index)
    output[ooos::module::kVfsObjectListEntryHeaderBytes + index] =
        static_cast<uint8_t>(name[index]);
  *length += ooos::module::kVfsObjectListEntryHeaderBytes + name_length;
  return true;
}

int FindListCursor(uint64_t token) {
  for (uint32_t index = 0; index < kMaximumListCursors; ++index) {
    if (g_list_cursors[index].occupied &&
        g_list_cursors[index].token == token) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

int FindFreeListCursor() {
  for (uint32_t index = 0; index < kMaximumListCursors; ++index) {
    if (!g_list_cursors[index].occupied) return static_cast<int>(index);
  }
  return -1;
}

bool HasMountedDescendant(ooos::FolderId folder) {
  ooos::FolderId pending[ooos::FolderTree::kMaximumFolders]{};
  uint32_t pending_count = 1;
  pending[0] = folder;
  while (pending_count != 0) {
    const ooos::FolderId current = pending[--pending_count];
    ooos::MountInfo mount{};
    if (g_vfs.mounts.GetMountInfo(current, &mount) ==
        ooos::ServiceStatus::kOk) {
      return true;
    }
    for (uint32_t index = 0; index < ooos::FolderTree::kMaximumChildren;
         ++index) {
      ooos::FolderId child = 0;
      char name[ooos::kMaximumFolderName + 1]{};
      uint32_t name_length = 0;
      const ooos::ServiceStatus status = g_vfs.folders.ChildAt(
          current, index, &child, name, sizeof(name), &name_length);
      if (status == ooos::ServiceStatus::kNotFound) continue;
      if (status != ooos::ServiceStatus::kOk ||
          pending_count >= ooos::FolderTree::kMaximumFolders) {
        return true;
      }
      pending[pending_count++] = child;
    }
  }
  return false;
}

ooos::module::VfsObjectStatus HandleObjectLookup(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectComponentRequest component{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectComponentRequest(
          request.payload, request.payload_length, &component);
  if (status != ooos::module::VfsObjectStatus::kOk)
    return status;
  if (!g_vfs.folders.IsValid(component.folder_id))
    return ooos::module::VfsObjectStatus::kNotFound;

  ooos::MountInfo route{};
  const ooos::ServiceStatus route_status = FindMount(component.folder_id, &route);
  if (route_status == ooos::ServiceStatus::kInvalidMount)
    return MapFolderStatus(route_status);
  if (route_status != ooos::ServiceStatus::kOk &&
      route_status != ooos::ServiceStatus::kNotFound) {
    return MapFolderStatus(route_status);
  }
  if (request.transaction_id != 0) {
    const int transaction_slot = FindTransaction(request.transaction_id);
    if (transaction_slot < 0 ||
        g_transactions[transaction_slot].owner != sender) {
      return ooos::module::VfsObjectStatus::kStaleToken;
    }
  }
  uint64_t driver_transaction_id = 0;
  if (route_status == ooos::ServiceStatus::kOk &&
      route.protocol_version == ooos::kFilesystemProtocolVersion2) {
    status = ResolveDriverTransaction(sender, request.transaction_id,
                                      route.filesystem_service,
                                      route.instance_id,
                                      &driver_transaction_id);
    if (status != ooos::module::VfsObjectStatus::kOk) return status;
  }
  if (route_status == ooos::ServiceStatus::kOk &&
      !HasEffectiveFolderPermission(sender, component.folder_id,
                                    ooos::module::kVfsNeedsExecute,
                                    driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }
  if (request.transaction_id != 0 &&
      route_status == ooos::ServiceStatus::kOk) {
    const int staged = FindTransactionObject(
        request.transaction_id, sender, component.folder_id,
        component.component, component.component_length);
    if (staged >= 0) {
      const TransactionObjectState& object = g_transaction_objects[staged];
      uint32_t length = 0;
      status = ooos::module::EncodeVfsObjectLookupResult(
          ooos::module::VfsObjectTargetKind::kFile, object.identity,
          object.size, g_object_reply_payload, sizeof(g_object_reply_payload),
          &length);
      if (status != ooos::module::VfsObjectStatus::kOk) return status;
      reply->payload = g_object_reply_payload;
      reply->payload_length = length;
      return status;
    }
  }

  char name[ooos::module::kVfsObjectMaximumComponentBytes + 1]{};
  for (uint32_t index = 0; index < component.component_length; ++index)
    name[index] = component.component[index];
  ooos::FolderId child = 0;
  const ooos::ServiceStatus lookup =
      g_vfs.folders.Lookup(component.folder_id, name, &child);
  if (lookup == ooos::ServiceStatus::kOk) {
    uint32_t length = 0;
    status = ooos::module::EncodeVfsObjectLookupResult(
        ooos::module::VfsObjectTargetKind::kDirectory, child, 0,
        g_object_reply_payload, sizeof(g_object_reply_payload), &length);
    reply->payload = g_object_reply_payload;
    reply->payload_length = length;
    return status;
  }
  if (lookup != ooos::ServiceStatus::kNotFound)
    return MapFolderStatus(lookup);

  ooos::MountInfo mount{};
  const ooos::ServiceStatus mounted = FindMount(component.folder_id, &mount);
  if (mounted == ooos::ServiceStatus::kNotFound)
    return ooos::module::VfsObjectStatus::kNotFound;
  if (mounted != ooos::ServiceStatus::kOk) return MapFolderStatus(mounted);
  if (request.transaction_id != 0 &&
      mount.protocol_version != ooos::kFilesystemProtocolVersion2) {
    return ooos::module::VfsObjectStatus::kInvalidMount;
  }

  if (mount.protocol_version == ooos::kFilesystemProtocolVersion2) {
    uint64_t parent_object = 0;
    if (!GetV2FolderObject(mount, component.folder_id, &parent_object))
      return ooos::module::VfsObjectStatus::kInvalidMount;
    ooos::module::FilesystemV2Reply found{};
    const int staged = request.transaction_id == 0
                           ? -1
                           : FindTransactionObject(
                                 request.transaction_id, sender,
                                 component.folder_id, component.component,
                                 component.component_length);
    if (staged >= 0) {
      const TransactionObjectState& object = g_transaction_objects[staged];
      found.status = ooos::module::FilesystemV2Status::kOk;
      found.entry_type = ooos::module::FilesystemV2EntryType::kFile;
      found.object_id = object.object;
      found.logical_size = object.size;
      found.revision = object.revision;
    } else {
      uint8_t payload[ooos::module::kFilesystemV2MaximumComponentBytes + 1]{};
      uint16_t payload_length = 0;
      if (ooos::module::EncodeFilesystemV2ComponentPayload(
              reinterpret_cast<const uint8_t*>(component.component),
              component.component_length, payload,
              sizeof(payload), &payload_length) !=
          ooos::module::FilesystemV2CodecStatus::kOk) {
        return ooos::module::VfsObjectStatus::kInvalidRequest;
      }
      ooos::module::FilesystemV2Request lookup{};
      lookup.request_id = request.request_id;
      lookup.operation = ooos::module::FilesystemV2Operation::kLookup;
      lookup.mount_instance = mount.instance_id;
      lookup.transaction_id = driver_transaction_id;
      lookup.parent_id = parent_object;
      lookup.payload = payload;
      lookup.payload_length = payload_length;
      if (!FilesystemV2Call(mount.filesystem_service, lookup, &found))
        return ooos::module::VfsObjectStatus::kIoError;
      if (found.status != ooos::module::FilesystemV2Status::kOk)
        return found.status == ooos::module::FilesystemV2Status::kNotFound
                   ? ooos::module::VfsObjectStatus::kNotFound
                   : ooos::module::VfsObjectStatus::kIoError;
    }
    uint64_t identity = 0;
    ooos::module::VfsObjectTargetKind kind{};
    uint64_t size = 0;
    if (found.object_id == 0 || found.revision == 0 ||
        found.entry_type == ooos::module::FilesystemV2EntryType::kNone) {
      return ooos::module::VfsObjectStatus::kIoError;
    }
    if (found.entry_type == ooos::module::FilesystemV2EntryType::kDirectory) {
      g_vfs.staged_folders = g_vfs.folders;
      const ooos::ServiceStatus created =
          g_vfs.staged_folders.Create(component.folder_id, name, &child);
      if (created != ooos::ServiceStatus::kOk)
        return MapFolderStatus(created);
      if (!SetV2FolderIdentity(mount, child, found.object_id))
        return ooos::module::VfsObjectStatus::kTableFull;
      g_vfs.folders = g_vfs.staged_folders;
      identity = child;
      kind = ooos::module::VfsObjectTargetKind::kDirectory;
    } else if (found.entry_type ==
               ooos::module::FilesystemV2EntryType::kFile) {
      status = GetFileIdentity(mount, found.object_id, found.logical_size,
                               &identity);
      if (status != ooos::module::VfsObjectStatus::kOk) return status;
      kind = ooos::module::VfsObjectTargetKind::kFile;
      size = found.logical_size;
    } else {
      return ooos::module::VfsObjectStatus::kIoError;
    }
    uint32_t result_length = 0;
    status = ooos::module::EncodeVfsObjectLookupResult(
        kind, identity, size, g_object_reply_payload,
        sizeof(g_object_reply_payload), &result_length);
    if (status != ooos::module::VfsObjectStatus::kOk) return status;
    reply->payload = g_object_reply_payload;
    reply->payload_length = result_length;
    return status;
  }

  char path[ooos::kMaximumFolderPath + 1]{};
  uint32_t path_length = 0;
  if (g_vfs.folders.RelativePath(mount.folder, component.folder_id, path,
                                 sizeof(path), &path_length) !=
      ooos::ServiceStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidMount;
  }
  ooos::module::FilesystemRequest file_lookup{};
  file_lookup.request_id = request.request_id;
  file_lookup.operation = ooos::module::FilesystemOperation::kLookup;
  file_lookup.mount_instance = mount.instance_id;
  file_lookup.path_length = path_length;
  for (uint32_t index = 0; index < path_length; ++index)
    file_lookup.path[index] = path[index];
  file_lookup.name_length = component.component_length;
  for (uint32_t index = 0; index < component.component_length; ++index)
    file_lookup.name[index] = component.component[index];
  ooos::module::FilesystemReply file_reply{};
  if (!FilesystemCall(mount.filesystem_service, file_lookup, &file_reply))
    return ooos::module::VfsObjectStatus::kIoError;
  if (file_reply.status == ooos::module::FilesystemStatus::kOk) {
    uint64_t identity = 0;
    uint8_t kind = 0;
    uint64_t size = 0;
    if (file_reply.entry_type ==
        ooos::module::FilesystemEntryType::kDirectory) {
      g_vfs.staged_folders = g_vfs.folders;
      const ooos::ServiceStatus created =
          g_vfs.staged_folders.Create(component.folder_id, name, &child);
      if (created != ooos::ServiceStatus::kOk)
        return MapFolderStatus(created);
      g_vfs.folders = g_vfs.staged_folders;
      kind = static_cast<uint8_t>(
          ooos::module::VfsObjectTargetKind::kDirectory);
      identity = child;
    } else if (file_reply.entry_type ==
                   ooos::module::FilesystemEntryType::kFile &&
               file_reply.object != 0) {
      status = GetFileIdentity(mount, file_reply.object,
                               file_reply.total_length, &identity);
      if (status != ooos::module::VfsObjectStatus::kOk) return status;
      kind = static_cast<uint8_t>(ooos::module::VfsObjectTargetKind::kFile);
      size = file_reply.total_length;
    } else {
      return ooos::module::VfsObjectStatus::kIoError;
    }
    uint32_t length = 0;
    status = ooos::module::EncodeVfsObjectLookupResult(
        static_cast<ooos::module::VfsObjectTargetKind>(kind), identity, size,
        g_object_reply_payload, sizeof(g_object_reply_payload), &length);
    if (status != ooos::module::VfsObjectStatus::kOk) return status;
    reply->payload = g_object_reply_payload;
    reply->payload_length = length;
    return status;
  }
  return MapFilesystemStatus(file_reply.status);
}

ooos::module::VfsObjectStatus HandleObjectCreateDirectory(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectComponentRequest component{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectComponentRequest(
          request.payload, request.payload_length, &component);
  if (status != ooos::module::VfsObjectStatus::kOk)
    return status;
  if (!g_vfs.folders.IsValid(component.folder_id))
    return ooos::module::VfsObjectStatus::kNotFound;

  // Stage the VFS projection first so local capacity failures happen before a
  // persistent driver mutation.
  char name[ooos::module::kVfsObjectMaximumComponentBytes + 1]{};
  for (uint32_t index = 0; index < component.component_length; ++index)
    name[index] = component.component[index];
  g_vfs.staged_folders = g_vfs.folders;
  ooos::FolderId child = 0;
  const ooos::ServiceStatus created =
      g_vfs.staged_folders.Create(component.folder_id, name, &child);
  if (created != ooos::ServiceStatus::kOk) return MapFolderStatus(created);

  ooos::MountInfo mount{};
  const ooos::ServiceStatus mounted = FindMount(component.folder_id, &mount);
  if (mounted == ooos::ServiceStatus::kInvalidMount)
    return MapFolderStatus(mounted);
  if (mounted == ooos::ServiceStatus::kOk) {
    if (mount.protocol_version == ooos::kFilesystemProtocolVersion2) {
      uint64_t parent_object = 0;
      if (!GetV2FolderObject(mount, component.folder_id, &parent_object))
        return ooos::module::VfsObjectStatus::kInvalidMount;
      const uint8_t required = ooos::module::kVfsNeedsWrite |
                               ooos::module::kVfsNeedsExecute;
      if (!HasEffectiveFolderPermission(sender, component.folder_id,
                                        required)) {
        return ooos::module::VfsObjectStatus::kPermissionDenied;
      }
      if (!HasFreeV2FolderIdentitySlot())
        return ooos::module::VfsObjectStatus::kTableFull;
      const auto* credentials = g_process_credentials.Find(sender);
      if (credentials == nullptr || credentials->user_id == 0)
        return ooos::module::VfsObjectStatus::kPermissionDenied;
      uint8_t payload[ooos::module::kFilesystemV2MaximumComponentBytes + 9]{};
      uint16_t payload_length = 0;
      if (ooos::module::EncodeFilesystemV2CreateObjectPayload(
              reinterpret_cast<const uint8_t*>(component.component),
              component.component_length, credentials->user_id, payload,
              sizeof(payload), &payload_length) !=
          ooos::module::FilesystemV2CodecStatus::kOk) {
        return ooos::module::VfsObjectStatus::kInvalidRequest;
      }
      ooos::module::FilesystemV2Request create{};
      create.request_id = request.request_id;
      create.operation =
          ooos::module::FilesystemV2Operation::kCreateDirectory;
      create.mount_instance = mount.instance_id;
      create.parent_id = parent_object;
      create.payload = payload;
      create.payload_length = payload_length;
      ooos::module::FilesystemV2Reply create_reply{};
      if (!FilesystemV2Call(mount.filesystem_service, create, &create_reply)) {
        (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
        return ooos::module::VfsObjectStatus::kOutcomeUnknown;
      }
      if (create_reply.status != ooos::module::FilesystemV2Status::kOk) {
        const ooos::module::VfsObjectStatus mapped =
            MapFilesystemV2Status(create_reply.status);
        if (mapped == ooos::module::VfsObjectStatus::kOutcomeUnknown ||
            mapped == ooos::module::VfsObjectStatus::kIoError) {
          (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service,
                                               false);
        }
        return mapped;
      }
      if (create_reply.object_id == 0 || create_reply.revision == 0 ||
          create_reply.entry_type !=
              ooos::module::FilesystemV2EntryType::kDirectory ||
          !SetV2FolderIdentity(mount, child, create_reply.object_id)) {
        (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
        return ooos::module::VfsObjectStatus::kOutcomeUnknown;
      }
      g_vfs.folders = g_vfs.staged_folders;
      uint32_t result_length = 0;
      status = ooos::module::EncodeVfsObjectFolderResult(
          child, g_object_reply_payload, sizeof(g_object_reply_payload),
          &result_length);
      if (status != ooos::module::VfsObjectStatus::kOk) return status;
      reply->payload = g_object_reply_payload;
      reply->payload_length = result_length;
      return ooos::module::VfsObjectStatus::kOk;
    }
    char path[ooos::kMaximumFolderPath + 1]{};
    uint32_t path_length = 0;
    if (g_vfs.folders.RelativePath(mount.folder, component.folder_id, path,
                                   sizeof(path), &path_length) !=
        ooos::ServiceStatus::kOk) {
      return ooos::module::VfsObjectStatus::kInvalidMount;
    }
    ooos::module::FilesystemRequest create{};
    create.request_id = request.request_id;
    create.operation = ooos::module::FilesystemOperation::kCreateDirectory;
    create.mount_instance = mount.instance_id;
    create.path_length = path_length;
    for (uint32_t index = 0; index < path_length; ++index)
      create.path[index] = path[index];
    create.name_length = component.component_length;
    for (uint32_t index = 0; index < component.component_length; ++index)
      create.name[index] = component.component[index];
    ooos::module::FilesystemReply create_reply{};
    if (!FilesystemCall(mount.filesystem_service, create, &create_reply))
      return ooos::module::VfsObjectStatus::kIoError;
    if (create_reply.status != ooos::module::FilesystemStatus::kOk)
      return MapFilesystemStatus(create_reply.status);
  } else if (mounted != ooos::ServiceStatus::kNotFound) {
    return MapFolderStatus(mounted);
  }

  g_vfs.folders = g_vfs.staged_folders;
  uint32_t result_length = 0;
  status = ooos::module::EncodeVfsObjectFolderResult(
      child, g_object_reply_payload, sizeof(g_object_reply_payload),
      &result_length);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  reply->payload = g_object_reply_payload;
  reply->payload_length = result_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectCreateFile(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectComponentRequest component{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectComponentRequest(
          request.payload, request.payload_length, &component);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (!g_vfs.folders.IsValid(component.folder_id))
    return ooos::module::VfsObjectStatus::kNotFound;
  ooos::MountInfo mount{};
  const ooos::ServiceStatus mounted = FindMount(component.folder_id, &mount);
  if (mounted != ooos::ServiceStatus::kOk)
    return mounted == ooos::ServiceStatus::kNotFound
               ? ooos::module::VfsObjectStatus::kUnsupported
               : MapFolderStatus(mounted);
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kReadOnly;
  uint64_t driver_transaction_id = 0;
  status = ResolveDriverTransaction(sender, request.transaction_id,
                                    mount.filesystem_service, mount.instance_id,
                                    &driver_transaction_id);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  const int transaction_object_slot = request.transaction_id == 0
                                         ? -1
                                         : FindFreeTransactionObject();
  if (request.transaction_id != 0 && transaction_object_slot < 0)
    return ooos::module::VfsObjectStatus::kTableFull;
  if (!HasFreeFileIdentitySlot())
    return ooos::module::VfsObjectStatus::kTableFull;
  uint64_t parent_object = 0;
  if (!GetV2FolderObject(mount, component.folder_id, &parent_object))
    return ooos::module::VfsObjectStatus::kInvalidMount;
  const uint8_t required = ooos::module::kVfsNeedsWrite |
                           ooos::module::kVfsNeedsExecute;
  if (!HasEffectiveFolderPermission(sender, component.folder_id, required,
                                    driver_transaction_id))
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  const auto* credentials = g_process_credentials.Find(sender);
  if (credentials == nullptr || credentials->user_id == 0)
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  uint8_t payload[ooos::module::kFilesystemV2MaximumComponentBytes + 9]{};
  uint16_t payload_length = 0;
  if (ooos::module::EncodeFilesystemV2CreateObjectPayload(
          reinterpret_cast<const uint8_t*>(component.component),
          component.component_length, credentials->user_id, payload,
          sizeof(payload), &payload_length) !=
      ooos::module::FilesystemV2CodecStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::module::FilesystemV2Request create{};
  create.request_id = request.request_id;
  create.operation = ooos::module::FilesystemV2Operation::kCreateFile;
  create.mount_instance = mount.instance_id;
  create.transaction_id = driver_transaction_id;
  create.parent_id = parent_object;
  create.payload = payload;
  create.payload_length = payload_length;
  ooos::module::FilesystemV2Reply created{};
  if (!FilesystemV2Call(mount.filesystem_service, create, &created)) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  if (created.status != ooos::module::FilesystemV2Status::kOk) {
    const ooos::module::VfsObjectStatus mapped =
        MapFilesystemV2Status(created.status);
    if (mapped == ooos::module::VfsObjectStatus::kOutcomeUnknown ||
        mapped == ooos::module::VfsObjectStatus::kIoError) {
      (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    }
    return mapped;
  }
  if (created.object_id == 0 || created.revision == 0 ||
      created.entry_type != ooos::module::FilesystemV2EntryType::kFile) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  uint64_t identity = 0;
  status = GetFileIdentity(mount, created.object_id, created.logical_size,
                           &identity);
  if (status != ooos::module::VfsObjectStatus::kOk) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  if (transaction_object_slot >= 0) {
    TransactionObjectState& staged =
        g_transaction_objects[transaction_object_slot];
    staged.occupied = true;
    staged.transaction_token = request.transaction_id;
    staged.owner = sender;
    staged.parent_folder = component.folder_id;
    staged.service = mount.filesystem_service;
    staged.mount_instance = mount.instance_id;
    staged.object = created.object_id;
    staged.identity = identity;
    staged.size = created.logical_size;
    staged.revision = created.revision;
    staged.name_length = component.component_length;
    for (uint32_t index = 0; index < component.component_length; ++index)
      staged.name[index] = component.component[index];
  }
  uint32_t result_length = 0;
  status = ooos::module::EncodeVfsObjectLookupResult(
      ooos::module::VfsObjectTargetKind::kFile, identity,
      created.logical_size, g_object_reply_payload,
      sizeof(g_object_reply_payload), &result_length);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  reply->payload = g_object_reply_payload;
  reply->payload_length = result_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectMutation(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  const bool write =
      request.operation == ooos::module::VfsObjectOperation::kWriteRange;
  ooos::module::VfsObjectWriteRangeRequest write_request{};
  ooos::module::VfsObjectResizeRequest resize_request{};
  uint64_t token_id = 0;
  uint64_t expected_revision = 0;
  uint64_t offset = 0;
  uint64_t requested_size = 0;
  const uint8_t* data = nullptr;
  uint32_t data_length = 0;
  ooos::module::VfsObjectStatus status;
  if (write) {
    status = ooos::module::DecodeVfsObjectWriteRangeRequest(
        request.payload, request.payload_length, &write_request);
    token_id = write_request.token;
    expected_revision = write_request.expected_revision;
    offset = write_request.offset;
    data = write_request.data;
    data_length = write_request.length;
  } else {
    status = ooos::module::DecodeVfsObjectResizeRequest(
        request.payload, request.payload_length, &resize_request);
    token_id = resize_request.token;
    expected_revision = resize_request.expected_revision;
    requested_size = resize_request.size;
  }
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  const int token_slot = FindOpenToken(token_id);
  if (token_slot < 0 || g_open_tokens[token_slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  OpenTokenState& token = g_open_tokens[token_slot];
  ooos::MountInfo mount{};
  if (!CurrentTokenMount(token, &mount))
    return ooos::module::VfsObjectStatus::kInvalidMount;
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kReadOnly;
  uint64_t driver_transaction_id = 0;
  status = ResolveDriverTransaction(sender, request.transaction_id,
                                    token.service, token.mount_instance,
                                    &driver_transaction_id);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (expected_revision != token.revision)
    return ooos::module::VfsObjectStatus::kConflict;
  if (!HasEffectiveObjectPermission(
          sender, mount, token.object, ooos::module::kVfsNeedsWrite,
          driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }

  uint8_t size_payload[8]{};
  uint16_t size_payload_length = 0;
  if (!write &&
      ooos::module::EncodeFilesystemV2ResizeLength(
          requested_size, size_payload, sizeof(size_payload),
          &size_payload_length) !=
          ooos::module::FilesystemV2CodecStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::module::FilesystemV2Request mutation{};
  mutation.request_id = request.request_id;
  mutation.operation = write
                           ? ooos::module::FilesystemV2Operation::kWriteRange
                           : ooos::module::FilesystemV2Operation::kResize;
  mutation.mount_instance = token.mount_instance;
  mutation.transaction_id = driver_transaction_id;
  mutation.object_id = token.object;
  mutation.expected_revision = expected_revision;
  mutation.offset = offset;
  mutation.payload = write ? data : size_payload;
  mutation.payload_length = write ? static_cast<uint16_t>(data_length)
                                  : size_payload_length;
  ooos::module::FilesystemV2Reply result{};
  if (!FilesystemV2Call(token.service, mutation, &result)) {
    (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  status = MapFilesystemV2Status(result.status);
  if (status != ooos::module::VfsObjectStatus::kOk) {
    if (status == ooos::module::VfsObjectStatus::kOutcomeUnknown ||
        status == ooos::module::VfsObjectStatus::kIoError) {
      (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    }
    return status;
  }
  if (result.object_id != token.object || result.revision < token.revision ||
      (request.transaction_id == 0 && result.revision == token.revision) ||
      result.entry_type != ooos::module::FilesystemV2EntryType::kFile) {
    (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  for (OpenTokenState& open : g_open_tokens) {
    if (open.occupied && open.service == token.service &&
        open.mount_instance == token.mount_instance &&
        open.object == token.object) {
      open.revision = result.revision;
      open.size = result.logical_size;
    }
  }
  for (FileIdentityState& identity : g_file_identities) {
    if (identity.occupied && identity.mount_folder == token.mount_folder &&
        identity.service == token.service &&
        identity.mount_instance == token.mount_instance &&
        identity.object == token.object) {
      identity.size = token.size;
    }
  }
  if (request.transaction_id != 0) {
    for (TransactionObjectState& object : g_transaction_objects) {
      if (object.occupied && object.transaction_token == request.transaction_id &&
          object.owner == sender && object.object == token.object) {
        object.size = result.logical_size;
        object.revision = result.revision;
      }
    }
  }
  uint32_t result_length = 0;
  status = ooos::module::EncodeVfsObjectMutationResult(
      token.revision, token.size, g_object_reply_payload,
      sizeof(g_object_reply_payload), &result_length);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  reply->payload = g_object_reply_payload;
  reply->payload_length = result_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectOpen(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectComponentRequest component{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectComponentRequest(
          request.payload, request.payload_length, &component);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (!g_vfs.folders.IsValid(component.folder_id))
    return ooos::module::VfsObjectStatus::kNotFound;
  const int slot = FindFreeOpenToken();
  if (slot < 0 || g_next_open_token == 0)
    return ooos::module::VfsObjectStatus::kTableFull;

  ooos::MountInfo mount{};
  const ooos::ServiceStatus mounted = FindMount(component.folder_id, &mount);
  if (mounted != ooos::ServiceStatus::kOk) return MapFolderStatus(mounted);
  if (mount.protocol_version == ooos::kFilesystemProtocolVersion2) {
    uint64_t driver_transaction_id = 0;
    status = ResolveDriverTransaction(sender, request.transaction_id,
                                      mount.filesystem_service,
                                      mount.instance_id,
                                      &driver_transaction_id);
    if (status != ooos::module::VfsObjectStatus::kOk) return status;
    uint64_t parent_object = 0;
    if (!GetV2FolderObject(mount, component.folder_id, &parent_object))
      return ooos::module::VfsObjectStatus::kInvalidMount;
    if (!HasEffectiveFolderPermission(sender, component.folder_id,
                                      ooos::module::kVfsNeedsExecute,
                                      driver_transaction_id)) {
      return ooos::module::VfsObjectStatus::kPermissionDenied;
    }
    ooos::module::FilesystemV2Reply found{};
    const int staged = request.transaction_id == 0
                           ? -1
                           : FindTransactionObject(
                                 request.transaction_id, sender,
                                 component.folder_id, component.component,
                                 component.component_length);
    if (staged >= 0) {
      const TransactionObjectState& object = g_transaction_objects[staged];
      found.status = ooos::module::FilesystemV2Status::kOk;
      found.entry_type = ooos::module::FilesystemV2EntryType::kFile;
      found.object_id = object.object;
      found.logical_size = object.size;
      found.revision = object.revision;
    } else {
      uint8_t payload[ooos::module::kFilesystemV2MaximumComponentBytes + 1]{};
      uint16_t payload_length = 0;
      if (ooos::module::EncodeFilesystemV2ComponentPayload(
              reinterpret_cast<const uint8_t*>(component.component),
              component.component_length, payload,
              sizeof(payload), &payload_length) !=
          ooos::module::FilesystemV2CodecStatus::kOk) {
        return ooos::module::VfsObjectStatus::kInvalidRequest;
      }
      ooos::module::FilesystemV2Request lookup{};
      lookup.request_id = request.request_id;
      lookup.operation = ooos::module::FilesystemV2Operation::kLookup;
      lookup.mount_instance = mount.instance_id;
      lookup.transaction_id = driver_transaction_id;
      lookup.parent_id = parent_object;
      lookup.payload = payload;
      lookup.payload_length = payload_length;
      if (!FilesystemV2Call(mount.filesystem_service, lookup, &found))
        return ooos::module::VfsObjectStatus::kIoError;
      if (found.status != ooos::module::FilesystemV2Status::kOk)
        return found.status == ooos::module::FilesystemV2Status::kNotFound
                   ? ooos::module::VfsObjectStatus::kNotFound
                   : ooos::module::VfsObjectStatus::kIoError;
    }
    if (found.entry_type != ooos::module::FilesystemV2EntryType::kFile ||
        found.object_id == 0 || found.revision == 0) {
      return ooos::module::VfsObjectStatus::kInvalidRequest;
    }
    OpenTokenState token{};
    token.occupied = true;
    token.token = g_next_open_token++;
    token.owner = sender;
    token.parent_folder = component.folder_id;
    token.mount_folder = mount.folder;
    token.service = mount.filesystem_service;
    token.mount_instance = mount.instance_id;
    token.object = found.object_id;
    token.size = found.logical_size;
    token.revision = found.revision;
    g_open_tokens[slot] = token;
    uint32_t payload_result_length = 0;
    status = ooos::module::EncodeVfsObjectOpenResult(
        token.token, token.size, token.revision, g_object_reply_payload,
        sizeof(g_object_reply_payload), &payload_result_length);
    if (status != ooos::module::VfsObjectStatus::kOk) {
      g_open_tokens[slot] = OpenTokenState{};
      return status;
    }
    reply->payload = g_object_reply_payload;
    reply->payload_length = payload_result_length;
    return ooos::module::VfsObjectStatus::kOk;
  }
  char path[ooos::kMaximumFolderPath + 1]{};
  uint32_t path_length = 0;
  if (g_vfs.folders.RelativePath(mount.folder, component.folder_id, path,
                                 sizeof(path), &path_length) !=
      ooos::ServiceStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidMount;
  }
  ooos::module::FilesystemRequest lookup{};
  lookup.request_id = request.request_id;
  lookup.operation = ooos::module::FilesystemOperation::kLookup;
  lookup.mount_instance = mount.instance_id;
  lookup.path_length = path_length;
  for (uint32_t index = 0; index < path_length; ++index)
    lookup.path[index] = path[index];
  lookup.name_length = component.component_length;
  for (uint32_t index = 0; index < component.component_length; ++index)
    lookup.name[index] = component.component[index];
  ooos::module::FilesystemReply found{};
  if (!FilesystemCall(mount.filesystem_service, lookup, &found))
    return ooos::module::VfsObjectStatus::kIoError;
  if (found.status != ooos::module::FilesystemStatus::kOk)
    return MapFilesystemStatus(found.status);
  if (found.entry_type != ooos::module::FilesystemEntryType::kFile ||
      found.object == 0) {
    return ooos::module::VfsObjectStatus::kIoError;
  }

  OpenTokenState token{};
  token.occupied = true;
  token.token = g_next_open_token++;
  token.owner = sender;
  token.parent_folder = component.folder_id;
  token.mount_folder = mount.folder;
  token.service = mount.filesystem_service;
  token.mount_instance = mount.instance_id;
  token.object = found.object;
  token.size = found.total_length;
  token.revision = 0;
  g_open_tokens[slot] = token;
  uint32_t payload_length = 0;
  status = ooos::module::EncodeVfsObjectOpenResult(
      token.token, token.size, token.revision, g_object_reply_payload,
      sizeof(g_object_reply_payload), &payload_length);
  if (status != ooos::module::VfsObjectStatus::kOk) {
    g_open_tokens[slot] = OpenTokenState{};
    return status;
  }
  reply->payload = g_object_reply_payload;
  reply->payload_length = payload_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectDescribe(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectTokenRequest token_request{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectTokenRequest(
          request.payload, request.payload_length, &token_request);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  const int slot = FindOpenToken(token_request.token);
  if (slot < 0 || g_open_tokens[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  const OpenTokenState& token = g_open_tokens[slot];
  ooos::MountInfo mount{};
  if (!CurrentTokenMount(token, &mount))
    return ooos::module::VfsObjectStatus::kInvalidMount;
  uint64_t driver_transaction_id = 0;
  status = ResolveDriverTransaction(
      sender, request.transaction_id, token.service, token.mount_instance,
      &driver_transaction_id);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (!HasEffectiveObjectPermission(
          sender, mount, token.object, ooos::module::kVfsNeedsRead,
          driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }
  uint64_t identity = 0;
  status = GetFileIdentity(mount, token.object, token.size, &identity);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  uint32_t result_length = 0;
  status = ooos::module::EncodeVfsObjectDescribeResult(
      token.size, token.revision, identity, token.mount_instance,
      g_object_reply_payload,
      sizeof(g_object_reply_payload), &result_length);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  reply->payload = g_object_reply_payload;
  reply->payload_length = result_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectGet(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectGetRequest field{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectGetRequest(
          request.payload, request.payload_length, &field);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  const int slot = FindOpenToken(field.token);
  if (slot < 0 || g_open_tokens[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  OpenTokenState& token = g_open_tokens[slot];
  ooos::MountInfo mount{};
  if (!CurrentTokenMount(token, &mount))
    return ooos::module::VfsObjectStatus::kInvalidMount;
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kUnsupported;
  uint64_t driver_transaction_id = 0;
  status = ResolveDriverTransaction(sender, request.transaction_id,
                                    token.service, token.mount_instance,
                                    &driver_transaction_id);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (!HasEffectiveObjectPermission(
          sender, mount, token.object, ooos::module::kVfsNeedsRead,
          driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }
  uint8_t payload[ooos::module::kFilesystemV2MaximumMessageBytes]{ };
  uint16_t payload_length = 0;
  if (ooos::module::EncodeFilesystemV2GetPayload(
          field.field_name, field.field_name_length, payload, sizeof(payload),
          &payload_length) != ooos::module::FilesystemV2CodecStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::module::FilesystemV2Request get{};
  get.request_id = request.request_id;
  get.operation = ooos::module::FilesystemV2Operation::kGet;
  get.mount_instance = token.mount_instance;
  get.transaction_id = driver_transaction_id;
  get.object_id = token.object;
  get.payload = payload;
  get.payload_length = payload_length;
  ooos::module::FilesystemV2Reply result{};
  if (!FilesystemV2Call(token.service, get, &result)) {
    (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  status = MapFilesystemV2Status(result.status);
  if (status != ooos::module::VfsObjectStatus::kOk) {
    if (status == ooos::module::VfsObjectStatus::kOutcomeUnknown ||
        status == ooos::module::VfsObjectStatus::kIoError)
      (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return status;
  }
  if (result.object_id != token.object || result.revision < token.revision ||
      result.payload_length == 0 || result.payload == nullptr) {
    (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  token.revision = result.revision;
  uint32_t result_length = 0;
  status = ooos::module::EncodeVfsObjectGetResult(
      result.revision, result.payload, result.payload_length,
      g_object_reply_payload, sizeof(g_object_reply_payload), &result_length);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  reply->payload = g_object_reply_payload;
  reply->payload_length = result_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectSet(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectSetRequest field{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectSetRequest(
          request.payload, request.payload_length, &field);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  const int slot = FindOpenToken(field.token);
  if (slot < 0 || g_open_tokens[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  OpenTokenState& token = g_open_tokens[slot];
  ooos::MountInfo mount{};
  if (!CurrentTokenMount(token, &mount))
    return ooos::module::VfsObjectStatus::kInvalidMount;
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kReadOnly;
  uint64_t driver_transaction_id = 0;
  status = ResolveDriverTransaction(sender, request.transaction_id,
                                    token.service, token.mount_instance,
                                    &driver_transaction_id);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (field.expected_revision != token.revision)
    return ooos::module::VfsObjectStatus::kConflict;
  if (!HasEffectiveObjectPermission(
          sender, mount, token.object, ooos::module::kVfsNeedsWrite,
          driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }
  uint8_t payload[ooos::module::kFilesystemV2MaximumMessageBytes]{};
  uint16_t payload_length = 0;
  if (ooos::module::EncodeFilesystemV2SetPayload(
          field.field_name, field.field_name_length, field.encoded_value,
          field.encoded_value_length, payload, sizeof(payload),
          &payload_length) != ooos::module::FilesystemV2CodecStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::module::FilesystemV2Request set{};
  set.request_id = request.request_id;
  set.operation = ooos::module::FilesystemV2Operation::kSet;
  set.mount_instance = token.mount_instance;
  set.transaction_id = driver_transaction_id;
  set.object_id = token.object;
  set.expected_revision = field.expected_revision;
  set.payload = payload;
  set.payload_length = payload_length;
  ooos::module::FilesystemV2Reply result{};
  if (!FilesystemV2Call(token.service, set, &result)) {
    (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  status = MapFilesystemV2Status(result.status);
  if (status != ooos::module::VfsObjectStatus::kOk) {
    if (status == ooos::module::VfsObjectStatus::kOutcomeUnknown ||
        status == ooos::module::VfsObjectStatus::kIoError)
      (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return status;
  }
  if (result.object_id != token.object || result.revision < token.revision ||
      (request.transaction_id == 0 && result.revision == token.revision)) {
    (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  for (OpenTokenState& open : g_open_tokens) {
    if (open.occupied && open.service == token.service &&
        open.mount_instance == token.mount_instance &&
        open.object == token.object) {
      open.revision = result.revision;
    }
  }
  uint32_t result_length = 0;
  status = ooos::module::EncodeVfsObjectMutationResult(
      result.revision, token.size, g_object_reply_payload,
      sizeof(g_object_reply_payload), &result_length);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  reply->payload = g_object_reply_payload;
  reply->payload_length = result_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectSetPermissions(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  if (request.transaction_id != 0)
    return ooos::module::VfsObjectStatus::kUnsupported;
  ooos::module::VfsObjectSetPermissionsRequest field{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectSetPermissionsRequest(
          request.payload, request.payload_length, &field);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  const int slot = FindOpenToken(field.token);
  if (slot < 0 || g_open_tokens[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  OpenTokenState& token = g_open_tokens[slot];
  ooos::MountInfo mount{};
  if (!CurrentTokenMount(token, &mount))
    return ooos::module::VfsObjectStatus::kInvalidMount;
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kReadOnly;
  if (field.expected_revision != token.revision)
    return ooos::module::VfsObjectStatus::kConflict;
  if (!HasEffectiveFolderPermission(sender, token.parent_folder,
                                    ooos::module::kVfsNeedsExecute) ||
      !IsPermissionAdministrator(sender, mount, token.object)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }

  const ooos::ValueAllocator allocator{nullptr, AllocatePolicyDocument,
                                       ReleasePolicyDocument};
  ooos::ValueDocument document{};
  const ooos::SerializationLimits limits{8, 512};
  if (ooos::DeserializeValue(field.encoded_value, field.encoded_value_length,
                             allocator, &document, limits) !=
      ooos::SerializationStatus::kOk) {
    ooos::ReleaseValueDocument(allocator, &document);
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::ObjectPermissionPolicy policy{};
  const bool valid_policy = ooos::DecodeObjectPermissionPolicy(
      g_permission_policy.order, &document.root, &policy);
  ooos::ReleaseValueDocument(allocator, &document);
  if (!valid_policy) return ooos::module::VfsObjectStatus::kInvalidRequest;

  uint8_t payload[ooos::module::kFilesystemV2MaximumMessageBytes]{};
  uint16_t payload_length = 0;
  if (ooos::module::EncodeFilesystemV2SetPayload(
          reinterpret_cast<const uint8_t*>(kObjectPermissionsField),
          sizeof(kObjectPermissionsField) - 1, field.encoded_value,
          field.encoded_value_length, payload, sizeof(payload),
          &payload_length) != ooos::module::FilesystemV2CodecStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::module::FilesystemV2Request set{};
  set.request_id = request.request_id;
  set.operation = ooos::module::FilesystemV2Operation::kSetPermissions;
  set.mount_instance = token.mount_instance;
  set.object_id = token.object;
  set.expected_revision = field.expected_revision;
  set.payload = payload;
  set.payload_length = payload_length;
  ooos::module::FilesystemV2Reply result{};
  if (!FilesystemV2Call(token.service, set, &result)) {
    (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  status = MapFilesystemV2Status(result.status);
  if (status != ooos::module::VfsObjectStatus::kOk) {
    if (status == ooos::module::VfsObjectStatus::kOutcomeUnknown ||
        status == ooos::module::VfsObjectStatus::kIoError)
      (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return status;
  }
  if (result.object_id != token.object || result.revision <= token.revision) {
    (void)g_vfs.mounts.SetMountAvailable(token.service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  for (OpenTokenState& open : g_open_tokens) {
    if (open.occupied && open.service == token.service &&
        open.mount_instance == token.mount_instance &&
        open.object == token.object) {
      open.revision = result.revision;
    }
  }
  uint32_t result_length = 0;
  status = ooos::module::EncodeVfsObjectMutationResult(
      result.revision, token.size, g_object_reply_payload,
      sizeof(g_object_reply_payload), &result_length);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  reply->payload = g_object_reply_payload;
  reply->payload_length = result_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectReadRange(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectReadRangeRequest range{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectReadRangeRequest(
          request.payload, request.payload_length, &range);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  const int slot = FindOpenToken(range.token);
  if (slot < 0 || g_open_tokens[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  const OpenTokenState& token = g_open_tokens[slot];
  ooos::MountInfo mount{};
  if (!CurrentTokenMount(token, &mount))
    return ooos::module::VfsObjectStatus::kInvalidMount;
  uint64_t driver_transaction_id = 0;
  status = ResolveDriverTransaction(sender, request.transaction_id,
                                    token.service, token.mount_instance,
                                    &driver_transaction_id);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (!HasEffectiveObjectPermission(
          sender, mount, token.object, ooos::module::kVfsNeedsRead,
          driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }
  if (range.offset > token.size)
    return ooos::module::VfsObjectStatus::kInvalidRequest;

  uint32_t remaining = range.length;
  if (remaining > token.size - range.offset)
    remaining = static_cast<uint32_t>(token.size - range.offset);
  uint32_t copied = 0;
  while (copied < remaining) {
    if (mount.protocol_version == ooos::kFilesystemProtocolVersion2) {
      const uint32_t chunk =
          remaining - copied > ooos::module::kFilesystemV2MaximumRangeBytes
              ? ooos::module::kFilesystemV2MaximumRangeBytes
              : remaining - copied;
      uint8_t payload[
          ooos::module::kFilesystemV2ReadRangeLengthBytes]{};
      uint16_t payload_length = 0;
      if (ooos::module::EncodeFilesystemV2ReadRangeLength(
              static_cast<uint16_t>(chunk), payload, sizeof(payload),
              &payload_length) !=
          ooos::module::FilesystemV2CodecStatus::kOk) {
        return ooos::module::VfsObjectStatus::kInvalidRequest;
      }
      ooos::module::FilesystemV2Request read{};
      read.request_id = request.request_id + copied;
      read.operation = ooos::module::FilesystemV2Operation::kReadRange;
      read.mount_instance = token.mount_instance;
      read.transaction_id = driver_transaction_id;
      read.object_id = token.object;
      read.offset = range.offset + copied;
      read.payload = payload;
      read.payload_length = payload_length;
      ooos::module::FilesystemV2Reply part{};
      if (!FilesystemV2Call(token.service, read, &part))
        return ooos::module::VfsObjectStatus::kIoError;
      if (part.status != ooos::module::FilesystemV2Status::kOk)
        return ooos::module::VfsObjectStatus::kIoError;
      if (part.object_id != token.object || part.payload_length != chunk) {
        return ooos::module::VfsObjectStatus::kIoError;
      }
      for (uint32_t index = 0; index < chunk; ++index)
        g_range_reply_payload[copied + index] = part.payload[index];
      copied += chunk;
      continue;
    }
    const uint32_t chunk =
        remaining - copied > ooos::module::kFilesystemMaximumDataBytes
            ? ooos::module::kFilesystemMaximumDataBytes
            : remaining - copied;
    const uint64_t file_offset = range.offset + copied;
    if (file_offset > UINT32_MAX)
      return ooos::module::VfsObjectStatus::kInvalidRequest;
    ooos::module::FilesystemRequest read{};
    read.request_id = request.request_id + copied;
    read.operation = ooos::module::FilesystemOperation::kRead;
    read.mount_instance = token.mount_instance;
    read.object = token.object;
    read.offset = static_cast<uint32_t>(file_offset);
    read.maximum_result_length = chunk;
    ooos::module::FilesystemReply part{};
    if (!FilesystemCall(token.service, read, &part))
      return ooos::module::VfsObjectStatus::kIoError;
    if (part.status != ooos::module::FilesystemStatus::kOk)
      return MapFilesystemStatus(part.status);
    if (part.object != token.object || part.data_length > chunk ||
        part.total_length != token.size) {
      return ooos::module::VfsObjectStatus::kIoError;
    }
    for (uint32_t index = 0; index < part.data_length; ++index)
      g_range_reply_payload[copied + index] = part.data[index];
    copied += part.data_length;
    if (part.data_length < chunk) break;
  }
  reply->payload = g_range_reply_payload;
  reply->payload_length = copied;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectMove(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply*) {
  ooos::module::VfsObjectMoveRequest move{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectMoveRequest(
          request.payload, request.payload_length, &move);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (!g_vfs.folders.IsValid(move.source_folder_id) ||
      !g_vfs.folders.IsValid(move.destination_folder_id)) {
    return ooos::module::VfsObjectStatus::kNotFound;
  }

  char source_name[ooos::module::kVfsObjectMaximumComponentBytes + 1]{};
  char destination_name[ooos::module::kVfsObjectMaximumComponentBytes + 1]{};
  for (uint32_t index = 0; index < move.source_name_length; ++index)
    source_name[index] = move.source_name[index];
  for (uint32_t index = 0; index < move.destination_name_length; ++index)
    destination_name[index] = move.destination_name[index];

  ooos::MountInfo source_mount{};
  ooos::MountInfo destination_mount{};
  const ooos::ServiceStatus source_route =
      FindMount(move.source_folder_id, &source_mount);
  const ooos::ServiceStatus destination_route =
      FindMount(move.destination_folder_id, &destination_mount);
  if (source_route == ooos::ServiceStatus::kInvalidMount ||
      destination_route == ooos::ServiceStatus::kInvalidMount) {
    return ooos::module::VfsObjectStatus::kInvalidMount;
  }
  if (request.transaction_id != 0 &&
      (source_route != ooos::ServiceStatus::kOk ||
       destination_route != ooos::ServiceStatus::kOk)) {
    return ooos::module::VfsObjectStatus::kInvalidMount;
  }

  if (source_route == ooos::ServiceStatus::kNotFound &&
      destination_route == ooos::ServiceStatus::kNotFound) {
    ooos::FolderId child = 0;
    const ooos::ServiceStatus found =
        g_vfs.folders.Lookup(move.source_folder_id, source_name, &child);
    if (found != ooos::ServiceStatus::kOk)
      return MapFolderStatus(found);
    if (HasMountedDescendant(child))
      return ooos::module::VfsObjectStatus::kInvalidMount;
    g_vfs.staged_folders = g_vfs.folders;
    const ooos::ServiceStatus moved = g_vfs.staged_folders.Move(
        child, move.destination_folder_id, destination_name);
    if (moved != ooos::ServiceStatus::kOk) return MapFolderStatus(moved);
    g_vfs.folders = g_vfs.staged_folders;
    return ooos::module::VfsObjectStatus::kOk;
  }
  if (source_route != ooos::ServiceStatus::kOk ||
      destination_route != ooos::ServiceStatus::kOk ||
      source_mount.filesystem_service != destination_mount.filesystem_service ||
      source_mount.instance_id != destination_mount.instance_id) {
    return ooos::module::VfsObjectStatus::kInvalidMount;
  }
  if (source_mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kReadOnly;
  uint64_t driver_transaction_id = 0;
  status = ResolveDriverTransaction(sender, request.transaction_id,
                                    source_mount.filesystem_service,
                                    source_mount.instance_id,
                                    &driver_transaction_id);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;

  uint64_t source_parent = 0;
  uint64_t destination_parent = 0;
  if (!GetV2FolderObject(source_mount, move.source_folder_id,
                         &source_parent) ||
      !GetV2FolderObject(source_mount, move.destination_folder_id,
                         &destination_parent)) {
    return ooos::module::VfsObjectStatus::kInvalidMount;
  }
  const uint8_t parent_permissions = ooos::module::kVfsNeedsWrite |
                                     ooos::module::kVfsNeedsExecute;
  if (!HasEffectiveFolderPermission(sender, move.source_folder_id,
                                    parent_permissions,
                                    driver_transaction_id) ||
      !HasEffectiveFolderPermission(sender, move.destination_folder_id,
                                    parent_permissions,
                                    driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }

  uint8_t source_payload[ooos::module::kFilesystemV2MaximumComponentBytes + 1]{};
  uint16_t source_payload_length = 0;
  if (ooos::module::EncodeFilesystemV2ComponentPayload(
          reinterpret_cast<const uint8_t*>(move.source_name),
          move.source_name_length, source_payload, sizeof(source_payload),
          &source_payload_length) !=
      ooos::module::FilesystemV2CodecStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::module::FilesystemV2Request lookup{};
  lookup.request_id = request.request_id;
  lookup.operation = ooos::module::FilesystemV2Operation::kLookup;
  lookup.mount_instance = source_mount.instance_id;
  lookup.transaction_id = driver_transaction_id;
  lookup.parent_id = source_parent;
  lookup.payload = source_payload;
  lookup.payload_length = source_payload_length;
  ooos::module::FilesystemV2Reply found{};
  if (!FilesystemV2Call(source_mount.filesystem_service, lookup, &found)) {
    (void)g_vfs.mounts.SetMountAvailable(source_mount.filesystem_service,
                                         false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  if (found.status != ooos::module::FilesystemV2Status::kOk)
    return MapFilesystemV2Status(found.status);
  if (found.object_id == 0 || found.revision == 0 ||
      found.entry_type == ooos::module::FilesystemV2EntryType::kNone) {
    (void)g_vfs.mounts.SetMountAvailable(source_mount.filesystem_service,
                                         false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  if (request.transaction_id != 0 &&
      found.entry_type == ooos::module::FilesystemV2EntryType::kDirectory) {
    return ooos::module::VfsObjectStatus::kUnsupported;
  }
  if (!HasEffectiveObjectPermission(sender, source_mount, found.object_id,
                                    ooos::module::kVfsNeedsWrite,
                                    driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }

  g_vfs.staged_folders = g_vfs.folders;
  ooos::FolderId child = 0;
  bool needs_identity = false;
  ooos::ServiceStatus cached =
      g_vfs.staged_folders.Lookup(move.source_folder_id, source_name, &child);
  if (found.entry_type == ooos::module::FilesystemV2EntryType::kDirectory) {
    if (cached == ooos::ServiceStatus::kNotFound) {
      if (!HasFreeV2FolderIdentitySlot())
        return ooos::module::VfsObjectStatus::kTableFull;
      const ooos::ServiceStatus created = g_vfs.staged_folders.Create(
          move.source_folder_id, source_name, &child);
      if (created != ooos::ServiceStatus::kOk) return MapFolderStatus(created);
      needs_identity = true;
    } else if (cached != ooos::ServiceStatus::kOk) {
      return MapFolderStatus(cached);
    }
    if (HasMountedDescendant(child))
      return ooos::module::VfsObjectStatus::kInvalidMount;
    const ooos::ServiceStatus staged = g_vfs.staged_folders.Move(
        child, move.destination_folder_id, destination_name);
    if (staged != ooos::ServiceStatus::kOk) return MapFolderStatus(staged);
  } else if (cached == ooos::ServiceStatus::kOk) {
    return ooos::module::VfsObjectStatus::kConflict;
  }

  uint8_t move_payload[2 * (ooos::module::kFilesystemV2MaximumComponentBytes +
                             1) + sizeof(uint64_t)]{};
  uint16_t move_payload_length = 0;
  if (ooos::module::EncodeFilesystemV2MovePayload(
          reinterpret_cast<const uint8_t*>(move.source_name),
          move.source_name_length, destination_parent,
          reinterpret_cast<const uint8_t*>(move.destination_name),
          move.destination_name_length, move_payload, sizeof(move_payload),
          &move_payload_length) !=
      ooos::module::FilesystemV2CodecStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::module::FilesystemV2Request mutation{};
  mutation.request_id = request.request_id;
  mutation.operation = ooos::module::FilesystemV2Operation::kMove;
  mutation.mount_instance = source_mount.instance_id;
  mutation.transaction_id = driver_transaction_id;
  mutation.object_id = found.object_id;
  mutation.parent_id = source_parent;
  mutation.expected_revision = found.revision;
  mutation.payload = move_payload;
  mutation.payload_length = move_payload_length;
  ooos::module::FilesystemV2Reply result{};
  if (!FilesystemV2Call(source_mount.filesystem_service, mutation, &result)) {
    (void)g_vfs.mounts.SetMountAvailable(source_mount.filesystem_service,
                                         false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  status = MapFilesystemV2Status(result.status);
  if (status != ooos::module::VfsObjectStatus::kOk) {
    if (status == ooos::module::VfsObjectStatus::kOutcomeUnknown ||
        status == ooos::module::VfsObjectStatus::kIoError) {
      (void)g_vfs.mounts.SetMountAvailable(source_mount.filesystem_service,
                                           false);
    }
    return status;
  }
  if (result.object_id != found.object_id || result.revision < found.revision) {
    (void)g_vfs.mounts.SetMountAvailable(source_mount.filesystem_service,
                                         false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  if (found.entry_type == ooos::module::FilesystemV2EntryType::kDirectory) {
    if (needs_identity &&
        !SetV2FolderIdentity(source_mount, child, found.object_id)) {
      (void)g_vfs.mounts.SetMountAvailable(source_mount.filesystem_service,
                                           false);
      return ooos::module::VfsObjectStatus::kOutcomeUnknown;
    }
    g_vfs.folders = g_vfs.staged_folders;
  } else if (request.transaction_id != 0) {
    for (TransactionObjectState& object : g_transaction_objects) {
      if (!object.occupied ||
          object.transaction_token != request.transaction_id ||
          object.owner != sender || object.object != found.object_id) {
        continue;
      }
      object.parent_folder = move.destination_folder_id;
      object.name_length = move.destination_name_length;
      for (uint32_t index = 0; index < move.destination_name_length; ++index)
        object.name[index] = move.destination_name[index];
      object.revision = result.revision;
    }
  }
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectRemove(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply*) {
  ooos::module::VfsObjectComponentRequest component{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectComponentRequest(
          request.payload, request.payload_length, &component);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (!g_vfs.folders.IsValid(component.folder_id))
    return ooos::module::VfsObjectStatus::kNotFound;
  char name[ooos::module::kVfsObjectMaximumComponentBytes + 1]{};
  for (uint32_t index = 0; index < component.component_length; ++index)
    name[index] = component.component[index];

  ooos::MountInfo mount{};
  const ooos::ServiceStatus route = FindMount(component.folder_id, &mount);
  if (route == ooos::ServiceStatus::kInvalidMount)
    return ooos::module::VfsObjectStatus::kInvalidMount;
  if (route == ooos::ServiceStatus::kNotFound) {
    ooos::FolderId child = 0;
    const ooos::ServiceStatus found =
        g_vfs.folders.Lookup(component.folder_id, name, &child);
    if (found != ooos::ServiceStatus::kOk) return MapFolderStatus(found);
    if (HasMountedDescendant(child))
      return ooos::module::VfsObjectStatus::kInvalidMount;
    g_vfs.staged_folders = g_vfs.folders;
    const ooos::ServiceStatus removed = g_vfs.staged_folders.Remove(child);
    if (removed != ooos::ServiceStatus::kOk) return MapFolderStatus(removed);
    g_vfs.folders = g_vfs.staged_folders;
    return ooos::module::VfsObjectStatus::kOk;
  }
  if (route != ooos::ServiceStatus::kOk)
    return MapFolderStatus(route);
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kReadOnly;
  uint64_t driver_transaction_id = 0;
  status = ResolveDriverTransaction(sender, request.transaction_id,
                                    mount.filesystem_service,
                                    mount.instance_id,
                                    &driver_transaction_id);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;

  uint64_t parent_object = 0;
  if (!GetV2FolderObject(mount, component.folder_id, &parent_object))
    return ooos::module::VfsObjectStatus::kInvalidMount;
  const uint8_t parent_permissions = ooos::module::kVfsNeedsWrite |
                                     ooos::module::kVfsNeedsExecute;
  if (!HasEffectiveFolderPermission(sender, component.folder_id,
                                    parent_permissions,
                                    driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }
  uint8_t payload[ooos::module::kFilesystemV2MaximumComponentBytes + 1]{};
  uint16_t payload_length = 0;
  if (ooos::module::EncodeFilesystemV2ComponentPayload(
          reinterpret_cast<const uint8_t*>(component.component),
          component.component_length, payload, sizeof(payload),
          &payload_length) != ooos::module::FilesystemV2CodecStatus::kOk) {
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  }
  ooos::module::FilesystemV2Request lookup{};
  lookup.request_id = request.request_id;
  lookup.operation = ooos::module::FilesystemV2Operation::kLookup;
  lookup.mount_instance = mount.instance_id;
  lookup.transaction_id = driver_transaction_id;
  lookup.parent_id = parent_object;
  lookup.payload = payload;
  lookup.payload_length = payload_length;
  ooos::module::FilesystemV2Reply found{};
  if (!FilesystemV2Call(mount.filesystem_service, lookup, &found)) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  if (found.status != ooos::module::FilesystemV2Status::kOk)
    return MapFilesystemV2Status(found.status);
  if (found.object_id == 0 || found.revision == 0 ||
      found.entry_type == ooos::module::FilesystemV2EntryType::kNone) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  if (request.transaction_id != 0 &&
      found.entry_type == ooos::module::FilesystemV2EntryType::kDirectory) {
    return ooos::module::VfsObjectStatus::kUnsupported;
  }
  if (!HasEffectiveObjectPermission(sender, mount, found.object_id,
                                    ooos::module::kVfsNeedsWrite,
                                    driver_transaction_id)) {
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  }

  ooos::FolderId child = 0;
  const ooos::ServiceStatus cached =
      g_vfs.folders.Lookup(component.folder_id, name, &child);
  g_vfs.staged_folders = g_vfs.folders;
  if (found.entry_type == ooos::module::FilesystemV2EntryType::kDirectory &&
      cached == ooos::ServiceStatus::kOk) {
    if (HasMountedDescendant(child))
      return ooos::module::VfsObjectStatus::kInvalidMount;
    const ooos::ServiceStatus removed = g_vfs.staged_folders.Remove(child);
    if (removed != ooos::ServiceStatus::kOk) return MapFolderStatus(removed);
  } else if (found.entry_type == ooos::module::FilesystemV2EntryType::kFile &&
             cached == ooos::ServiceStatus::kOk) {
    return ooos::module::VfsObjectStatus::kConflict;
  } else if (cached != ooos::ServiceStatus::kNotFound &&
             cached != ooos::ServiceStatus::kOk) {
    return MapFolderStatus(cached);
  }

  ooos::module::FilesystemV2Request remove{};
  remove.request_id = request.request_id;
  remove.operation = ooos::module::FilesystemV2Operation::kRemove;
  remove.mount_instance = mount.instance_id;
  remove.transaction_id = driver_transaction_id;
  remove.object_id = found.object_id;
  remove.parent_id = parent_object;
  remove.expected_revision = found.revision;
  remove.payload = payload;
  remove.payload_length = payload_length;
  ooos::module::FilesystemV2Reply removed{};
  if (!FilesystemV2Call(mount.filesystem_service, remove, &removed)) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  status = MapFilesystemV2Status(removed.status);
  if (status != ooos::module::VfsObjectStatus::kOk) {
    if (status == ooos::module::VfsObjectStatus::kOutcomeUnknown ||
        status == ooos::module::VfsObjectStatus::kIoError) {
      (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    }
    return status;
  }
  if (found.entry_type == ooos::module::FilesystemV2EntryType::kDirectory) {
    for (V2FolderIdentityState& identity : g_v2_folder_identities) {
      if (identity.occupied && identity.service == mount.filesystem_service &&
          identity.mount_instance == mount.instance_id &&
          identity.folder == child) {
        identity = V2FolderIdentityState{};
      }
    }
    g_vfs.folders = g_vfs.staged_folders;
  } else {
    for (FileIdentityState& identity : g_file_identities) {
      if (identity.occupied && identity.service == mount.filesystem_service &&
          identity.mount_instance == mount.instance_id &&
          identity.object == found.object_id) {
        identity = FileIdentityState{};
      }
    }
    if (request.transaction_id != 0) {
      for (TransactionObjectState& object : g_transaction_objects) {
        if (object.occupied &&
            object.transaction_token == request.transaction_id &&
            object.owner == sender && object.object == found.object_id) {
          object = TransactionObjectState{};
        }
      }
    }
  }
  for (OpenTokenState& token : g_open_tokens) {
    if (token.occupied && token.service == mount.filesystem_service &&
        token.mount_instance == mount.instance_id &&
        token.object == found.object_id) {
      token = OpenTokenState{};
    }
  }
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectClose(
    uint64_t sender, const ooos::module::VfsObjectRequest& request) {
  ooos::module::VfsObjectTokenRequest token_request{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectTokenRequest(
          request.payload, request.payload_length, &token_request);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  const int slot = FindOpenToken(token_request.token);
  if (slot < 0 || g_open_tokens[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  g_open_tokens[slot] = OpenTokenState{};
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectList(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  ooos::module::VfsObjectListRequest list_request{};
  ooos::module::VfsObjectStatus status =
      ooos::module::DecodeVfsObjectListRequest(
          request.payload, request.payload_length, &list_request);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (!g_vfs.folders.IsValid(list_request.folder_id))
    return ooos::module::VfsObjectStatus::kNotFound;

  int cursor_slot = -1;
  ListCursorState cursor{};
  if (list_request.cursor_token == 0) {
    cursor_slot = FindFreeListCursor();
    if (cursor_slot < 0) return ooos::module::VfsObjectStatus::kTableFull;
    if (g_next_list_token == 0) return ooos::module::VfsObjectStatus::kTableFull;
    cursor.occupied = true;
    cursor.token = g_next_list_token++;
    cursor.owner = sender;
    cursor.folder = list_request.folder_id;
    ooos::MountInfo mount{};
    const ooos::ServiceStatus mounted = FindMount(cursor.folder, &mount);
    if (mounted == ooos::ServiceStatus::kOk) {
      cursor.mounted = true;
      cursor.service = mount.filesystem_service;
      cursor.mount_instance = mount.instance_id;
    } else if (mounted != ooos::ServiceStatus::kNotFound) {
      return MapFolderStatus(mounted);
    }
  } else {
    cursor_slot = FindListCursor(list_request.cursor_token);
    if (cursor_slot < 0) return ooos::module::VfsObjectStatus::kStaleToken;
    cursor = g_list_cursors[cursor_slot];
    if (cursor.owner != sender || cursor.folder != list_request.folder_id)
      return ooos::module::VfsObjectStatus::kStaleToken;
    ooos::MountInfo mount{};
    const ooos::ServiceStatus mounted = FindMount(cursor.folder, &mount);
    if (cursor.mounted) {
      if (mounted != ooos::ServiceStatus::kOk ||
          mount.filesystem_service != cursor.service ||
          mount.instance_id != cursor.mount_instance) {
        return ooos::module::VfsObjectStatus::kStaleToken;
      }
    } else if (mounted != ooos::ServiceStatus::kNotFound) {
      return mounted == ooos::ServiceStatus::kInvalidMount
                 ? ooos::module::VfsObjectStatus::kInvalidMount
                 : ooos::module::VfsObjectStatus::kStaleToken;
    }
  }

  g_vfs.staged_folders = g_vfs.folders;
  uint32_t payload_length = ooos::module::kVfsObjectListResultHeaderBytes;
  uint32_t entry_count = 0;
  bool done = false;
  if (cursor.mounted) {
    ooos::MountInfo mount{};
    const ooos::ServiceStatus mount_status = FindMount(cursor.folder, &mount);
    if (mount_status != ooos::ServiceStatus::kOk)
      return MapFolderStatus(mount_status);
    if (mount.protocol_version == ooos::kFilesystemProtocolVersion2) {
      uint64_t parent_object = 0;
      if (!GetV2FolderObject(mount, cursor.folder, &parent_object))
        return ooos::module::VfsObjectStatus::kInvalidMount;
      const uint8_t required = ooos::module::kVfsNeedsRead |
                               ooos::module::kVfsNeedsExecute;
      if (!HasEffectiveFolderPermission(sender, cursor.folder, required)) {
        return ooos::module::VfsObjectStatus::kPermissionDenied;
      }
      while (entry_count < list_request.maximum_entries) {
        const uint16_t requested_entries = static_cast<uint16_t>(
            list_request.maximum_entries - entry_count);
        uint8_t limit_payload[2]{};
        uint16_t limit_length = 0;
        if (ooos::module::EncodeFilesystemV2EnumerationLimit(
                requested_entries, limit_payload, sizeof(limit_payload),
                &limit_length) !=
            ooos::module::FilesystemV2CodecStatus::kOk) {
          return ooos::module::VfsObjectStatus::kInvalidRequest;
        }
        ooos::module::FilesystemV2Request enumerate{};
        enumerate.request_id = request.request_id + entry_count;
        enumerate.operation = ooos::module::FilesystemV2Operation::kEnumerate;
        enumerate.mount_instance = cursor.mount_instance;
        enumerate.parent_id = parent_object;
        enumerate.offset = cursor.filesystem_cursor;
        enumerate.payload = limit_payload;
        enumerate.payload_length = limit_length;
        ooos::module::FilesystemV2Reply page{};
        if (!FilesystemV2Call(cursor.service, enumerate, &page))
          return ooos::module::VfsObjectStatus::kIoError;
        if (page.status == ooos::module::FilesystemV2Status::kEnd) {
          done = true;
          break;
        }
        if (page.status != ooos::module::FilesystemV2Status::kOk ||
            page.cursor <= cursor.filesystem_cursor) {
          return ooos::module::VfsObjectStatus::kIoError;
        }
        ooos::module::FilesystemV2DirectoryEntryView
            entries[ooos::module::kFilesystemV2MaximumEnumeratedEntries]{};
        uint16_t page_entry_count = 0;
        if (ooos::module::DecodeFilesystemV2DirectoryPage(
                page.payload, page.payload_length, entries,
                ooos::module::kFilesystemV2MaximumEnumeratedEntries,
                &page_entry_count) !=
                ooos::module::FilesystemV2CodecStatus::kOk ||
            page_entry_count == 0 || page_entry_count > requested_entries) {
          return ooos::module::VfsObjectStatus::kIoError;
        }
        for (uint16_t index = 0; index < page_entry_count; ++index) {
          const auto& entry = entries[index];
          if (entry.object_id == 0 || entry.revision == 0)
            return ooos::module::VfsObjectStatus::kIoError;
          uint64_t identity = 0;
          uint64_t size = entry.logical_size;
          uint8_t kind = static_cast<uint8_t>(
              ooos::module::VfsObjectTargetKind::kFile);
          ooos::FolderId child = 0;
          if (entry.type == ooos::module::FilesystemV2EntryType::kDirectory) {
            char name[ooos::module::kVfsObjectMaximumComponentBytes + 1]{};
            for (uint32_t name_index = 0; name_index < entry.name_length;
                 ++name_index) {
              name[name_index] = static_cast<char>(entry.name[name_index]);
            }
            ooos::ServiceStatus child_status =
                g_vfs.staged_folders.Lookup(cursor.folder, name, &child);
            if (child_status == ooos::ServiceStatus::kNotFound) {
              child_status = g_vfs.staged_folders.Create(cursor.folder, name,
                                                         &child);
            }
            if (child_status != ooos::ServiceStatus::kOk)
              return MapFolderStatus(child_status);
            identity = child;
            size = 0;
            kind = static_cast<uint8_t>(
                ooos::module::VfsObjectTargetKind::kDirectory);
          } else if (entry.type ==
                     ooos::module::FilesystemV2EntryType::kFile) {
            status = GetFileIdentity(mount, entry.object_id,
                                     entry.logical_size, &identity);
            if (status != ooos::module::VfsObjectStatus::kOk) return status;
          } else {
            return ooos::module::VfsObjectStatus::kIoError;
          }
          if (!AppendListEntry(&payload_length, kind, identity, size,
                               reinterpret_cast<const char*>(entry.name),
                               entry.name_length)) {
            return ooos::module::VfsObjectStatus::kNoSpace;
          }
          if (entry.type == ooos::module::FilesystemV2EntryType::kDirectory &&
              !SetV2FolderIdentity(mount, child, entry.object_id)) {
            return ooos::module::VfsObjectStatus::kTableFull;
          }
          ++entry_count;
        }
        cursor.filesystem_cursor = page.cursor;
      }
    } else {
      char path[ooos::kMaximumFolderPath + 1]{};
      uint32_t path_length = 0;
      if (g_vfs.folders.RelativePath(mount.folder, cursor.folder, path,
                                     sizeof(path), &path_length) !=
          ooos::ServiceStatus::kOk) {
        return ooos::module::VfsObjectStatus::kInvalidMount;
      }
      while (entry_count < list_request.maximum_entries) {
      ooos::module::FilesystemRequest enumerate{};
      enumerate.request_id = request.request_id + entry_count;
      enumerate.operation = ooos::module::FilesystemOperation::kEnumerate;
      enumerate.mount_instance = cursor.mount_instance;
      enumerate.offset = cursor.filesystem_cursor;
      enumerate.path_length = path_length;
      for (uint32_t index = 0; index < path_length; ++index)
        enumerate.path[index] = path[index];
      ooos::module::FilesystemReply entry{};
      if (!FilesystemCall(cursor.service, enumerate, &entry))
        return ooos::module::VfsObjectStatus::kIoError;
      if (entry.status == ooos::module::FilesystemStatus::kEnd) {
        done = true;
        break;
      }
      if (entry.status != ooos::module::FilesystemStatus::kOk)
        return MapFilesystemStatus(entry.status);
      if (entry.cursor <= cursor.filesystem_cursor || entry.name_length == 0 ||
          entry.name_length > ooos::module::kVfsObjectMaximumComponentBytes ||
          (entry.entry_type != ooos::module::FilesystemEntryType::kDirectory &&
           entry.entry_type != ooos::module::FilesystemEntryType::kFile)) {
        return ooos::module::VfsObjectStatus::kIoError;
      }
      cursor.filesystem_cursor = entry.cursor;
      uint64_t identity = 0;
      uint8_t kind = static_cast<uint8_t>(ooos::module::VfsObjectTargetKind::kFile);
      uint64_t size = entry.total_length;
      if (entry.entry_type == ooos::module::FilesystemEntryType::kDirectory) {
        char name[ooos::module::kVfsObjectMaximumComponentBytes + 1]{};
        for (uint32_t index = 0; index < entry.name_length; ++index)
          name[index] = entry.name[index];
        ooos::FolderId child = 0;
        ooos::ServiceStatus lookup =
            g_vfs.staged_folders.Lookup(cursor.folder, name, &child);
        if (lookup == ooos::ServiceStatus::kNotFound) {
          lookup = g_vfs.staged_folders.Create(cursor.folder, name, &child);
        }
        if (lookup != ooos::ServiceStatus::kOk)
          return MapFolderStatus(lookup);
        identity = child;
        kind = static_cast<uint8_t>(
            ooos::module::VfsObjectTargetKind::kDirectory);
        size = 0;
      }
      if (!AppendListEntry(&payload_length, kind, identity, size, entry.name,
                           entry.name_length)) {
        return ooos::module::VfsObjectStatus::kNoSpace;
      }
      ++entry_count;
      }
    }
  } else {
    while (entry_count < list_request.maximum_entries) {
      ooos::FolderId child = 0;
      char name[ooos::module::kVfsObjectMaximumComponentBytes + 1]{};
      uint32_t name_length = 0;
      const ooos::ServiceStatus child_status = g_vfs.staged_folders.ChildAt(
          cursor.folder, cursor.child_index, &child, name, sizeof(name),
          &name_length);
      if (child_status == ooos::ServiceStatus::kNotFound) {
        done = true;
        break;
      }
      if (child_status != ooos::ServiceStatus::kOk)
        return MapFolderStatus(child_status);
      if (!AppendListEntry(
              &payload_length,
              static_cast<uint8_t>(ooos::module::VfsObjectTargetKind::kDirectory),
              child, 0, name, name_length)) {
        return ooos::module::VfsObjectStatus::kNoSpace;
      }
      ++cursor.child_index;
      ++entry_count;
    }
  }

  if (entry_count == list_request.maximum_entries) done = false;
  const uint64_t next_token = done ? 0 : cursor.token;
  ooos::wire::Write16(g_object_reply_payload, entry_count);
  ooos::wire::Write64(g_object_reply_payload + 2, next_token);
  g_vfs.folders = g_vfs.staged_folders;
  if (done) {
    g_list_cursors[cursor_slot] = ListCursorState{};
  } else {
    g_list_cursors[cursor_slot] = cursor;
  }
  reply->payload = g_object_reply_payload;
  reply->payload_length = payload_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectCloseList(
    uint64_t sender, const ooos::module::VfsObjectRequest& request) {
  ooos::module::VfsObjectTokenRequest token_request{};
  const ooos::module::VfsObjectStatus decoded =
      ooos::module::DecodeVfsObjectTokenRequest(
          request.payload, request.payload_length, &token_request);
  if (decoded != ooos::module::VfsObjectStatus::kOk) return decoded;
  const int slot = FindListCursor(token_request.token);
  if (slot < 0 || g_list_cursors[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  g_list_cursors[slot] = ListCursorState{};
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectBegin(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  if (request.transaction_id != 0)
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  ooos::module::VfsObjectBeginRequest begin{};
  const auto decoded = ooos::module::DecodeVfsObjectBeginRequest(
      request.payload, request.payload_length, &begin);
  if (decoded != ooos::module::VfsObjectStatus::kOk) return decoded;
  if (!g_vfs.folders.IsValid(begin.folder_id))
    return ooos::module::VfsObjectStatus::kNotFound;

  ooos::MountInfo mount{};
  const ooos::ServiceStatus routed = FindMount(begin.folder_id, &mount);
  if (routed != ooos::ServiceStatus::kOk)
    return routed == ooos::ServiceStatus::kNotFound
               ? ooos::module::VfsObjectStatus::kReadOnly
               : MapFolderStatus(routed);
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kReadOnly;
  if (HasTransactionForMount(mount.filesystem_service, mount.instance_id)) {
    return ooos::module::VfsObjectStatus::kConflict;
  }
  const uint8_t permissions = ooos::module::kVfsNeedsWrite |
                              ooos::module::kVfsNeedsExecute;
  if (!HasEffectiveFolderPermission(sender, begin.folder_id, permissions))
    return ooos::module::VfsObjectStatus::kPermissionDenied;
  const int slot = FindFreeTransaction();
  if (slot < 0 || g_next_transaction_token == 0)
    return ooos::module::VfsObjectStatus::kTableFull;

  ooos::module::FilesystemV2Request driver_request{};
  driver_request.request_id = request.request_id;
  driver_request.operation = ooos::module::FilesystemV2Operation::kBegin;
  driver_request.mount_instance = mount.instance_id;
  driver_request.payload = begin.save_id;
  driver_request.payload_length = ooos::module::kVfsObjectSaveIdBytes;
  ooos::module::FilesystemV2Reply driver_reply{};
  if (!FilesystemV2Call(mount.filesystem_service, driver_request,
                        &driver_reply)) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  const auto status = MapFilesystemV2Status(driver_reply.status);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (driver_reply.transaction_id == 0) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }

  uint64_t token = g_next_transaction_token;
  if (g_next_transaction_token == UINT64_MAX)
    g_next_transaction_token = 0;
  else
    ++g_next_transaction_token;
  TransactionState& transaction = g_transactions[slot];
  transaction = TransactionState{true, token, sender, mount.folder,
                                 mount.filesystem_service, mount.instance_id,
                                 driver_reply.transaction_id, {}, {}};
  for (uint32_t index = 0;
       index < ooos::module::kVfsObjectSaveIdBytes; ++index) {
    transaction.save_id[index] = begin.save_id[index];
  }
  const ooos::RequestFingerprint initial_fingerprint =
      ooos::EmptyRequestFingerprint();
  ooos::wire::Write64(transaction.fingerprint, initial_fingerprint.first);
  ooos::wire::Write64(transaction.fingerprint + sizeof(uint64_t),
                      initial_fingerprint.second);
  uint32_t payload_length = 0;
  const auto encoded = ooos::module::EncodeVfsObjectTransactionResult(
      token, g_object_reply_payload, sizeof(g_object_reply_payload),
      &payload_length);
  if (encoded != ooos::module::VfsObjectStatus::kOk) {
    // The token table is already installed and the driver transaction has
    // begun, so make the route unavailable rather than orphaning a writer.
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    transaction = TransactionState{};
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  reply->payload = g_object_reply_payload;
  reply->payload_length = payload_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectQuerySave(
    const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply) {
  if (request.transaction_id != 0 || reply == nullptr)
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  ooos::module::VfsObjectBeginRequest query{};
  const auto decoded = ooos::module::DecodeVfsObjectBeginRequest(
      request.payload, request.payload_length, &query);
  if (decoded != ooos::module::VfsObjectStatus::kOk)
    return decoded;
  if (!g_vfs.folders.IsValid(query.folder_id))
    return ooos::module::VfsObjectStatus::kNotFound;
  ooos::MountInfo mount{};
  const ooos::ServiceStatus routed = FindMount(query.folder_id, &mount);
  if (routed != ooos::ServiceStatus::kOk)
    return routed == ooos::ServiceStatus::kNotFound
               ? ooos::module::VfsObjectStatus::kReadOnly
               : MapFolderStatus(routed);
  if (mount.protocol_version != ooos::kFilesystemProtocolVersion2)
    return ooos::module::VfsObjectStatus::kReadOnly;

  ooos::module::FilesystemV2Request driver_request{};
  driver_request.request_id = request.request_id;
  driver_request.operation = ooos::module::FilesystemV2Operation::kQuerySave;
  driver_request.mount_instance = mount.instance_id;
  driver_request.payload = query.save_id;
  driver_request.payload_length = ooos::module::kFilesystemV2SaveIdBytes;
  ooos::module::FilesystemV2Reply driver_reply{};
  if (!FilesystemV2Call(mount.filesystem_service, driver_request,
                        &driver_reply)) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  const auto status = MapFilesystemV2Status(driver_reply.status);
  if (status != ooos::module::VfsObjectStatus::kOk) return status;
  if (driver_reply.payload_length !=
          ooos::module::kFilesystemV2SaveReceiptBytes ||
      driver_reply.payload == nullptr ||
      (driver_reply.payload[ooos::module::kFilesystemV2RequestFingerprintBytes] !=
           static_cast<uint8_t>(
               ooos::module::FilesystemV2SaveOutcome::kCommitted) &&
       driver_reply.payload[ooos::module::kFilesystemV2RequestFingerprintBytes] !=
           static_cast<uint8_t>(
               ooos::module::FilesystemV2SaveOutcome::kAborted))) {
    (void)g_vfs.mounts.SetMountAvailable(mount.filesystem_service, false);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  reply->payload = driver_reply.payload;
  reply->payload_length = driver_reply.payload_length;
  return ooos::module::VfsObjectStatus::kOk;
}

ooos::module::VfsObjectStatus HandleObjectFinishTransaction(
    uint64_t sender, const ooos::module::VfsObjectRequest& request) {
  if (request.transaction_id == 0 || request.payload_length != 0)
    return ooos::module::VfsObjectStatus::kInvalidRequest;
  const int slot = FindTransaction(request.transaction_id);
  if (slot < 0 || g_transactions[slot].owner != sender)
    return ooos::module::VfsObjectStatus::kStaleToken;
  TransactionState& transaction = g_transactions[slot];
  const ooos::ServiceId service = transaction.service;
  const uint32_t mount_instance = transaction.mount_instance;
  const bool aborting =
      request.operation == ooos::module::VfsObjectOperation::kAbort;
  ooos::module::FilesystemV2Request driver_request{};
  driver_request.request_id = request.request_id;
  driver_request.operation =
      request.operation == ooos::module::VfsObjectOperation::kCommit
          ? ooos::module::FilesystemV2Operation::kCommit
          : ooos::module::FilesystemV2Operation::kAbort;
  driver_request.mount_instance = transaction.mount_instance;
  driver_request.transaction_id = transaction.driver_transaction_id;
  driver_request.payload = transaction.fingerprint;
  driver_request.payload_length = sizeof(transaction.fingerprint);
  ooos::module::FilesystemV2Reply driver_reply{};
  if (!FilesystemV2Call(transaction.service, driver_request, &driver_reply)) {
    (void)g_vfs.mounts.SetMountAvailable(transaction.service, false);
    ClearTransactionObjects(transaction.token);
    transaction = TransactionState{};
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  if (driver_reply.transaction_id != transaction.driver_transaction_id) {
    (void)g_vfs.mounts.SetMountAvailable(transaction.service, false);
    ClearTransactionObjects(transaction.token);
    transaction = TransactionState{};
    if (aborting) InvalidateMountFileTokens(service, mount_instance);
    return ooos::module::VfsObjectStatus::kOutcomeUnknown;
  }
  const auto status = MapFilesystemV2Status(driver_reply.status);
  if (status == ooos::module::VfsObjectStatus::kIoError ||
      status == ooos::module::VfsObjectStatus::kOutcomeUnknown) {
    (void)g_vfs.mounts.SetMountAvailable(transaction.service, false);
  } else if (status != ooos::module::VfsObjectStatus::kOk) {
    // Definitive admission/conflict errors leave OOFS's transaction active.
    // Keep the client token so it can retry or abort that staged state.
    return status;
  }
  ClearTransactionObjects(transaction.token);
  transaction = TransactionState{};
  if (aborting) InvalidateMountFileTokens(service, mount_instance);
  return status;
}

ooos::module::VfsObjectStatus HandleObjectOperationImpl(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply, void*) {
  if (request.transaction_id != 0 &&
      request.operation != ooos::module::VfsObjectOperation::kSet &&
      request.operation != ooos::module::VfsObjectOperation::kWriteRange &&
      request.operation != ooos::module::VfsObjectOperation::kResize &&
      request.operation != ooos::module::VfsObjectOperation::kCreateFile &&
      request.operation != ooos::module::VfsObjectOperation::kOpen &&
      request.operation != ooos::module::VfsObjectOperation::kLookup &&
      request.operation != ooos::module::VfsObjectOperation::kDescribe &&
      request.operation != ooos::module::VfsObjectOperation::kGet &&
      request.operation != ooos::module::VfsObjectOperation::kReadRange &&
      request.operation != ooos::module::VfsObjectOperation::kMove &&
      request.operation != ooos::module::VfsObjectOperation::kRemove &&
      request.operation != ooos::module::VfsObjectOperation::kClose &&
      request.operation != ooos::module::VfsObjectOperation::kCloseList &&
      request.operation != ooos::module::VfsObjectOperation::kCommit &&
      request.operation != ooos::module::VfsObjectOperation::kAbort &&
      request.operation != ooos::module::VfsObjectOperation::kQuerySave) {
    return ooos::module::VfsObjectStatus::kUnsupported;
  }
  switch (request.operation) {
    case ooos::module::VfsObjectOperation::kLookup:
      return HandleObjectLookup(sender, request, reply);
    case ooos::module::VfsObjectOperation::kList:
      return HandleObjectList(sender, request, reply);
    case ooos::module::VfsObjectOperation::kCreateDirectory:
      return HandleObjectCreateDirectory(sender, request, reply);
    case ooos::module::VfsObjectOperation::kCreateFile:
      return HandleObjectCreateFile(sender, request, reply);
    case ooos::module::VfsObjectOperation::kOpen:
      return HandleObjectOpen(sender, request, reply);
    case ooos::module::VfsObjectOperation::kDescribe:
      return HandleObjectDescribe(sender, request, reply);
    case ooos::module::VfsObjectOperation::kGet:
      return HandleObjectGet(sender, request, reply);
    case ooos::module::VfsObjectOperation::kSet:
      return HandleObjectSet(sender, request, reply);
    case ooos::module::VfsObjectOperation::kSetPermissions:
      return HandleObjectSetPermissions(sender, request, reply);
    case ooos::module::VfsObjectOperation::kReadRange:
      return HandleObjectReadRange(sender, request, reply);
    case ooos::module::VfsObjectOperation::kWriteRange:
    case ooos::module::VfsObjectOperation::kResize:
      return HandleObjectMutation(sender, request, reply);
    case ooos::module::VfsObjectOperation::kMove:
      return HandleObjectMove(sender, request, reply);
    case ooos::module::VfsObjectOperation::kRemove:
      return HandleObjectRemove(sender, request, reply);
    case ooos::module::VfsObjectOperation::kBegin:
      return HandleObjectBegin(sender, request, reply);
    case ooos::module::VfsObjectOperation::kCommit:
    case ooos::module::VfsObjectOperation::kAbort:
      return HandleObjectFinishTransaction(sender, request);
    case ooos::module::VfsObjectOperation::kQuerySave:
      return HandleObjectQuerySave(request, reply);
    case ooos::module::VfsObjectOperation::kClose:
      return HandleObjectClose(sender, request);
    case ooos::module::VfsObjectOperation::kCloseList:
      return HandleObjectCloseList(sender, request);
    default:
      return ooos::module::VfsObjectStatus::kUnsupported;
  }
}

ooos::module::VfsObjectStatus HandleObjectOperation(
    uint64_t sender, const ooos::module::VfsObjectRequest& request,
    ooos::module::VfsObjectReply* reply, void* context) {
  const ooos::module::VfsObjectStatus status =
      HandleObjectOperationImpl(sender, request, reply, context);
  if (status == ooos::module::VfsObjectStatus::kOk &&
      request.transaction_id != 0 &&
      IsTransactionalMutation(request.operation)) {
    const int slot = FindTransaction(request.transaction_id);
    if (slot >= 0 && g_transactions[slot].owner == sender) {
      AddTransactionalRequestFingerprint(g_transactions[slot], request);
    }
  }
  return status;
}

void HandleKernelEventNotification(const uint8_t* bytes, uint32_t length,
                                   uint64_t sender) {
  ooos::core::KernelEventView wire_event{};
  if (sender != 1 || !ooos::core::DecodeKernelEvent(bytes, length,
                                                    &wire_event)) {
    return;
  }
  if (wire_event.kind ==
      ooos::core::KernelEventKind::kProcessCredentialsAvailable) {
    ooos::core::ProcessCredentialsAvailableEvent credentials;
    if (ooos::core::DecodeProcessCredentialsPayload(
            wire_event.payload, wire_event.payload_bytes, &credentials)) {
      (void)g_process_credentials.Store(credentials);
    }
    return;
  }
  if (wire_event.kind ==
      ooos::core::KernelEventKind::kFilesystemBindingAvailable) {
    ooos::core::FilesystemBindingAvailableEvent binding{};
    if (!ooos::core::DecodeFilesystemBindingPayload(
            wire_event.payload, wire_event.payload_bytes, &binding) ||
        (binding.protocol_version != 1 && binding.protocol_version != 2)) {
      return;
    }
    uint32_t send_handle = kInvalidHandle;
    uint64_t actual_owner = 0;
    if (Call(kOpenSendHandleWithOwner, binding.endpoint_id,
             reinterpret_cast<uint64_t>(&send_handle),
             reinterpret_cast<uint64_t>(&actual_owner)) != 0 ||
        actual_owner != binding.owner_process_id) {
      if (send_handle != kInvalidHandle) (void)Call(kClose, send_handle);
      return;
    }
    (void)Call(kClose, send_handle);
    for (uint32_t index = 0; index < kMaximumFilesystemBindings; ++index) {
      TrustedFilesystemBindingState& existing = g_filesystem_bindings[index];
      if (existing.occupied && existing.endpoint == binding.endpoint_id &&
          existing.owner == binding.owner_process_id) {
        existing.protocol_version = binding.protocol_version;
        existing.binding_id = binding.binding_id;
        return;
      }
    }
    for (uint32_t index = 0; index < kMaximumFilesystemBindings; ++index) {
      if (!g_filesystem_bindings[index].occupied) {
        g_filesystem_bindings[index] = TrustedFilesystemBindingState{
            true, binding.endpoint_id, binding.owner_process_id,
            binding.protocol_version, binding.binding_id};
        return;
      }
    }
    return;
  }
  if (wire_event.kind ==
      ooos::core::KernelEventKind::kBlockServiceBindingAvailable) {
    ooos::core::BlockServiceBindingAvailableEvent binding{};
    if (!ooos::core::DecodeBlockServiceBindingPayload(
            wire_event.payload, wire_event.payload_bytes, &binding) ||
        binding.protocol_version != 1) {
      return;
    }
    uint32_t send_handle = kInvalidHandle;
    uint64_t actual_owner = 0;
    if (Call(kOpenSendHandleWithOwner, binding.endpoint_id,
             reinterpret_cast<uint64_t>(&send_handle),
             reinterpret_cast<uint64_t>(&actual_owner)) != 0 ||
        actual_owner != binding.owner_process_id) {
      if (send_handle != kInvalidHandle) (void)Call(kClose, send_handle);
      return;
    }
    (void)Call(kClose, send_handle);
    for (uint32_t index = 0; index < kMaximumBlockServiceBindings; ++index) {
      TrustedBlockServiceBindingState& existing =
          g_block_service_bindings[index];
      if (!existing.occupied || existing.endpoint != binding.endpoint_id)
        continue;
      if (existing.owner == binding.owner_process_id &&
          existing.device_identity == binding.device_identity &&
          existing.binding_id == binding.binding_id &&
          existing.protocol_version == binding.protocol_version) {
        return;
      }
      return;
    }
    for (uint32_t index = 0; index < kMaximumBlockServiceBindings; ++index) {
      if (!g_block_service_bindings[index].occupied) {
        g_block_service_bindings[index] = TrustedBlockServiceBindingState{
            true, binding.endpoint_id, binding.owner_process_id,
            binding.protocol_version, binding.device_identity,
            binding.binding_id};
        return;
      }
    }
    return;
  }
  if (wire_event.kind != ooos::core::KernelEventKind::kProcessExited) return;
  ooos::core::ProcessExitedEvent event{};
  if (!ooos::core::DecodeProcessExitedPayload(wire_event.payload,
                                               wire_event.payload_bytes,
                                               &event)) {
    return;
  }
  (void)g_process_credentials.Remove(event.process_id);
  for (uint32_t index = 0; index < kMaximumOpenTokens; ++index) {
    if (g_open_tokens[index].occupied &&
        g_open_tokens[index].owner == event.process_id) {
      g_open_tokens[index] = OpenTokenState{};
    }
  }
  for (uint32_t index = 0; index < kMaximumTransactions; ++index) {
    if (g_transactions[index].occupied &&
        g_transactions[index].owner == event.process_id) {
      TransactionState& transaction = g_transactions[index];
      ooos::module::FilesystemV2Request abort{};
      abort.request_id = NextInternalRequestId();
      abort.operation = ooos::module::FilesystemV2Operation::kAbort;
      abort.mount_instance = transaction.mount_instance;
      abort.transaction_id = transaction.driver_transaction_id;
      ooos::module::FilesystemV2Reply aborted{};
      if (abort.request_id == 0 ||
          !FilesystemV2Call(transaction.service, abort, &aborted) ||
          aborted.status != ooos::module::FilesystemV2Status::kOk) {
        (void)g_vfs.mounts.SetMountAvailable(transaction.service, false);
      }
      ClearTransactionObjects(transaction.token);
      g_transactions[index] = TransactionState{};
    }
  }
  for (uint32_t index = 0; index < kMaximumListCursors; ++index) {
    if (g_list_cursors[index].occupied &&
        g_list_cursors[index].owner == event.process_id) {
      g_list_cursors[index] = ListCursorState{};
    }
  }
  for (uint32_t index = 0; index < kMaximumFilesystemHandles; ++index) {
    if (g_filesystem_handles[index].occupied &&
        g_filesystem_handles[index].owner == event.process_id) {
      (void)g_vfs.mounts.SetMountAvailable(
          g_filesystem_handles[index].service, false);
      (void)Call(kClose, g_filesystem_handles[index].send_handle);
      g_filesystem_handles[index] = FilesystemHandleState{};
    }
  }
  for (uint32_t index = 0; index < kMaximumFilesystemBindings; ++index) {
    if (g_filesystem_bindings[index].occupied &&
        g_filesystem_bindings[index].owner == event.process_id) {
      ClearV2FolderIdentitiesForService(g_filesystem_bindings[index].endpoint);
    }
  }
  for (uint32_t index = 0; index < kMaximumFilesystemBindings; ++index) {
    if (g_filesystem_bindings[index].occupied &&
        g_filesystem_bindings[index].owner == event.process_id) {
      g_filesystem_bindings[index] = TrustedFilesystemBindingState{};
    }
  }
  for (uint32_t index = 0; index < kMaximumBlockServiceBindings; ++index) {
    TrustedBlockServiceBindingState& binding =
        g_block_service_bindings[index];
    if (binding.occupied && binding.owner == event.process_id) {
      (void)g_vfs.mounts.SetBlockServiceAvailable(binding.endpoint, false);
      binding = TrustedBlockServiceBindingState{};
    }
  }
}

bool HandleObjectRequest(const uint8_t* input, uint32_t input_length,
                         uint8_t* output, uint32_t output_capacity,
                         uint32_t* output_length, uint64_t sender) {
  ooos::module::VfsObjectRequest request{};
  if (ooos::module::DecodeVfsObjectRequest(input, input_length, &request) !=
      ooos::module::VfsObjectProtocolStatus::kOk) {
    return false;
  }

  uint32_t reply_send = kInvalidHandle;
  uint64_t reply_owner = 0;
  if (Call(kOpenSendHandleWithOwner, request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send),
           reinterpret_cast<uint64_t>(&reply_owner)) != 0 ||
      reply_owner != sender) {
    if (reply_send != kInvalidHandle) (void)Call(kClose, reply_send);
    return false;
  }

  ooos::module::VfsObjectReply reply{};
  ooos::module::VfsObjectDispatchStatus dispatch =
      ooos::module::VfsObjectDispatchStatus::kOk;
  if (!g_permission_policy_loaded || !g_user_database_loaded ||
      g_process_credentials.Find(sender) == nullptr ||
      !HasEffectiveVfsPermissions(
          sender, ooos::module::RequiredPermissions(request.operation))) {
    reply.version = ooos::module::kVfsObjectProtocolVersion;
    reply.request_id = request.request_id;
    reply.status = ooos::module::VfsObjectStatus::kPermissionDenied;
    reply.payload_length = 0;
    reply.payload = nullptr;
  } else {
    dispatch = ooos::module::DispatchVfsObjectRequest(
        input, input_length, sender, reply_owner, HandleObjectOperation,
        nullptr, &reply);
  }
  const bool encoded =
      dispatch == ooos::module::VfsObjectDispatchStatus::kOk &&
      ooos::module::EncodeVfsObjectReply(reply, output, output_capacity,
                                         output_length) ==
          ooos::module::VfsObjectProtocolStatus::kOk;
  if (encoded)
    (void)Call(kSend, reply_send, reinterpret_cast<uint64_t>(output),
               *output_length);
  (void)Call(kClose, reply_send);
  return encoded;
}

const TrustedFilesystemBindingState* FindFilesystemBinding(
    uint32_t endpoint, uint16_t protocol_version) {
  for (const TrustedFilesystemBindingState& binding : g_filesystem_bindings) {
    if (binding.occupied && binding.endpoint == endpoint &&
        binding.protocol_version == protocol_version) {
      return &binding;
    }
  }
  return nullptr;
}

const TrustedFilesystemBindingState* FindAnyFilesystemBinding(
    uint32_t endpoint) {
  for (const TrustedFilesystemBindingState& binding : g_filesystem_bindings) {
    if (binding.occupied && binding.endpoint == endpoint) return &binding;
  }
  return nullptr;
}

const TrustedBlockServiceBindingState* FindBlockServiceBinding(
    uint32_t endpoint) {
  for (const TrustedBlockServiceBindingState& binding :
       g_block_service_bindings) {
    if (binding.occupied && binding.endpoint == endpoint &&
        binding.protocol_version == 1 && binding.device_identity != 0) {
      return &binding;
    }
  }
  return nullptr;
}

bool FilesystemCall(ooos::ServiceId service_endpoint,
                    const ooos::module::FilesystemRequest& request,
                    ooos::module::FilesystemReply* reply) {
  if (service_endpoint == 0 || reply == nullptr) return false;
  const TrustedFilesystemBindingState* binding =
      FindFilesystemBinding(service_endpoint,
                            ooos::kFilesystemProtocolVersion1);
  if (binding == nullptr) return false;
  uint32_t service_send = kInvalidHandle;
  uint64_t service_owner = 0;
  int handle_slot = -1;
  int free_slot = -1;
  for (uint32_t index = 0; index < kMaximumFilesystemHandles; ++index) {
    if (g_filesystem_handles[index].occupied &&
        g_filesystem_handles[index].service == service_endpoint) {
      handle_slot = static_cast<int>(index);
      break;
    }
    if (!g_filesystem_handles[index].occupied && free_slot < 0)
      free_slot = static_cast<int>(index);
  }
  if (handle_slot >= 0) {
    service_send = g_filesystem_handles[handle_slot].send_handle;
  } else {
    if (free_slot < 0 ||
        Call(kOpenSendHandleWithOwner, service_endpoint,
             reinterpret_cast<uint64_t>(&service_send),
             reinterpret_cast<uint64_t>(&service_owner)) != 0) {
      return false;
    }
    if (service_owner == 0 || service_owner != binding->owner) {
      if (service_send != kInvalidHandle) (void)Call(kClose, service_send);
      return false;
    }
    g_filesystem_handles[free_slot] =
        FilesystemHandleState{true, service_endpoint, service_send,
                              service_owner};
  }
  if (handle_slot >= 0) {
    service_owner = g_filesystem_handles[handle_slot].owner;
    if (service_owner != binding->owner) {
      (void)Call(kClose, service_send);
      g_filesystem_handles[handle_slot] = FilesystemHandleState{};
      return false;
    }
  }
  if (g_filesystem_reply_receive == kInvalidHandle &&
      Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&g_filesystem_reply_receive),
           reinterpret_cast<uint64_t>(&g_filesystem_reply_endpoint)) != 0) {
    g_filesystem_reply_receive = kInvalidHandle;
    g_filesystem_reply_endpoint = 0;
    return false;
  }

  ooos::module::FilesystemRequest outgoing = request;
  outgoing.version = ooos::module::kFilesystemProtocolVersion;
  outgoing.reply_endpoint = g_filesystem_reply_endpoint;
  uint8_t wire[ooos::module::kFilesystemMaximumMessageBytes]{};
  uint32_t wire_length = 0;
  const bool encoded = ooos::module::EncodeFilesystemRequest(
                           outgoing, wire, sizeof(wire), &wire_length) ==
                       ooos::module::FilesystemProtocolStatus::kOk;
  uint8_t response[ooos::module::kFilesystemReplyHeaderBytes +
                   ooos::module::kFilesystemMaximumName +
                   ooos::module::kFilesystemMaximumDataBytes]{};
  uint32_t response_length = 0;
  uint64_t response_sender = 0;
  const bool received = encoded &&
      Call(kSend, service_send, reinterpret_cast<uint64_t>(wire), wire_length) == 0 &&
      Call(kReceiveWithSender, g_filesystem_reply_receive,
           reinterpret_cast<uint64_t>(response),
           sizeof(response), reinterpret_cast<uint64_t>(&response_length),
           reinterpret_cast<uint64_t>(&response_sender)) == 0;
  const bool decoded = received &&
      response_sender == service_owner &&
      ooos::module::DecodeFilesystemReply(response, response_length, reply) ==
          ooos::module::FilesystemProtocolStatus::kOk &&
      reply->request_id == outgoing.request_id;
  return decoded;
}

void* AllocatePolicyDocument(void*, uint64_t size, uint64_t alignment) {
  if (size == 0 || alignment == 0 || (alignment & (alignment - 1)) != 0 ||
      alignment > alignof(max_align_t))
    return nullptr;
  return g_configuration_allocator.Allocate(size);
}

void ReleasePolicyDocument(void*, void* memory, uint64_t size, uint64_t) {
  if (memory != nullptr && size != 0)
    (void)g_configuration_allocator.Free(memory, size);
}

void ReleaseConfigurationBytes(uint8_t* bytes, uint32_t length) {
  if (bytes != nullptr && length != 0)
    (void)g_configuration_allocator.Free(bytes, length);
}

void ClearLoadedConfigurationDocuments() {
  const ooos::ValueAllocator allocator{nullptr, AllocatePolicyDocument,
                                       ReleasePolicyDocument};
  ooos::ReleaseValueDocument(allocator, &g_permission_document);
  ooos::ReleaseValueDocument(allocator, &g_user_database_document);
  g_permission_policy = ooos::PermissionPolicy{};
  g_permission_policy_loaded = false;
  g_user_database_loaded = false;
}

uint32_t NextInternalRequestId() {
  if (g_next_internal_request_id == UINT32_MAX) return 0;
  return g_next_internal_request_id++;
}

bool LoadPermissionPolicyFromMount(ooos::ServiceId service_endpoint,
                                   uint32_t mount_instance) {
  if (g_permission_policy_loaded) return true;
  uint8_t* bytes = nullptr;
  uint32_t length = 0;
  if (!ReadConfigurationFileFromMount(
          service_endpoint, mount_instance, kPermissionConfigurationName,
          sizeof(kPermissionConfigurationName) - 1, &bytes, &length))
    return false;
  const ooos::ValueAllocator allocator{nullptr, AllocatePolicyDocument,
                                       ReleasePolicyDocument};
  ooos::ValueDocument document{};
  const ooos::SerializationLimits limits{8, 512};
  const auto decode_status =
      ooos::DeserializeValue(bytes, length, allocator, &document, limits);
  ReleaseConfigurationBytes(bytes, length);
  if (decode_status != ooos::SerializationStatus::kOk)
    return false;
  ooos::PermissionPolicy policy{};
  if (!ooos::DecodePermissionPolicy(document.root, &policy)) {
    ooos::ReleaseValueDocument(allocator, &document);
    return false;
  }
  g_permission_document = document;
  g_permission_policy = policy;
  g_permission_policy_loaded = true;
  return true;
}

bool LookupConfigurationEntryFromV2Mount(
    ooos::ServiceId service_endpoint, uint32_t mount_instance,
    const char* name, uint32_t name_length,
    ooos::module::FilesystemV2Reply* reply) {
  if (name == nullptr || name_length == 0 || reply == nullptr ||
      name_length > ooos::module::kFilesystemV2MaximumComponentBytes)
    return false;
  uint8_t component[ooos::module::kFilesystemV2MaximumComponentBytes + 1]{};
  uint16_t component_length = 0;
  if (ooos::module::EncodeFilesystemV2ComponentPayload(
          reinterpret_cast<const uint8_t*>(name),
          static_cast<uint8_t>(name_length), component, sizeof(component),
          &component_length) != ooos::module::FilesystemV2CodecStatus::kOk)
    return false;
  ooos::module::FilesystemV2Request lookup{};
  lookup.request_id = NextInternalRequestId();
  lookup.operation = ooos::module::FilesystemV2Operation::kLookup;
  lookup.mount_instance = mount_instance;
  lookup.parent_id = 1;
  lookup.payload = component;
  lookup.payload_length = component_length;
  ooos::module::FilesystemV2Reply found{};
  if (lookup.request_id == 0 ||
      !FilesystemV2Call(service_endpoint, lookup, &found))
    return false;
  *reply = found;
  return true;
}

bool ReadConfigurationFileFromV2Mount(ooos::ServiceId service_endpoint,
                                      uint32_t mount_instance,
                                      const char* name, uint32_t name_length,
                                      uint8_t** output_bytes,
                                      uint32_t* output_length) {
  if (output_bytes == nullptr || output_length == nullptr) return false;
  *output_bytes = nullptr;
  *output_length = 0;
  ooos::module::FilesystemV2Reply found{};
  const bool lookup_completed = LookupConfigurationEntryFromV2Mount(
      service_endpoint, mount_instance, name, name_length, &found);
  if (!lookup_completed ||
      found.status != ooos::module::FilesystemV2Status::kOk ||
      found.entry_type != ooos::module::FilesystemV2EntryType::kFile ||
      found.object_id == 0 || found.logical_size == 0 ||
      found.logical_size > kMaximumConfigurationFileBytes)
    return false;

  auto* bytes = static_cast<uint8_t*>(
      g_configuration_allocator.Allocate(found.logical_size));
  if (bytes == nullptr) return false;
  uint32_t offset = 0;
  while (offset < found.logical_size) {
    const uint32_t remaining =
        static_cast<uint32_t>(found.logical_size - offset);
    const uint32_t requested =
        remaining < ooos::module::kFilesystemV2MaximumRangeBytes
            ? remaining
            : ooos::module::kFilesystemV2MaximumRangeBytes;
    uint8_t length_payload[
        ooos::module::kFilesystemV2ReadRangeLengthBytes]{};
    uint16_t length_payload_size = 0;
    if (ooos::module::EncodeFilesystemV2ReadRangeLength(
            requested, length_payload, sizeof(length_payload),
            &length_payload_size) !=
        ooos::module::FilesystemV2CodecStatus::kOk)
      break;
    ooos::module::FilesystemV2Request read{};
    read.request_id = NextInternalRequestId();
    read.operation = ooos::module::FilesystemV2Operation::kReadRange;
    read.mount_instance = mount_instance;
    read.object_id = found.object_id;
    read.offset = offset;
    read.payload = length_payload;
    read.payload_length = length_payload_size;
    ooos::module::FilesystemV2Reply part{};
    if (read.request_id == 0 ||
        !FilesystemV2Call(service_endpoint, read, &part))
      break;
    if (part.status != ooos::module::FilesystemV2Status::kOk ||
        part.payload == nullptr || part.payload_length == 0 ||
        part.payload_length > requested ||
        part.payload_length > found.logical_size - offset)
      break;
    for (uint32_t index = 0; index < part.payload_length; ++index)
      bytes[offset + index] = part.payload[index];
    offset += part.payload_length;
  }
  if (offset != found.logical_size) {
    ReleaseConfigurationBytes(bytes,
                              static_cast<uint32_t>(found.logical_size));
    return false;
  }
  *output_bytes = bytes;
  *output_length = offset;
  return true;
}

bool SeedConfigurationFile(ooos::ServiceId service_endpoint,
                           uint32_t mount_instance, const char* name,
                           uint32_t name_length) {
  uint8_t* seed_bytes = nullptr;
  uint32_t seed_length = 0;
  if (!ReadConfigurationFileFromMount(
          g_boot_erofs_service, g_boot_erofs_instance, name, name_length,
          &seed_bytes, &seed_length) ||
      seed_length == 0 ||
      seed_length > ooos::module::kFilesystemV2MaximumRangeBytes) {
    ReleaseConfigurationBytes(seed_bytes, seed_length);
    return false;
  }
  uint8_t component[ooos::module::kFilesystemV2MaximumComponentBytes + 9]{};
  uint16_t component_length = 0;
  if (ooos::module::EncodeFilesystemV2CreateObjectPayload(
          reinterpret_cast<const uint8_t*>(name),
          static_cast<uint8_t>(name_length), ooos::kRootUserId, component,
          sizeof(component), &component_length) !=
      ooos::module::FilesystemV2CodecStatus::kOk) {
    ReleaseConfigurationBytes(seed_bytes, seed_length);
    return false;
  }
  ooos::module::FilesystemV2Reply found{};
  if (!LookupConfigurationEntryFromV2Mount(
          service_endpoint, mount_instance, name, name_length, &found)) {
    ReleaseConfigurationBytes(seed_bytes, seed_length);
    return false;
  }
  bool created = false;
  if (found.status == ooos::module::FilesystemV2Status::kNotFound) {
    ooos::module::FilesystemV2Request create{};
    create.request_id = NextInternalRequestId();
    create.operation = ooos::module::FilesystemV2Operation::kCreateFile;
    create.mount_instance = mount_instance;
    create.parent_id = 1;
    create.payload = component;
    create.payload_length = component_length;
    if (create.request_id == 0 ||
        !FilesystemV2Call(service_endpoint, create, &found) ||
        found.status != ooos::module::FilesystemV2Status::kOk ||
        found.object_id == 0 || found.revision == 0) {
      ReleaseConfigurationBytes(seed_bytes, seed_length);
      return false;
    }
    created = true;
  }
  if (found.status != ooos::module::FilesystemV2Status::kOk ||
      found.entry_type != ooos::module::FilesystemV2EntryType::kFile ||
      found.object_id == 0) {
    ReleaseConfigurationBytes(seed_bytes, seed_length);
    return false;
  }
  if (!created && found.logical_size != 0) {
    ReleaseConfigurationBytes(seed_bytes, seed_length);
    return true;
  }
  if (found.revision == 0) {
    ReleaseConfigurationBytes(seed_bytes, seed_length);
    return false;
  }
  ooos::module::FilesystemV2Request write{};
  write.request_id = NextInternalRequestId();
  write.operation = ooos::module::FilesystemV2Operation::kWriteRange;
  write.mount_instance = mount_instance;
  write.object_id = found.object_id;
  write.expected_revision = found.revision;
  write.payload = seed_bytes;
  write.payload_length = static_cast<uint16_t>(seed_length);
  ooos::module::FilesystemV2Reply written{};
  const bool saved =
      write.request_id != 0 &&
      FilesystemV2Call(service_endpoint, write, &written) &&
      written.status == ooos::module::FilesystemV2Status::kOk &&
      written.logical_size == seed_length;
  ReleaseConfigurationBytes(seed_bytes, seed_length);
  return saved;
}

bool SeedWritableConfigurationMount(ooos::ServiceId service_endpoint,
                                    uint32_t mount_instance) {
  ClearLoadedConfigurationDocuments();
  if (!SeedConfigurationFile(service_endpoint, mount_instance,
                             kPermissionConfigurationName,
                             sizeof(kPermissionConfigurationName) - 1) ||
      !SeedConfigurationFile(service_endpoint, mount_instance,
                             kUserConfigurationName,
                              sizeof(kUserConfigurationName) - 1))
    return false;
  uint8_t* policy_bytes = nullptr;
  uint32_t policy_length = 0;
  if (!ReadConfigurationFileFromV2Mount(
          service_endpoint, mount_instance, kPermissionConfigurationName,
          sizeof(kPermissionConfigurationName) - 1,
          &policy_bytes, &policy_length))
    return false;
  const ooos::ValueAllocator allocator{nullptr, AllocatePolicyDocument,
                                       ReleasePolicyDocument};
  ooos::ValueDocument policy_document{};
  const ooos::SerializationLimits policy_limits{8, 512};
  const auto policy_decode = ooos::DeserializeValue(
      policy_bytes, policy_length, allocator, &policy_document, policy_limits);
  ReleaseConfigurationBytes(policy_bytes, policy_length);
  if (policy_decode != ooos::SerializationStatus::kOk)
    return false;
  ooos::PermissionPolicy policy{};
  if (!ooos::DecodePermissionPolicy(policy_document.root, &policy)) {
    ooos::ReleaseValueDocument(allocator, &policy_document);
    return false;
  }

  uint8_t* users_bytes = nullptr;
  uint32_t users_length = 0;
  if (!ReadConfigurationFileFromV2Mount(
          service_endpoint, mount_instance, kUserConfigurationName,
          sizeof(kUserConfigurationName) - 1,
          &users_bytes, &users_length)) {
    ooos::ReleaseValueDocument(allocator, &policy_document);
    return false;
  }
  ooos::ValueDocument users_document{};
  const ooos::SerializationLimits users_limits{8, 16384};
  const auto users_decode = ooos::DeserializeValue(
      users_bytes, users_length, allocator, &users_document, users_limits);
  ReleaseConfigurationBytes(users_bytes, users_length);
  if (users_decode != ooos::SerializationStatus::kOk) {
    ooos::ReleaseValueDocument(allocator, &policy_document);
    return false;
  }
  ooos::UserDatabaseSummary summary{};
  if (!ooos::ValidateUserDatabase(users_document.root, policy.order,
                                  &summary) ||
      summary.account_count == 0 ||
      summary.next_user_id <= ooos::kRootUserId) {
    ooos::ReleaseValueDocument(allocator, &users_document);
    ooos::ReleaseValueDocument(allocator, &policy_document);
    return false;
  }
  g_permission_document = policy_document;
  g_permission_policy = policy;
  g_permission_policy_loaded = true;
  g_user_database_document = users_document;
  g_user_database_loaded = true;
  return true;
}

bool LoadUserDatabaseFromMount(ooos::ServiceId service_endpoint,
                               uint32_t mount_instance) {
  if (g_user_database_loaded) return true;
  if (!g_permission_policy_loaded) return false;
  uint8_t* bytes = nullptr;
  uint32_t length = 0;
  if (!ReadConfigurationFileFromMount(
          service_endpoint, mount_instance, kUserConfigurationName,
          sizeof(kUserConfigurationName) - 1, &bytes, &length))
    return false;
  const ooos::ValueAllocator allocator{nullptr, AllocatePolicyDocument,
                                       ReleasePolicyDocument};
  ooos::ValueDocument document{};
  const ooos::SerializationLimits limits{8, 16384};
  const auto decode_status =
      ooos::DeserializeValue(bytes, length, allocator, &document, limits);
  ReleaseConfigurationBytes(bytes, length);
  if (decode_status != ooos::SerializationStatus::kOk)
    return false;
  ooos::UserDatabaseSummary summary{};
  if (!ooos::ValidateUserDatabase(document.root, g_permission_policy.order,
                                  &summary)) {
    ooos::ReleaseValueDocument(allocator, &document);
    return false;
  }
  g_user_database_document = document;
  g_user_database_loaded = summary.account_count != 0 &&
                           summary.next_user_id > ooos::kRootUserId;
  return true;
}

bool ReadConfigurationFileFromMount(ooos::ServiceId service_endpoint,
                                    uint32_t mount_instance,
                                    const char* name, uint32_t name_length,
                                    uint8_t** output_bytes,
                                    uint32_t* output_length) {
  if (name == nullptr || name_length == 0 || output_bytes == nullptr ||
      output_length == nullptr)
    return false;
  *output_bytes = nullptr;
  *output_length = 0;
  ooos::module::FilesystemRequest lookup{};
  lookup.request_id = NextInternalRequestId();
  if (lookup.request_id == 0) return false;
  lookup.operation = ooos::module::FilesystemOperation::kLookup;
  lookup.mount_instance = mount_instance;
  lookup.path_length = sizeof(kConfigurationDirectoryName) - 1;
  const char* path = kConfigurationDirectoryName;
  for (uint32_t i = 0; i < lookup.path_length; ++i) lookup.path[i] = path[i];
  if (name_length > ooos::module::kFilesystemMaximumName) return false;
  lookup.name_length = name_length;
  for (uint32_t i = 0; i < lookup.name_length; ++i)
    lookup.name[i] = name[i];
  ooos::module::FilesystemReply found{};
  if (!FilesystemCall(service_endpoint, lookup, &found) ||
      found.status != ooos::module::FilesystemStatus::kOk ||
      found.entry_type != ooos::module::FilesystemEntryType::kFile ||
      found.object == 0 || found.total_length == 0 ||
      found.total_length > kMaximumConfigurationFileBytes)
    return false;

  auto* bytes = static_cast<uint8_t*>(
      g_configuration_allocator.Allocate(found.total_length));
  if (bytes == nullptr) return false;
  uint32_t offset = 0;
  bool completed = true;
  while (offset < found.total_length) {
    ooos::module::FilesystemRequest read{};
    read.request_id = NextInternalRequestId();
    if (read.request_id == 0) {
      completed = false;
      break;
    }
    read.operation = ooos::module::FilesystemOperation::kRead;
    read.mount_instance = mount_instance;
    read.object = found.object;
    read.offset = offset;
    const uint32_t remaining = found.total_length - offset;
    read.maximum_result_length =
        remaining < ooos::module::kFilesystemMaximumDataBytes
            ? remaining
            : ooos::module::kFilesystemMaximumDataBytes;
    ooos::module::FilesystemReply part{};
    const bool read_completed = FilesystemCall(service_endpoint, read, &part);
    if (!read_completed ||
        part.status != ooos::module::FilesystemStatus::kOk ||
        part.total_length != found.total_length || part.data_length == 0 ||
        part.data_length > read.maximum_result_length) {
      completed = false;
      break;
    }
    for (uint32_t i = 0; i < part.data_length; ++i)
      bytes[offset + i] = part.data[i];
    offset += part.data_length;
  }
  if (!completed || offset != found.total_length) {
    ReleaseConfigurationBytes(bytes, found.total_length);
    return false;
  }

  *output_bytes = bytes;
  *output_length = found.total_length;
  return true;
}

bool FilesystemV2Call(
    ooos::ServiceId service_endpoint,
    const ooos::module::FilesystemV2Request& request,
    ooos::module::FilesystemV2Reply* reply) {
  if (service_endpoint == 0 || reply == nullptr ||
      FindFilesystemBinding(service_endpoint,
                            ooos::kFilesystemProtocolVersion2) == nullptr) {
    return false;
  }
  const TrustedFilesystemBindingState* binding =
      FindFilesystemBinding(service_endpoint,
                            ooos::kFilesystemProtocolVersion2);
  uint32_t service_send = kInvalidHandle;
  uint64_t service_owner = 0;
  int handle_slot = -1;
  int free_slot = -1;
  for (uint32_t index = 0; index < kMaximumFilesystemHandles; ++index) {
    if (g_filesystem_handles[index].occupied &&
        g_filesystem_handles[index].service == service_endpoint) {
      handle_slot = static_cast<int>(index);
      break;
    }
    if (!g_filesystem_handles[index].occupied && free_slot < 0)
      free_slot = static_cast<int>(index);
  }
  if (handle_slot >= 0) {
    service_send = g_filesystem_handles[handle_slot].send_handle;
    service_owner = g_filesystem_handles[handle_slot].owner;
  } else {
    if (free_slot < 0 ||
        Call(kOpenSendHandleWithOwner, service_endpoint,
             reinterpret_cast<uint64_t>(&service_send),
             reinterpret_cast<uint64_t>(&service_owner)) != 0) {
      return false;
    }
    if (service_owner == 0 || service_owner != binding->owner) {
      if (service_send != kInvalidHandle) (void)Call(kClose, service_send);
      return false;
    }
    g_filesystem_handles[free_slot] =
        FilesystemHandleState{true, service_endpoint, service_send,
                              service_owner};
  }
  if (service_owner != binding->owner) {
    if (handle_slot >= 0) {
      (void)Call(kClose, service_send);
      g_filesystem_handles[handle_slot] = FilesystemHandleState{};
    }
    return false;
  }
  if (g_filesystem_reply_receive == kInvalidHandle &&
      Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&g_filesystem_reply_receive),
           reinterpret_cast<uint64_t>(&g_filesystem_reply_endpoint)) != 0) {
    g_filesystem_reply_receive = kInvalidHandle;
    g_filesystem_reply_endpoint = 0;
    return false;
  }

  ooos::module::FilesystemV2Request outgoing = request;
  outgoing.reply_endpoint = g_filesystem_reply_endpoint;
  uint32_t wire_length = 0;
  const bool encoded =
      ooos::module::EncodeFilesystemV2Request(
          outgoing, g_filesystem_v2_request,
          sizeof(g_filesystem_v2_request), &wire_length) ==
      ooos::module::FilesystemV2CodecStatus::kOk;
  uint32_t response_length = 0;
  uint64_t response_sender = 0;
  const bool received = encoded &&
      Call(kSend, service_send,
           reinterpret_cast<uint64_t>(g_filesystem_v2_request),
           wire_length) == 0 &&
      Call(kReceiveWithSender, g_filesystem_reply_receive,
           reinterpret_cast<uint64_t>(g_filesystem_v2_response),
           sizeof(g_filesystem_v2_response),
           reinterpret_cast<uint64_t>(&response_length),
           reinterpret_cast<uint64_t>(&response_sender)) == 0;
  return received && response_sender == service_owner &&
         ooos::module::DecodeFilesystemV2Reply(g_filesystem_v2_response,
                                               response_length, reply) ==
             ooos::module::FilesystemV2CodecStatus::kOk &&
         reply->request_id == outgoing.request_id;
}

bool PopulateDirectory(ooos::ServiceId service, uint32_t mount_instance,
                       ooos::FolderTree* folders, ooos::FolderId folder,
                       const char* path,
                       uint32_t path_length, uint32_t depth) {
  if (folders == nullptr || depth > ooos::kMaximumFolderPath) return false;
  uint32_t cursor = 0;
  for (uint32_t attempt = 0; attempt < 256; ++attempt) {
    ooos::module::FilesystemRequest request{};
    request.request_id = 0x56465320u + attempt;
    request.operation = ooos::module::FilesystemOperation::kEnumerate;
    request.mount_instance = mount_instance;
    request.offset = cursor;
    request.path_length = path_length;
    for (uint32_t index = 0; index < path_length; ++index)
      request.path[index] = path[index];
    ooos::module::FilesystemReply reply{};
    if (!FilesystemCall(service, request, &reply)) return false;
    if (reply.status == ooos::module::FilesystemStatus::kEnd) return true;
    if (reply.status != ooos::module::FilesystemStatus::kOk ||
        reply.cursor <= cursor || reply.name_length == 0) {
      return false;
    }
    cursor = reply.cursor;
    if (reply.entry_type != ooos::module::FilesystemEntryType::kDirectory)
      continue;
    ooos::FolderId child = 0;
    if (folders->Create(folder, reply.name, &child) !=
        ooos::ServiceStatus::kOk) {
      return false;
    }
    const uint32_t child_path_length =
        path_length + (path_length == 0 ? 0 : 1) + reply.name_length;
    if (child_path_length > ooos::kMaximumFolderPath) return false;
    char child_path[ooos::kMaximumFolderPath + 1]{};
    uint32_t next = 0;
    for (; next < path_length; ++next) child_path[next] = path[next];
    if (next != 0) child_path[next++] = '/';
    for (uint32_t index = 0; index < reply.name_length; ++index)
      child_path[next++] = reply.name[index];
    if (!PopulateDirectory(service, mount_instance, folders, child, child_path,
                           child_path_length, depth + 1)) {
      return false;
    }
  }
  return false;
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
  const uint32_t startup_version =
      startup_info == nullptr ? 0 : Read32(startup_info);
  if (startup_info == nullptr ||
      (startup_version != kStartupInfoVersion && startup_version != 3) ||
      Read32(startup_info + 4) != 1) {
    Fail();
  }
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  const uint32_t lifecycle_receive = Read32(startup_info + 12);
  if (discovery_endpoint == 0 || lifecycle_receive == kInvalidHandle) Fail();

  uint64_t configuration_arena = 0;
  if (Call(kHeapExpand, kConfigurationAllocatorArenaBytes,
           reinterpret_cast<uint64_t>(&configuration_arena)) != 0 ||
      configuration_arena == 0 ||
      g_configuration_allocator.InitializeArena(
          reinterpret_cast<uint8_t*>(configuration_arena),
          kConfigurationAllocatorArenaBytes) !=
          ooos::core::AllocatorStatus::kOk) {
    Fail();
  }

  g_vfs.folders.Initialize();
  g_vfs.mounts.Initialize();
  uint32_t receive_handle = 0;
  uint32_t service_endpoint = 0;
  if (Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&receive_handle),
           reinterpret_cast<uint64_t>(&service_endpoint)) != 0 ||
      !RegisterVfs(discovery_endpoint, service_endpoint)) {
    Fail();
  }

  for (;;) {
    uint32_t service_ready = 0;
    uint32_t exit_ready = 0;
    if (Call(kPoll, receive_handle,
             reinterpret_cast<uint64_t>(&service_ready)) != 0 ||
        Call(kPoll, lifecycle_receive,
             reinterpret_cast<uint64_t>(&exit_ready)) != 0) {
      Fail();
    }
    if (exit_ready != 0) {
      uint32_t event_length = 0;
      uint64_t sender = 0;
      if (Call(kReceiveWithSender, lifecycle_receive,
               reinterpret_cast<uint64_t>(g_request_buffer),
               sizeof(g_request_buffer),
               reinterpret_cast<uint64_t>(&event_length),
               reinterpret_cast<uint64_t>(&sender)) != 0) {
        Fail();
      }
      HandleKernelEventNotification(g_request_buffer, event_length, sender);
      continue;
    }
    if (service_ready == 0) {
      (void)Call(kYield);
      continue;
    }
    uint32_t length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, receive_handle,
             reinterpret_cast<uint64_t>(g_request_buffer),
             sizeof(g_request_buffer),
             reinterpret_cast<uint64_t>(&length),
             reinterpret_cast<uint64_t>(&sender)) != 0) {
      Fail();
    }
    // Malformed requests and inaccessible reply endpoints are client errors.
    // Drop them and keep the long-lived VFS service available.
    if (length != 0 &&
        g_request_buffer[0] == ooos::module::kVfsObjectProtocolVersion) {
      (void)HandleObjectRequest(g_request_buffer, length, g_reply_buffer,
                                sizeof(g_reply_buffer), &length, sender);
    } else if (length != 0 &&
               g_request_buffer[0] ==
                   ooos::module::kVfsFileProtocolVersion) {
      (void)HandleFileRequest(g_request_buffer, length, g_reply_buffer,
                              sizeof(g_reply_buffer), &length, sender);
    } else {
      (void)HandleRequest(g_request_buffer, length, g_reply_buffer,
                          sizeof(g_reply_buffer), &length, sender);
    }
  }
}
