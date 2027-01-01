#ifndef OOOS_MODULE_OOFS_VOLUME_H_
#define OOOS_MODULE_OOFS_VOLUME_H_

#include <stdint.h>

#include "ooos/request_fingerprint.h"
#include "ooos/oofs_journal.h"
#include "ooos/oofs_readonly.h"

namespace ooos::module {

constexpr uint32_t kOofsV2MutationFixedMetadataImageCount = 3;
constexpr uint32_t kOofsV2MutationMaximumBitmapStates =
    kOofsV2JournalMaximumImages - kOofsV2MutationFixedMetadataImageCount;
constexpr uint32_t kOofsV2TransactionSaveIdBytes = 16;
constexpr uint32_t kOofsV2SaveFingerprintBytes =
    kRequestFingerprintBytes;
constexpr uint32_t kOofsV2MaximumSaveReceipts = 128;

enum class OofsSaveOutcome : uint8_t {
  kCommitted = 1,
  kAborted = 2,
};

using OofsAllocateMutationMemory = void* (*)(void* context, uint64_t size);
using OofsFreeMutationMemory = void (*)(void* context, void* memory,
                                        uint64_t size);

struct OofsMutationWorkspace {
  struct BitmapState {
    bool occupied;
    bool dirty;
    bool pinned;
    uint64_t group;
    uint64_t block;
    uint8_t image[kOofsV2FilesystemBlockBytes];
  };

  uint8_t data[kOofsV2FilesystemBlockBytes];
  OofsJournalScratch journal;
  OofsReadOnlyMountScratch readonly_mount;
  void* allocator_context = nullptr;
  OofsAllocateMutationMemory allocate = nullptr;
  OofsFreeMutationMemory free = nullptr;
};

using OofsWriteDeviceBlocks = bool (*)(void* context, uint64_t first_block,
                                      uint32_t block_count,
                                      const uint8_t* input,
                                      uint32_t input_length);
using OofsFlushDevice = bool (*)(void* context);

enum class OofsVolumeStatus {
  kOk,
  kEnd,
  kInvalidArgument,
  kMalformed,
  kUnsupported,
  kOutOfRange,
  kNotFound,
  kAlreadyExists,
  kIoError,
  kNoSpace,
  kConflict,
  kTransactionTooLarge,
  kOutcomeUnknown,
  kDirectoryNotEmpty,
};

// Writable OOFS volume adapter. Mutations use redo-journaled metadata updates
// and copy-on-write data blocks. Extent descriptors are staged through the
// caller-provided allocator; metadata admission remains bounded by the journal.
class OofsVolume {
 public:
  OofsVolume() = default;

  OofsVolumeStatus Mount(OofsReadDeviceBlocks read_blocks,
                         OofsWriteDeviceBlocks write_blocks,
                         OofsFlushDevice flush, void* context,
                         uint64_t device_first_block,
                         uint64_t device_block_count,
                         uint32_t device_block_size,
                         uint64_t partition_first_block,
                         uint64_t partition_block_count);
  OofsVolumeStatus Lookup(uint64_t parent_id, const uint8_t* name,
                          uint8_t name_length, OofsReadOnlyEntry* entry);
  OofsVolumeStatus Enumerate(uint64_t parent_id, uint64_t cursor,
                             uint16_t maximum_entries,
                             OofsReadOnlyEntry* entries,
                             uint16_t entry_capacity, uint16_t* entry_count,
                             uint64_t* next_cursor);
  OofsVolumeStatus ReadRange(uint64_t object_id, uint64_t offset,
                             uint8_t* output, uint32_t capacity,
                             uint32_t* bytes_read);
  OofsVolumeStatus ReadMetadata(uint64_t object_id, uint8_t* output,
                                uint32_t capacity, uint32_t* bytes_read);
  OofsVolumeStatus GetMetadataField(uint64_t object_id,
                                    const uint8_t* field_name,
                                    uint16_t field_name_length,
                                    uint8_t* encoded_value,
                                    uint32_t value_capacity,
                                    uint32_t* value_length,
                                    uint64_t* revision);
  OofsVolumeStatus SetMetadataField(uint64_t object_id,
                                    const uint8_t* field_name,
                                    uint16_t field_name_length,
                                    const uint8_t* encoded_value,
                                    uint16_t value_length,
                                    uint64_t expected_revision,
                                    uint64_t* new_revision);
  OofsVolumeStatus SetPermissionsField(
      uint64_t object_id, const uint8_t* encoded_value,
      uint16_t value_length, uint64_t expected_revision,
      uint64_t* new_revision);
  OofsVolumeStatus CreateDirectory(uint64_t parent_id, const uint8_t* name,
                                   uint8_t name_length, uint64_t* object_id,
                                   uint64_t* revision);
  OofsVolumeStatus CreateFile(uint64_t parent_id, const uint8_t* name,
                              uint8_t name_length, uint64_t* object_id,
                              uint64_t* revision);
  OofsVolumeStatus CreateDirectoryForUser(
      uint64_t parent_id, const uint8_t* name, uint8_t name_length,
      uint64_t owner_user_id, uint64_t* object_id, uint64_t* revision);
  OofsVolumeStatus CreateFileForUser(uint64_t parent_id, const uint8_t* name,
                                     uint8_t name_length,
                                     uint64_t owner_user_id,
                                     uint64_t* object_id,
                                     uint64_t* revision);
  OofsVolumeStatus WriteRange(uint64_t object_id, uint64_t offset,
                              const uint8_t* data, uint32_t length,
                              uint64_t expected_revision,
                              uint64_t* new_revision,
                              uint64_t* new_size);
  OofsVolumeStatus Resize(uint64_t object_id, uint64_t new_size,
                          uint64_t expected_revision,
                          uint64_t* new_revision,
                          uint64_t* committed_size);
  OofsVolumeStatus SetMetadata(uint64_t object_id, const uint8_t* encoded,
                               uint32_t encoded_length,
                               uint64_t expected_revision,
                               uint64_t* new_revision);
  OofsVolumeStatus Move(uint64_t source_parent_id, const uint8_t* source_name,
                        uint8_t source_name_length,
                        uint64_t destination_parent_id,
                        const uint8_t* destination_name,
                        uint8_t destination_name_length, uint64_t object_id,
                        uint64_t expected_revision, uint64_t* new_revision);
  OofsVolumeStatus Remove(uint64_t parent_id, const uint8_t* name,
                          uint8_t name_length, uint64_t object_id,
                          uint64_t expected_revision);
  OofsVolumeStatus BeginTransaction(
      uint64_t transaction_id,
      const uint8_t save_id[kOofsV2TransactionSaveIdBytes]);
  OofsVolumeStatus ExpectTransactionObject(uint64_t transaction_id,
                                           uint64_t object_id,
                                           uint64_t expected_revision);
  OofsVolumeStatus ExpectTransactionName(
      uint64_t transaction_id, uint64_t parent_id, const uint8_t* name,
      uint8_t name_length, uint64_t expected_parent_revision);
  OofsVolumeStatus CommitTransaction(
      uint64_t transaction_id,
      const uint8_t fingerprint[kOofsV2SaveFingerprintBytes] = nullptr);
  OofsVolumeStatus AbortTransaction(
      uint64_t transaction_id,
      const uint8_t fingerprint[kOofsV2SaveFingerprintBytes] = nullptr);
  OofsVolumeStatus QuerySave(
      const uint8_t save_id[kOofsV2TransactionSaveIdBytes],
      uint8_t fingerprint[kOofsV2SaveFingerprintBytes],
      OofsSaveOutcome* outcome);
  bool transaction_active() const { return transaction_id_ != 0; }
  uint64_t transaction_id() const { return transaction_id_; }
  const uint8_t* transaction_save_id() const { return transaction_save_id_; }
  void SetMutationWorkspace(OofsMutationWorkspace* workspace) {
    workspace_ = workspace;
  }

  bool mounted() const { return reader_.mounted(); }

 private:
  struct StagedMetadataBlock {
    uint64_t home_block;
    uint8_t image[kOofsV2FilesystemBlockBytes];
  };

  struct TransactionObjectRevision {
    uint64_t object_id;
    uint64_t base_revision;
    bool created;
  };

  struct SaveReceipt {
    bool occupied;
    uint8_t save_id[kOofsV2TransactionSaveIdBytes];
    uint8_t fingerprint[kOofsV2SaveFingerprintBytes];
    OofsSaveOutcome outcome;
    uint64_t sequence;
  };

  static bool JournalReadBlock(void* context, uint64_t block,
                               uint8_t* output);
  static bool ReadReaderBlocks(void* context, uint64_t first_block,
                               uint32_t block_count, uint8_t* output,
                               uint32_t capacity);
  static bool JournalWriteBlock(void* context, uint64_t block,
                                const uint8_t* input);
  static bool JournalFlush(void* context);
  bool ReadVolumeBlock(uint64_t block, uint8_t* output);
  bool WriteVolumeBlock(uint64_t block, const uint8_t* input);
  bool FindLeaf(uint64_t root, OofsV2TreeKind kind, const uint8_t* key,
                uint16_t key_bytes, uint64_t* leaf_block,
                uint8_t* leaf_image,
                uint64_t* path_blocks = nullptr,
                uint16_t* path_children = nullptr,
                uint32_t path_capacity = 0,
                uint32_t* path_count = nullptr);
  OofsVolumeStatus CreateObject(uint64_t parent_id, const uint8_t* name,
                                uint8_t name_length, uint8_t kind,
                                uint64_t owner_user_id, uint64_t* object_id,
                                uint64_t* revision);
  OofsVolumeStatus SetMetadataFieldInternal(
      uint64_t object_id, const uint8_t* field_name,
      uint16_t field_name_length, const uint8_t* encoded_value,
      uint16_t value_length, uint64_t expected_revision,
      uint64_t* new_revision, bool allow_permissions);
  OofsVolumeStatus ReplaceFileData(uint64_t object_id, uint64_t new_size,
                                   uint64_t write_offset,
                                   const uint8_t* write_data,
                                   uint32_t write_length,
                                   uint64_t expected_revision,
                                   uint64_t* new_revision,
                                   uint64_t* committed_size,
                                   bool remove_object = false,
                                   uint64_t remove_parent_id = 0,
                                   const uint8_t* remove_name = nullptr,
                                  uint8_t remove_name_length = 0,
                                  bool metadata_update = false);
  OofsVolumeStatus CommitMetadataPlan(const OofsMetadataPlan& plan);
  OofsVolumeStatus StageMetadataPlan(const OofsMetadataPlan& plan);
  OofsVolumeStatus TransactionRevision(uint64_t object_id,
                                       uint64_t expected_revision,
                                       bool created,
                                       uint64_t* next_revision);
  void ClearTransactionRevision(uint64_t object_id);
  void ClearTransaction();
  OofsVolumeStatus LoadSaveReceipts(
      const OofsV2RootCatalogView& catalog, uint64_t catalog_generation);
  OofsVolumeStatus PrepareSaveReceipt(
      const uint8_t fingerprint[kOofsV2SaveFingerprintBytes],
      OofsSaveOutcome outcome);
  OofsVolumeStatus RefreshReader();

  OofsReadDeviceBlocks read_blocks_ = nullptr;
  OofsWriteDeviceBlocks write_blocks_ = nullptr;
  OofsFlushDevice flush_ = nullptr;
  void* context_ = nullptr;
  uint64_t device_first_block_ = 0;
  uint64_t device_block_count_ = 0;
  uint64_t partition_first_block_ = 0;
  uint64_t partition_block_count_ = 0;
  uint32_t device_block_size_ = 0;
  uint32_t device_blocks_per_oofs_block_ = 0;
  uint64_t volume_block_count_ = 0;
  OofsReadOnlyVolume reader_;
  OofsJournalStore journal_;
  uint8_t scratch_[kOofsV2FilesystemBlockBytes]{};
  // The serialized service supplies one heap-backed workspace shared by its
  // mounted volumes. It remains valid until the service exits.
  OofsMutationWorkspace* workspace_ = nullptr;
  uint64_t transaction_id_ = 0;
  uint8_t transaction_save_id_[kOofsV2TransactionSaveIdBytes]{};
  StagedMetadataBlock* transaction_blocks_ = nullptr;
  uint32_t transaction_block_count_ = 0;
  uint32_t transaction_block_capacity_ = 0;
  TransactionObjectRevision* transaction_objects_ = nullptr;
  uint32_t transaction_object_count_ = 0;
  uint32_t transaction_object_capacity_ = 0;
  SaveReceipt save_receipts_[kOofsV2MaximumSaveReceipts]{};
  uint32_t save_receipt_count_ = 0;
};

}  // namespace ooos::module

#endif  // OOOS_MODULE_OOFS_VOLUME_H_
