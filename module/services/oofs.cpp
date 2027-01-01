#include <stdint.h>

void* operator new(__SIZE_TYPE__, void* address) noexcept { return address; }
void operator delete(void*, void*) noexcept {}

#include "ooos/block_protocol.h"
#include "ooos/discovery_protocol.h"
#include "ooos/filesystem_v2_protocol.h"
#include "ooos/oofs_volume.h"
#include "ooos/native_syscall.h"
#include "core/allocator.h"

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
constexpr uint64_t kHeapExpand =
    static_cast<uint64_t>(ooos::module::NativeSyscall::kHeapExpand);
constexpr uint64_t kRegisterFilesystemService = 19;

constexpr uint32_t kStartupInfoVersion = 3;
constexpr uint32_t kMaximumMounts = 16;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uint64_t kMutationAllocatorArenaBytes = ooos::core::kMiB;

ooos::core::Allocator g_mutation_allocator;

void* AllocateMutationMemory(void*, uint64_t size) {
  return g_mutation_allocator.Allocate(size);
}

void FreeMutationMemory(void*, void* memory, uint64_t size) {
  (void)g_mutation_allocator.Free(memory, size);
}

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

uint64_t Read64(const uint8_t* bytes) {
  uint64_t value = 0;
  for (uint32_t index = 0; index < 8; ++index)
    value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
  return value;
}

[[noreturn]] void Fail() {
  (void)Call(kExit);
  for (;;) __asm__ volatile("pause");
}

struct MountState {
  bool occupied = false;
  uint32_t instance = 0;
  uint32_t block_endpoint = 0;
  uint32_t block_send_handle = kInvalidHandle;
  uint64_t block_owner = 0;
  ooos::module::OofsVolume volume;
};

MountState g_mounts[kMaximumMounts];
uint8_t g_request_wire[ooos::module::kFilesystemV2MaximumMessageBytes]{};
uint8_t g_reply_wire[ooos::module::kFilesystemV2MaximumMessageBytes]{};
uint8_t g_reply_payload[
    ooos::module::kFilesystemV2MaximumReplyPayloadBytes]{};
uint8_t g_block_request_wire[ooos::module::kBlockMaximumMessageBytes]{};
uint8_t g_block_reply_wire[ooos::module::kBlockMaximumMessageBytes]{};
ooos::module::BlockRequest g_block_request{};
ooos::module::BlockReply g_block_reply{};
ooos::module::OofsReadOnlyEntry
    g_oofs_entries[ooos::module::kFilesystemV2MaximumEnumeratedEntries]{};
ooos::module::FilesystemV2DirectoryEntryView
    g_directory_entries[ooos::module::kFilesystemV2MaximumEnumeratedEntries]{};
uint64_t g_trusted_vfs_process = 0;
uint32_t g_service_receive_handle = kInvalidHandle;
uint32_t g_service_endpoint = 0;
uint32_t g_block_reply_receive_handle = kInvalidHandle;
uint32_t g_block_reply_endpoint = 0;
uint32_t g_next_block_request_id = 1;
uint64_t g_next_transaction_id = 1;
ooos::module::OofsMutationWorkspace* g_mutation_workspace = nullptr;

int FindMount(uint32_t instance) {
  for (uint32_t index = 0; index < kMaximumMounts; ++index) {
    if (g_mounts[index].occupied && g_mounts[index].instance == instance)
      return static_cast<int>(index);
  }
  return -1;
}

int FindFreeMount() {
  for (uint32_t index = 0; index < kMaximumMounts; ++index)
    if (!g_mounts[index].occupied) return static_cast<int>(index);
  return -1;
}

void ClearMountRouting(MountState& mount) {
  mount.occupied = false;
  mount.instance = 0;
  mount.block_endpoint = 0;
  mount.block_send_handle = kInvalidHandle;
  mount.block_owner = 0;
}

bool BlockCall(uint32_t send_handle, uint64_t block_owner,
               ooos::module::BlockRequest* request,
               ooos::module::BlockReply* reply) {
  if (send_handle == kInvalidHandle || block_owner == 0 || request == nullptr ||
      reply == nullptr || g_block_reply_receive_handle == kInvalidHandle ||
      g_block_reply_endpoint == 0) {
    return false;
  }
  g_block_request.version = ooos::module::kBlockProtocolVersion;
  g_block_request.request_id = g_next_block_request_id++;
  if (g_next_block_request_id == 0) g_next_block_request_id = 1;
  g_block_request.reply_endpoint = g_block_reply_endpoint;
  uint32_t request_length = 0;
  if (ooos::module::EncodeBlockRequest(
          *request, g_block_request_wire, sizeof(g_block_request_wire),
          &request_length) != ooos::module::BlockProtocolStatus::kOk ||
      Call(kSend, send_handle,
           reinterpret_cast<uint64_t>(g_block_request_wire), request_length) !=
          0) {
    return false;
  }
  uint32_t response_length = 0;
  uint64_t sender = 0;
  if (Call(kReceiveWithSender, g_block_reply_receive_handle,
           reinterpret_cast<uint64_t>(g_block_reply_wire),
           sizeof(g_block_reply_wire),
           reinterpret_cast<uint64_t>(&response_length),
           reinterpret_cast<uint64_t>(&sender)) != 0 ||
      sender != block_owner ||
      ooos::module::DecodeBlockReply(g_block_reply_wire, response_length,
                                     reply) !=
          ooos::module::BlockProtocolStatus::kOk ||
      reply->request_id != request->request_id ||
      reply->status != ooos::module::BlockStatus::kOk) {
    return false;
  }
  return true;
}

bool ReadDeviceBlocks(void* context, uint64_t first_block,
                      uint32_t block_count, uint8_t* output,
                      uint32_t output_capacity) {
  MountState* mount = static_cast<MountState*>(context);
  if (mount == nullptr || !mount->occupied || output == nullptr ||
      block_count == 0 || block_count >
          ooos::module::kBlockMaximumBlocksPerRequest) {
    return false;
  }
  g_block_request = ooos::module::BlockRequest{};
  g_block_request.operation = ooos::module::BlockOperation::kRead;
  g_block_request.first_block = first_block;
  g_block_request.block_count = block_count;
  if (!BlockCall(mount->block_send_handle, mount->block_owner,
                 &g_block_request, &g_block_reply) ||
      g_block_reply.block_size == 0 ||
      block_count > UINT32_MAX / g_block_reply.block_size ||
      g_block_reply.transferred_bytes !=
          block_count * g_block_reply.block_size ||
      g_block_reply.transferred_bytes > output_capacity) {
    return false;
  }
  for (uint32_t index = 0; index < g_block_reply.transferred_bytes; ++index)
    output[index] = g_block_reply.data[index];
  return true;
}

bool WriteDeviceBlocks(void* context, uint64_t first_block,
                       uint32_t block_count, const uint8_t* input,
                       uint32_t input_length) {
  MountState* mount = static_cast<MountState*>(context);
  if (mount == nullptr || !mount->occupied || input == nullptr ||
      block_count == 0 ||
      block_count > ooos::module::kBlockMaximumBlocksPerRequest ||
      block_count > UINT32_MAX / g_block_reply.block_size ||
      input_length != block_count * g_block_reply.block_size ||
      input_length > sizeof(g_block_request.data)) {
    return false;
  }
  g_block_request = ooos::module::BlockRequest{};
  g_block_request.operation = ooos::module::BlockOperation::kWrite;
  g_block_request.first_block = first_block;
  g_block_request.block_count = block_count;
  g_block_request.data_length = input_length;
  for (uint32_t index = 0; index < input_length; ++index)
    g_block_request.data[index] = input[index];
  return BlockCall(mount->block_send_handle, mount->block_owner,
                   &g_block_request, &g_block_reply) &&
         g_block_reply.transferred_bytes == input_length;
}

bool FlushDevice(void* context) {
  MountState* mount = static_cast<MountState*>(context);
  if (mount == nullptr || !mount->occupied) return false;
  g_block_request = ooos::module::BlockRequest{};
  g_block_request.operation = ooos::module::BlockOperation::kFlush;
  return BlockCall(mount->block_send_handle, mount->block_owner,
                   &g_block_request, &g_block_reply);
}

ooos::module::FilesystemV2Status MapReadStatus(
    ooos::module::OofsVolumeStatus status) {
  using ReadStatus = ooos::module::OofsVolumeStatus;
  using V2Status = ooos::module::FilesystemV2Status;
  switch (status) {
    case ReadStatus::kOk:
      return V2Status::kOk;
    case ReadStatus::kEnd:
      return V2Status::kEnd;
    case ReadStatus::kNotFound:
      return V2Status::kNotFound;
    case ReadStatus::kOutOfRange:
    case ReadStatus::kInvalidArgument:
      return V2Status::kInvalidRequest;
    case ReadStatus::kAlreadyExists:
      return V2Status::kAlreadyExists;
    case ReadStatus::kNoSpace:
      return V2Status::kNoSpace;
    case ReadStatus::kConflict:
      return V2Status::kConflict;
    case ReadStatus::kDirectoryNotEmpty:
      return V2Status::kDirectoryNotEmpty;
    case ReadStatus::kTransactionTooLarge:
      return V2Status::kTransactionTooLarge;
    case ReadStatus::kOutcomeUnknown:
      return V2Status::kOutcomeUnknown;
    case ReadStatus::kIoError:
    case ReadStatus::kMalformed:
      return V2Status::kIoError;
    case ReadStatus::kUnsupported:
      return V2Status::kUnsupported;
  }
  return V2Status::kIoError;
}

bool TransactionMatches(const ooos::module::OofsVolume& volume,
                        uint64_t request_transaction_id) {
  return volume.transaction_active()
             ? request_transaction_id == volume.transaction_id()
             : request_transaction_id == 0;
}

bool TransactionRequestAllowed(
    const ooos::module::FilesystemV2Request& request) {
  using Operation = ooos::module::FilesystemV2Operation;
  const int slot = FindMount(request.mount_instance);
  if (slot < 0) return true;
  const ooos::module::OofsVolume& volume = g_mounts[slot].volume;
  switch (request.operation) {
    case Operation::kEnumerate:
    case Operation::kSync:
      return !volume.transaction_active() && request.transaction_id == 0;
    case Operation::kLookup:
    case Operation::kReadRange:
      return volume.transaction_active()
                 ? request.transaction_id == volume.transaction_id()
                 : request.transaction_id == 0;
    case Operation::kGet:
      return volume.transaction_active()
                 ? request.transaction_id == volume.transaction_id()
                 : request.transaction_id == 0;
    case Operation::kSetPermissions:
      return !volume.transaction_active() && request.transaction_id == 0;
    case Operation::kSet:
    case Operation::kRemove:
    case Operation::kCreateDirectory:
    case Operation::kCreateFile:
    case Operation::kMove:
    case Operation::kWriteRange:
    case Operation::kResize:
      return TransactionMatches(volume, request.transaction_id);
    default:
      return true;
  }
}

bool MountVolume(const ooos::module::FilesystemV2Request& request,
                 ooos::module::FilesystemV2Reply* reply) {
  ooos::module::OofsV2MountParameters parameters{};
  if (request.mount_instance == 0 ||
      ooos::module::DecodeOofsV2MountParameters(
          request.payload, request.payload_length, &parameters) !=
          ooos::module::FilesystemV2CodecStatus::kOk) {
    reply->status = ooos::module::FilesystemV2Status::kInvalidRequest;
    return true;
  }
  if (FindMount(request.mount_instance) >= 0) {
    reply->status = ooos::module::FilesystemV2Status::kAlreadyExists;
    return true;
  }
  const int slot = FindFreeMount();
  if (slot < 0) {
    reply->status = ooos::module::FilesystemV2Status::kTableFull;
    return true;
  }

  MountState& mount = g_mounts[slot];
  uint64_t block_owner = 0;
  uint32_t block_send_handle = kInvalidHandle;
  if (Call(kOpenSendHandleWithOwner, parameters.block_service_endpoint,
           reinterpret_cast<uint64_t>(&block_send_handle),
           reinterpret_cast<uint64_t>(&block_owner)) != 0 ||
      block_owner == 0) {
    if (block_send_handle != kInvalidHandle) (void)Call(kClose, block_send_handle);
    reply->status = ooos::module::FilesystemV2Status::kInvalidMount;
    return true;
  }

  g_block_request = ooos::module::BlockRequest{};
  g_block_request.operation = ooos::module::BlockOperation::kGeometry;
  if (!BlockCall(block_send_handle, block_owner, &g_block_request,
                 &g_block_reply) ||
      g_block_reply.block_size == 0 || g_block_reply.total_blocks == 0) {
    (void)Call(kClose, block_send_handle);
    reply->status = ooos::module::FilesystemV2Status::kIoError;
    return true;
  }

  mount.instance = request.mount_instance;
  mount.block_endpoint = parameters.block_service_endpoint;
  mount.block_send_handle = block_send_handle;
  mount.block_owner = block_owner;
  mount.occupied = true;
  mount.volume.SetMutationWorkspace(g_mutation_workspace);
  g_block_reply = ooos::module::BlockReply{};
  if (!FlushDevice(&mount)) {
    reply->status =
        g_block_reply.status == ooos::module::BlockStatus::kUnsupported
            ? ooos::module::FilesystemV2Status::kUnsupported
            : ooos::module::FilesystemV2Status::kIoError;
    ClearMountRouting(mount);
    (void)Call(kClose, block_send_handle);
    return true;
  }
  const ooos::module::OofsVolumeStatus mounted = mount.volume.Mount(
      ReadDeviceBlocks, WriteDeviceBlocks, FlushDevice, &mount, 0,
      g_block_reply.total_blocks,
      g_block_reply.block_size, parameters.first_logical_block,
      parameters.logical_block_count);
  if (mounted != ooos::module::OofsVolumeStatus::kOk) {
    ClearMountRouting(mount);
    (void)Call(kClose, block_send_handle);
    reply->status = MapReadStatus(mounted);
    return true;
  }
  reply->status = ooos::module::FilesystemV2Status::kOk;
  return true;
}

void UnmountVolume(uint32_t instance,
                   ooos::module::FilesystemV2Reply* reply) {
  const int slot = FindMount(instance);
  if (slot < 0) {
    reply->status = ooos::module::FilesystemV2Status::kInvalidMount;
    return;
  }
  const uint32_t send_handle = g_mounts[slot].block_send_handle;
  ClearMountRouting(g_mounts[slot]);
  if (send_handle != kInvalidHandle) (void)Call(kClose, send_handle);
  reply->status = ooos::module::FilesystemV2Status::kOk;
}

void HandleRequest(const uint8_t* input, uint32_t input_length,
                   uint64_t sender) {
  ooos::module::FilesystemV2Request request{};
  if (ooos::module::DecodeFilesystemV2Request(input, input_length, &request) !=
      ooos::module::FilesystemV2CodecStatus::kOk) {
    return;
  }
  if (sender != g_trusted_vfs_process) return;
  uint32_t reply_send_handle = kInvalidHandle;
  uint64_t reply_owner = 0;
  if (Call(kOpenSendHandleWithOwner, request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send_handle),
           reinterpret_cast<uint64_t>(&reply_owner)) != 0 ||
      reply_owner != g_trusted_vfs_process) {
    if (reply_send_handle != kInvalidHandle)
      (void)Call(kClose, reply_send_handle);
    return;
  }

  ooos::module::FilesystemV2Reply reply{};
  reply.request_id = request.request_id;
  reply.status = ooos::module::FilesystemV2Status::kUnsupported;
  if (!TransactionRequestAllowed(request)) {
    reply.status = ooos::module::FilesystemV2Status::kConflict;
  } else if (request.operation == ooos::module::FilesystemV2Operation::kBegin) {
    const int slot = FindMount(request.mount_instance);
    const uint8_t* save_id = nullptr;
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (g_mounts[slot].volume.transaction_active()) {
      reply.status = ooos::module::FilesystemV2Status::kConflict;
    } else if (g_next_transaction_id == 0) {
      reply.status = ooos::module::FilesystemV2Status::kTableFull;
    } else if (ooos::module::DecodeFilesystemV2SaveId(
                   request.payload, request.payload_length, &save_id) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      const uint64_t transaction_id = g_next_transaction_id;
      if (g_next_transaction_id == UINT64_MAX)
        g_next_transaction_id = 0;
      else
        ++g_next_transaction_id;
      reply.status = MapReadStatus(
          g_mounts[slot].volume.BeginTransaction(transaction_id, save_id));
      if (reply.status == ooos::module::FilesystemV2Status::kOk)
        reply.transaction_id = transaction_id;
    }
  } else if (request.operation == ooos::module::FilesystemV2Operation::kExpect) {
    const int slot = FindMount(request.mount_instance);
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (!TransactionMatches(g_mounts[slot].volume,
                                   request.transaction_id) ||
               request.transaction_id == 0) {
      reply.status = ooos::module::FilesystemV2Status::kConflict;
    } else if (request.object_id != 0) {
      reply.status = MapReadStatus(
          g_mounts[slot].volume.ExpectTransactionObject(
              request.transaction_id, request.object_id,
              request.expected_revision));
    } else {
      ooos::module::FilesystemV2ComponentRequest component{};
      if (ooos::module::DecodeFilesystemV2ComponentPayload(
              request.payload, request.payload_length, &component) !=
          ooos::module::FilesystemV2CodecStatus::kOk) {
        reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
      } else {
        reply.status = MapReadStatus(
            g_mounts[slot].volume.ExpectTransactionName(
                request.transaction_id, request.parent_id, component.name,
                component.name_length, request.expected_revision));
      }
    }
  } else if (request.operation == ooos::module::FilesystemV2Operation::kCommit ||
             request.operation == ooos::module::FilesystemV2Operation::kAbort) {
    const int slot = FindMount(request.mount_instance);
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (!TransactionMatches(g_mounts[slot].volume,
                                   request.transaction_id) ||
               request.transaction_id == 0) {
      reply.status = ooos::module::FilesystemV2Status::kConflict;
    } else {
      const ooos::module::OofsVolumeStatus status =
          request.operation == ooos::module::FilesystemV2Operation::kCommit
              ? g_mounts[slot].volume.CommitTransaction(
                    request.transaction_id, request.payload)
              : g_mounts[slot].volume.AbortTransaction(
                    request.transaction_id, request.payload);
      reply.status = MapReadStatus(status);
      reply.transaction_id = request.transaction_id;
    }
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kQuerySave) {
    const int slot = FindMount(request.mount_instance);
    const uint8_t* save_id = nullptr;
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2SaveId(
                   request.payload, request.payload_length, &save_id) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      ooos::module::OofsSaveOutcome outcome{};
      reply.status = MapReadStatus(g_mounts[slot].volume.QuerySave(
          save_id, g_reply_payload, &outcome));
      if (reply.status == ooos::module::FilesystemV2Status::kOk) {
        g_reply_payload[ooos::module::kFilesystemV2RequestFingerprintBytes] =
            static_cast<uint8_t>(outcome);
        reply.payload = g_reply_payload;
        reply.payload_length = ooos::module::kFilesystemV2SaveReceiptBytes;
      }
    }
  } else if (request.operation == ooos::module::FilesystemV2Operation::kMount) {
    (void)MountVolume(request, &reply);
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kUnmount) {
    const int slot = FindMount(request.mount_instance);
    if (slot >= 0 && g_mounts[slot].volume.transaction_active())
      reply.status = ooos::module::FilesystemV2Status::kConflict;
    else
      UnmountVolume(request.mount_instance, &reply);
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kEnumerate) {
    const int slot = FindMount(request.mount_instance);
    uint16_t maximum_entries = 0;
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2EnumerationLimit(
                   request.payload, request.payload_length,
                   &maximum_entries) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      uint16_t entry_count = 0;
      uint64_t next_cursor = 0;
      const ooos::module::OofsVolumeStatus status =
          g_mounts[slot].volume.Enumerate(
              request.parent_id, request.offset, maximum_entries,
              g_oofs_entries, ooos::module::kFilesystemV2MaximumEnumeratedEntries,
              &entry_count, &next_cursor);
      reply.status = MapReadStatus(status);
      if (status == ooos::module::OofsVolumeStatus::kOk) {
        for (uint16_t index = 0; index < entry_count; ++index) {
          const ooos::module::OofsReadOnlyEntry& source =
              g_oofs_entries[index];
          g_directory_entries[index] =
              ooos::module::FilesystemV2DirectoryEntryView{
                  source.kind == 1
                      ? ooos::module::FilesystemV2EntryType::kDirectory
                      : ooos::module::FilesystemV2EntryType::kFile,
                  source.object_id, source.revision, source.logical_size,
                  source.name, source.name_length};
        }
        uint16_t payload_length = 0;
        if (ooos::module::EncodeFilesystemV2DirectoryPage(
                g_directory_entries, entry_count, g_reply_payload,
                sizeof(g_reply_payload), &payload_length) !=
            ooos::module::FilesystemV2CodecStatus::kOk) {
          reply.status = ooos::module::FilesystemV2Status::kIoError;
        } else {
          reply.cursor = next_cursor;
          reply.payload = g_reply_payload;
          reply.payload_length = payload_length;
        }
      }
    }
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kLookup) {
    const int slot = FindMount(request.mount_instance);
    ooos::module::FilesystemV2ComponentRequest component{};
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2ComponentPayload(
                   request.payload, request.payload_length, &component) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      ooos::module::OofsReadOnlyEntry entry{};
      const ooos::module::OofsVolumeStatus status =
          g_mounts[slot].volume.Lookup(request.parent_id, component.name,
                                       component.name_length, &entry);
      reply.status = MapReadStatus(status);
      if (status == ooos::module::OofsVolumeStatus::kOk) {
        reply.object_id = entry.object_id;
        reply.revision = entry.revision;
        reply.logical_size = entry.logical_size;
        reply.entry_type = entry.kind == 1
                               ? ooos::module::FilesystemV2EntryType::kDirectory
                               : ooos::module::FilesystemV2EntryType::kFile;
      }
    }
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kGet) {
    const int slot = FindMount(request.mount_instance);
    ooos::module::FilesystemV2FieldRequest field{};
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2GetPayload(
                   request.payload, request.payload_length, &field) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      uint32_t value_length = 0;
      uint64_t revision = 0;
      const ooos::module::OofsVolumeStatus status =
          g_mounts[slot].volume.GetMetadataField(
              request.object_id, field.field_name, field.field_name_length,
              g_reply_payload, sizeof(g_reply_payload), &value_length,
              &revision);
      reply.status = MapReadStatus(status);
      if (status == ooos::module::OofsVolumeStatus::kOk) {
        reply.object_id = request.object_id;
        reply.revision = revision;
        reply.payload = g_reply_payload;
        reply.payload_length = static_cast<uint16_t>(value_length);
      }
    }
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kSet) {
    const int slot = FindMount(request.mount_instance);
    ooos::module::FilesystemV2FieldRequest field{};
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2SetPayload(
                   request.payload, request.payload_length, &field) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      uint64_t revision = 0;
      const ooos::module::OofsVolumeStatus status =
          g_mounts[slot].volume.SetMetadataField(
              request.object_id, field.field_name, field.field_name_length,
              field.encoded_value, field.encoded_value_length,
              request.expected_revision, &revision);
      reply.status = MapReadStatus(status);
      if (status == ooos::module::OofsVolumeStatus::kOk) {
        reply.object_id = request.object_id;
        reply.revision = revision;
      }
    }
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kSetPermissions) {
    const int slot = FindMount(request.mount_instance);
    ooos::module::FilesystemV2FieldRequest field{};
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2SetPayload(
                   request.payload, request.payload_length, &field) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      uint64_t revision = 0;
      const ooos::module::OofsVolumeStatus status =
          g_mounts[slot].volume.SetPermissionsField(
              request.object_id, field.encoded_value,
              field.encoded_value_length, request.expected_revision,
              &revision);
      reply.status = MapReadStatus(status);
      if (status == ooos::module::OofsVolumeStatus::kOk) {
        reply.object_id = request.object_id;
        reply.revision = revision;
      }
    }
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kReadRange) {
    const int slot = FindMount(request.mount_instance);
    uint32_t requested_length = 0;
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2ReadRangeLength(
                   request.payload, request.payload_length,
                   &requested_length) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      uint32_t bytes_read = 0;
      const ooos::module::OofsVolumeStatus status =
          g_mounts[slot].volume.ReadRange(
              request.object_id, request.offset, g_reply_payload,
              requested_length, &bytes_read);
      reply.status = MapReadStatus(status);
      if (status == ooos::module::OofsVolumeStatus::kOk) {
        reply.object_id = request.object_id;
        reply.payload = g_reply_payload;
        reply.payload_length = static_cast<uint16_t>(bytes_read);
      }
    }
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kSync) {
    reply.status = FindMount(request.mount_instance) >= 0
                       ? ooos::module::FilesystemV2Status::kOk
                       : ooos::module::FilesystemV2Status::kInvalidMount;
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kRemove) {
    const int slot = FindMount(request.mount_instance);
    ooos::module::FilesystemV2ComponentRequest component{};
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2ComponentPayload(
                   request.payload, request.payload_length, &component) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      reply.status = MapReadStatus(g_mounts[slot].volume.Remove(
          request.parent_id, component.name, component.name_length,
          request.object_id,
          request.expected_revision));
    }
  } else if (request.operation ==
                 ooos::module::FilesystemV2Operation::kCreateDirectory ||
             request.operation ==
                 ooos::module::FilesystemV2Operation::kCreateFile) {
    const int slot = FindMount(request.mount_instance);
    ooos::module::FilesystemV2CreateObjectRequest create{};
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2CreateObjectPayload(
                   request.payload, request.payload_length, &create) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      uint64_t object_id = 0;
      uint64_t revision = 0;
      const ooos::module::OofsVolumeStatus status =
          request.operation ==
                  ooos::module::FilesystemV2Operation::kCreateDirectory
              ? g_mounts[slot].volume.CreateDirectoryForUser(
                    request.parent_id, create.name, create.name_length,
                    create.owner_user_id, &object_id, &revision)
              : g_mounts[slot].volume.CreateFileForUser(
                    request.parent_id, create.name, create.name_length,
                    create.owner_user_id, &object_id, &revision);
      reply.status = MapReadStatus(status);
      if (status == ooos::module::OofsVolumeStatus::kOk) {
        reply.object_id = object_id;
        reply.revision = revision;
        reply.entry_type =
            request.operation ==
                    ooos::module::FilesystemV2Operation::kCreateDirectory
                ? ooos::module::FilesystemV2EntryType::kDirectory
                : ooos::module::FilesystemV2EntryType::kFile;
      }
    }
  } else if (request.operation ==
             ooos::module::FilesystemV2Operation::kMove) {
    const int slot = FindMount(request.mount_instance);
    ooos::module::FilesystemV2MoveRequest move{};
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else if (ooos::module::DecodeFilesystemV2MovePayload(
                   request.payload, request.payload_length, &move) !=
               ooos::module::FilesystemV2CodecStatus::kOk) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
    } else {
      uint64_t revision = 0;
      const ooos::module::OofsVolumeStatus status =
          g_mounts[slot].volume.Move(
              request.parent_id, move.source_name,
              move.source_name_length, move.destination_parent_id,
              move.name, move.name_length, request.object_id,
              request.expected_revision, &revision);
      reply.status = MapReadStatus(status);
      if (status == ooos::module::OofsVolumeStatus::kOk) {
        reply.object_id = request.object_id;
        reply.revision = revision;
      }
    }
  } else if (request.operation ==
                 ooos::module::FilesystemV2Operation::kWriteRange ||
             request.operation ==
                 ooos::module::FilesystemV2Operation::kResize) {
    const int slot = FindMount(request.mount_instance);
    if (slot < 0) {
      reply.status = ooos::module::FilesystemV2Status::kInvalidMount;
    } else {
      uint64_t revision = 0;
      uint64_t logical_size = 0;
      ooos::module::OofsVolumeStatus status =
          ooos::module::OofsVolumeStatus::kInvalidArgument;
      if (request.operation ==
          ooos::module::FilesystemV2Operation::kWriteRange) {
        status = g_mounts[slot].volume.WriteRange(
            request.object_id, request.offset, request.payload,
            request.payload_length, request.expected_revision, &revision,
            &logical_size);
      } else {
        uint64_t requested_size = 0;
        if (ooos::module::DecodeFilesystemV2ResizeLength(
                request.payload, request.payload_length, &requested_size) !=
            ooos::module::FilesystemV2CodecStatus::kOk) {
          reply.status = ooos::module::FilesystemV2Status::kInvalidRequest;
        } else {
          status = g_mounts[slot].volume.Resize(
              request.object_id, requested_size, request.expected_revision,
              &revision, &logical_size);
        }
      }
      if (reply.status != ooos::module::FilesystemV2Status::kInvalidRequest) {
        reply.status = MapReadStatus(status);
        if (status == ooos::module::OofsVolumeStatus::kOk) {
          reply.object_id = request.object_id;
          reply.revision = revision;
          reply.logical_size = logical_size;
          reply.entry_type = ooos::module::FilesystemV2EntryType::kFile;
        }
      }
    }
  } else if (request.operation !=
             ooos::module::FilesystemV2Operation::kUnmount) {
    reply.status = ooos::module::FilesystemV2Status::kUnsupported;
  }

  uint32_t reply_length = 0;
  if (ooos::module::EncodeFilesystemV2Reply(
          reply, g_reply_wire, sizeof(g_reply_wire), &reply_length) ==
      ooos::module::FilesystemV2CodecStatus::kOk) {
    (void)Call(kSend, reply_send_handle,
               reinterpret_cast<uint64_t>(g_reply_wire), reply_length);
  }
  (void)Call(kClose, reply_send_handle);
}

bool RegisterWithDiscovery(uint32_t discovery_endpoint,
                           uint32_t service_endpoint) {
  uint32_t discovery_send_handle = kInvalidHandle;
  uint32_t reply_receive_handle = kInvalidHandle;
  uint32_t reply_endpoint = 0;
  if (Call(kOpenSendHandle, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send_handle)) != 0 ||
      Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&reply_receive_handle),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    if (discovery_send_handle != kInvalidHandle)
      (void)Call(kClose, discovery_send_handle);
    return false;
  }
  ooos::DiscoveryRequestMessage request{};
  request.version = ooos::kDiscoveryProtocolVersion;
  request.request_id = 0x4F4F4601u;
  request.request = ooos::DiscoveryRequest::kRegister;
  request.reply_endpoint = reply_endpoint;
  request.service_endpoint = service_endpoint;
  request.name_length = 4;
  request.name[0] = 'o';
  request.name[1] = 'o';
  request.name[2] = 'f';
  request.name[3] = 's';
  uint8_t request_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t request_length = 0;
  bool success =
      ooos::EncodeDiscoveryRequest(request, request_wire,
                                   sizeof(request_wire), &request_length) ==
          ooos::DiscoveryProtocolStatus::kOk &&
      Call(kSend, discovery_send_handle,
           reinterpret_cast<uint64_t>(request_wire), request_length) == 0;
  uint8_t reply_wire[ooos::kMaximumDiscoveryMessageSize]{};
  uint32_t reply_length = 0;
  ooos::DiscoveryReplyMessage decoded{};
  success = success &&
            Call(kReceive, reply_receive_handle,
                 reinterpret_cast<uint64_t>(reply_wire), sizeof(reply_wire),
                 reinterpret_cast<uint64_t>(&reply_length)) == 0 &&
            ooos::DecodeDiscoveryReply(reply_wire, reply_length, &decoded) ==
                ooos::DiscoveryProtocolStatus::kOk &&
            decoded.request_id == request.request_id &&
            decoded.status == ooos::ServiceStatus::kOk &&
            decoded.endpoint == service_endpoint;
  (void)Call(kClose, discovery_send_handle);
  (void)Call(kClose, reply_receive_handle);
  return success;
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != kStartupInfoVersion ||
      Read32(startup_info + 4) != 0 || Read32(startup_info + 8) == 0) {
    Fail();
  }
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  g_trusted_vfs_process = Read64(startup_info + 12);
  uint64_t workspace_address = 0;
  uint64_t allocator_arena_address = 0;
  if (g_trusted_vfs_process == 0 ||
      Call(kHeapExpand, sizeof(ooos::module::OofsMutationWorkspace),
           reinterpret_cast<uint64_t>(&workspace_address)) != 0 ||
      workspace_address == 0 ||
      Call(kHeapExpand, kMutationAllocatorArenaBytes,
           reinterpret_cast<uint64_t>(&allocator_arena_address)) != 0 ||
      allocator_arena_address == 0 ||
      Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&g_block_reply_receive_handle),
           reinterpret_cast<uint64_t>(&g_block_reply_endpoint)) != 0 ||
      Call(kCreateEndpoint, 1,
           reinterpret_cast<uint64_t>(&g_service_receive_handle),
           reinterpret_cast<uint64_t>(&g_service_endpoint)) != 0 ||
      Call(kRegisterFilesystemService, g_service_endpoint) != 0 ||
      !RegisterWithDiscovery(discovery_endpoint, g_service_endpoint)) {
    Fail();
  }
  g_mutation_workspace =
      new (reinterpret_cast<void*>(workspace_address))
          ooos::module::OofsMutationWorkspace;
  if (g_mutation_allocator.InitializeArena(
          reinterpret_cast<uint8_t*>(allocator_arena_address),
          kMutationAllocatorArenaBytes) != ooos::core::AllocatorStatus::kOk) {
    Fail();
  }
  g_mutation_workspace->allocate = AllocateMutationMemory;
  g_mutation_workspace->free = FreeMutationMemory;

  for (;;) {
    uint32_t request_length = 0;
    uint64_t sender = 0;
    if (Call(kReceiveWithSender, g_service_receive_handle,
             reinterpret_cast<uint64_t>(g_request_wire),
             sizeof(g_request_wire),
             reinterpret_cast<uint64_t>(&request_length),
             reinterpret_cast<uint64_t>(&sender)) != 0) {
      Fail();
    }
    HandleRequest(g_request_wire, request_length, sender);
  }
}
