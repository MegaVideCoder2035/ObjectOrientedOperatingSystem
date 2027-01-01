#include "ooos/oofs_volume.h"

#include "ooos/serialization.h"
#include "ooos/wire.h"

namespace ooos::module {
namespace {

struct StagedTreePage {
  uint64_t block;
  uint8_t image[kOofsV2FilesystemBlockBytes];
};

struct ExtentLeafMutation {
  uint64_t block;
  uint32_t path_count;
  uint64_t path_blocks[kOofsV2MaximumTreeDepth];
  uint16_t path_children[kOofsV2MaximumTreeDepth];
  uint8_t image[kOofsV2FilesystemBlockBytes];
};

struct TreePageMutation {
  uint64_t block;
  bool dirty;
  bool freed;
  uint8_t image[kOofsV2FilesystemBlockBytes];
};

struct TreeSiblingMutation {
  uint64_t block;
  uint8_t image[kOofsV2FilesystemBlockBytes];
};

void* AllocateSerializedValue(void* context, uint64_t size, uint64_t) {
  auto* workspace = static_cast<OofsMutationWorkspace*>(context);
  return workspace->allocate(workspace->allocator_context, size);
}

void ReleaseSerializedValue(void* context, void* memory, uint64_t size,
                            uint64_t) {
  auto* workspace = static_cast<OofsMutationWorkspace*>(context);
  workspace->free(workspace->allocator_context, memory, size);
}

bool FieldNameMatches(const ooos::ValueMapEntry& entry,
                      const uint8_t* field_name, uint16_t field_name_length) {
  if (entry.key_length != field_name_length || entry.key == nullptr ||
      field_name == nullptr) {
    return false;
  }
  for (uint16_t index = 0; index < field_name_length; ++index) {
    if (entry.key[index] != field_name[index]) return false;
  }
  return true;
}

constexpr char kOwnerFieldName[] = "oo.owner";
constexpr uint32_t kSerializedValueHeaderBytes = sizeof(uint8_t) +
                                                 sizeof(uint32_t);
constexpr uint32_t kOwnerFieldKeyLengthBytes = sizeof(uint32_t);
constexpr uint32_t kOwnerFieldKeyOffsetBytes =
    kSerializedValueHeaderBytes + kOwnerFieldKeyLengthBytes;
constexpr uint32_t kOwnerFieldValueOffsetBytes =
    kOwnerFieldKeyOffsetBytes + sizeof(kOwnerFieldName) - 1;
constexpr uint32_t kOwnerFieldDataOffsetBytes =
    kOwnerFieldValueOffsetBytes + kSerializedValueHeaderBytes;
constexpr uint32_t kOwnerMapPayloadBytes =
    kOwnerFieldKeyLengthBytes + sizeof(kOwnerFieldName) - 1 +
    kSerializedValueHeaderBytes + sizeof(uint64_t);
constexpr uint32_t kOwnerMetadataBytes =
    kSerializedValueHeaderBytes + kOwnerMapPayloadBytes;
constexpr uint32_t kObjectMetadataSizeOffsetBytes = 4 * sizeof(uint64_t);
constexpr uint32_t kObjectInlineMetadataLengthOffsetBytes =
    kObjectMetadataSizeOffsetBytes + sizeof(uint64_t);
constexpr uint32_t kObjectInlineMetadataOffsetBytes =
    kObjectInlineMetadataLengthOffsetBytes + sizeof(uint8_t);
static_assert(kOwnerMetadataBytes <= kOofsV2ObjectInlineMetadataBytes);

void EncodeOwnerMetadata(uint64_t owner_user_id, uint8_t* output) {
  output[0] = static_cast<uint8_t>(ooos::ValueType::kMap);
  ooos::wire::Write32(output + sizeof(uint8_t), kOwnerMapPayloadBytes);
  ooos::wire::Write32(output + kSerializedValueHeaderBytes,
                      sizeof(kOwnerFieldName) - 1);
  for (uint32_t index = 0; index < sizeof(kOwnerFieldName) - 1; ++index)
    output[kOwnerFieldKeyOffsetBytes + index] =
        static_cast<uint8_t>(kOwnerFieldName[index]);
  output[kOwnerFieldValueOffsetBytes] =
      static_cast<uint8_t>(ooos::ValueType::kBytes);
  ooos::wire::Write32(output + kOwnerFieldValueOffsetBytes + sizeof(uint8_t),
                      sizeof(uint64_t));
  ooos::wire::Write64(output + kOwnerFieldDataOffsetBytes, owner_user_id);
}

bool IsManagedFieldName(const uint8_t* field_name, uint16_t length) {
  return field_name != nullptr && length >= 3 && field_name[0] == 'o' &&
         field_name[1] == 'o' && field_name[2] == '.';
}

bool IsPermissionsFieldName(const uint8_t* field_name, uint16_t length) {
  constexpr char kPermissionsField[] = "oo.permissions";
  if (field_name == nullptr || length != sizeof(kPermissionsField) - 1)
    return false;
  for (uint16_t index = 0; index < length; ++index)
    if (field_name[index] != static_cast<uint8_t>(kPermissionsField[index]))
      return false;
  return true;
}

bool IsObjectMetadataMap(OofsMutationWorkspace* workspace,
                         const uint8_t* encoded, uint32_t encoded_length) {
  if (workspace == nullptr || workspace->allocate == nullptr ||
      workspace->free == nullptr || encoded == nullptr || encoded_length == 0) {
    return false;
  }
  const ooos::ValueAllocator allocator{
      workspace, AllocateSerializedValue, ReleaseSerializedValue};
  ooos::ValueDocument document{};
  const ooos::SerializationStatus status = ooos::DeserializeValue(
      encoded, encoded_length, allocator, &document);
  if (status != ooos::SerializationStatus::kOk) return false;
  const bool is_map = document.root.type == ooos::ValueType::kMap;
  ooos::ReleaseValueDocument(allocator, &document);
  return is_map;
}

template <typename T>
class MutationBuffer {
 public:
  explicit MutationBuffer(OofsMutationWorkspace* workspace)
      : workspace_(workspace) {}

  bool Initialize(uint64_t count) {
    if (count > UINT64_MAX / sizeof(T)) return false;
    size_ = count * sizeof(T);
    if (size_ == 0) return true;
    if (workspace_ != nullptr && workspace_->allocate != nullptr &&
        workspace_->free != nullptr) {
      memory_ = static_cast<T*>(
          workspace_->allocate(workspace_->allocator_context, size_));
    }
    return memory_ != nullptr;
  }

  ~MutationBuffer() {
    if (memory_ != nullptr && workspace_->free != nullptr)
      workspace_->free(workspace_->allocator_context, memory_, size_);
  }

  MutationBuffer(const MutationBuffer&) = delete;
  MutationBuffer& operator=(const MutationBuffer&) = delete;

  T* begin() const { return memory_; }
  T* end() const {
    return memory_ == nullptr ? nullptr : memory_ + size_ / sizeof(T);
  }
  T& operator[](uint64_t index) const { return memory_[index]; }

 private:
  OofsMutationWorkspace* workspace_;
  uint64_t size_ = 0;
  T* memory_ = nullptr;
};

bool ValidName(const uint8_t* name, uint8_t length) {
  if (name == nullptr || length == 0 || length > 31 ||
      (length == 1 && name[0] == '.') ||
      (length == 2 && name[0] == '.' && name[1] == '.')) {
    return false;
  }
  for (uint32_t index = 0; index < length; ++index) {
    if (name[index] == '/' || name[index] == '\\' || name[index] < 0x20 ||
        name[index] == 0x7F) {
      return false;
    }
  }
  return true;
}

int CompareKey(OofsV2TreeKind kind, const uint8_t* left,
               const uint8_t* right) {
  if (kind == OofsV2TreeKind::kReceipt) {
    for (uint32_t index = 0; index < kOofsV2ReceiptKeyBytes; ++index) {
      if (left[index] != right[index])
        return left[index] < right[index] ? -1 : 1;
    }
    return 0;
  }
  if (kind == OofsV2TreeKind::kObject || kind == OofsV2TreeKind::kBitmap) {
    const uint64_t a = ooos::wire::Read64(left);
    const uint64_t b = ooos::wire::Read64(right);
    return a < b ? -1 : a > b ? 1 : 0;
  }
  if (kind == OofsV2TreeKind::kExtent) {
    const uint64_t a = ooos::wire::Read64(left);
    const uint64_t b = ooos::wire::Read64(right);
    if (a != b) return a < b ? -1 : 1;
    const uint64_t a_offset = ooos::wire::Read64(left + 8);
    const uint64_t b_offset = ooos::wire::Read64(right + 8);
    return a_offset < b_offset ? -1 : a_offset > b_offset ? 1 : 0;
  }
  const uint64_t a_parent = ooos::wire::Read64(left);
  const uint64_t b_parent = ooos::wire::Read64(right);
  if (a_parent != b_parent) return a_parent < b_parent ? -1 : 1;
  const uint8_t a_length = left[8];
  const uint8_t b_length = right[8];
  const uint8_t common = a_length < b_length ? a_length : b_length;
  for (uint32_t index = 0; index < common; ++index) {
    if (left[9 + index] != right[9 + index])
      return left[9 + index] < right[9 + index] ? -1 : 1;
  }
  return a_length < b_length ? -1 : a_length > b_length ? 1 : 0;
}

OofsVolumeStatus MapReaderStatus(OofsReadOnlyStatus status) {
  switch (status) {
    case OofsReadOnlyStatus::kOk: return OofsVolumeStatus::kOk;
    case OofsReadOnlyStatus::kEnd: return OofsVolumeStatus::kEnd;
    case OofsReadOnlyStatus::kInvalidArgument:
      return OofsVolumeStatus::kInvalidArgument;
    case OofsReadOnlyStatus::kMalformed: return OofsVolumeStatus::kMalformed;
    case OofsReadOnlyStatus::kUnsupported:
      return OofsVolumeStatus::kUnsupported;
    case OofsReadOnlyStatus::kOutOfRange:
      return OofsVolumeStatus::kOutOfRange;
    case OofsReadOnlyStatus::kNotFound: return OofsVolumeStatus::kNotFound;
    case OofsReadOnlyStatus::kIoError: return OofsVolumeStatus::kIoError;
    case OofsReadOnlyStatus::kBufferTooSmall:
      return OofsVolumeStatus::kNoSpace;
  }
  return OofsVolumeStatus::kMalformed;
}

bool InsertLeaf(uint8_t* block, uint64_t block_number,
                uint64_t volume_block_count, uint64_t old_generation,
                uint64_t new_generation, OofsV2TreeKind kind,
                const uint8_t* key, uint16_t key_bytes,
                const uint8_t* value, uint16_t value_bytes) {
  OofsV2BtreePageView page{};
  if (DecodeOofsV2BtreePage(block, block_number, volume_block_count,
                            old_generation, kind, &page) !=
          OofsDiskStatus::kOk ||
      page.level != 0 || page.key_bytes != key_bytes ||
      page.value_bytes != value_bytes || key == nullptr || value == nullptr) {
    return false;
  }
  const uint32_t stride = key_bytes + value_bytes;
  const uint32_t capacity =
      (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) / stride;
  if (page.entry_count >= capacity) return false;
  uint32_t insertion = 0;
  while (insertion < page.entry_count) {
    const uint8_t* entry = page.entries + insertion * stride;
    const int order = CompareKey(kind, entry, key);
    if (order == 0) return false;
    if (order > 0) break;
    ++insertion;
  }
  uint8_t* entries = block + kOofsV2BtreePageHeaderBytes;
  for (uint32_t index = page.entry_count; index > insertion; --index) {
    const uint8_t* source = entries + (index - 1) * stride;
    uint8_t* destination = entries + index * stride;
    for (uint32_t byte = 0; byte < stride; ++byte)
      destination[byte] = source[byte];
  }
  uint8_t* destination = entries + insertion * stride;
  for (uint32_t byte = 0; byte < key_bytes; ++byte)
    destination[byte] = key[byte];
  for (uint32_t byte = 0; byte < value_bytes; ++byte)
    destination[key_bytes + byte] = value[byte];
  ooos::wire::Write16(block + 8, page.entry_count + 1);
  ooos::wire::Write64(block + 16, new_generation);
  return true;
}

bool RemoveLeafEntry(uint8_t* block, uint64_t block_number,
                     uint64_t volume_block_count, uint64_t old_generation,
                     uint64_t new_generation, OofsV2TreeKind kind,
                     const uint8_t* key, uint16_t key_bytes,
                     uint16_t value_bytes) {
  OofsV2BtreePageView page{};
  if (DecodeOofsV2BtreePage(block, block_number, volume_block_count,
                            old_generation, kind, &page) !=
          OofsDiskStatus::kOk ||
      page.level != 0 || page.key_bytes != key_bytes ||
      page.value_bytes != value_bytes || key == nullptr) {
    return false;
  }
  uint32_t entry_index = page.entry_count;
  for (uint32_t index = 0; index < page.entry_count; ++index) {
    if (CompareKey(kind, page.entries + index * page.entry_stride, key) == 0) {
      entry_index = index;
      break;
    }
  }
  if (entry_index == page.entry_count) return false;
  uint8_t* entries = block + kOofsV2BtreePageHeaderBytes;
  for (uint32_t index = entry_index; index + 1 < page.entry_count; ++index) {
    const uint8_t* source = entries + (index + 1) * page.entry_stride;
    uint8_t* destination = entries + index * page.entry_stride;
    for (uint32_t byte = 0; byte < page.entry_stride; ++byte)
      destination[byte] = source[byte];
  }
  uint8_t* last = entries + (page.entry_count - 1) * page.entry_stride;
  for (uint32_t byte = 0; byte < page.entry_stride; ++byte) last[byte] = 0;
  ooos::wire::Write16(block + 8, page.entry_count - 1);
  ooos::wire::Write64(block + 16, new_generation);
  return true;
}

bool RemoveInternalChild(uint8_t* block, uint64_t block_number,
                         uint64_t volume_block_count,
                         uint64_t catalog_generation,
                         uint64_t new_generation, OofsV2TreeKind kind,
                         uint16_t child_index, bool* became_empty) {
  if (became_empty == nullptr) return false;
  *became_empty = false;
  OofsV2BtreePageView page{};
  if (DecodeOofsV2BtreePage(block, block_number, volume_block_count,
                            catalog_generation, kind, &page) !=
          OofsDiskStatus::kOk ||
      page.level == 0 || child_index > page.entry_count) {
    return false;
  }
  if (page.entry_count == 0) {
    *became_empty = true;
    return true;
  }

  const uint32_t stride = page.key_bytes + sizeof(uint64_t);
  uint8_t* entries = block + kOofsV2BtreePageHeaderBytes;
  if (child_index == 0) {
    ooos::wire::Write64(block + 32,
                        ooos::wire::Read64(entries + page.key_bytes));
    for (uint32_t index = 0; index + 1 < page.entry_count; ++index) {
      for (uint32_t byte = 0; byte < stride; ++byte)
        entries[index * stride + byte] =
            entries[(index + 1) * stride + byte];
    }
  } else {
    const uint32_t entry_index = child_index - 1;
    for (uint32_t index = entry_index; index + 1 < page.entry_count; ++index) {
      for (uint32_t byte = 0; byte < stride; ++byte)
        entries[index * stride + byte] =
            entries[(index + 1) * stride + byte];
    }
  }
  const uint32_t new_count = page.entry_count - 1;
  for (uint32_t byte = 0; byte < stride; ++byte)
    entries[new_count * stride + byte] = 0;
  ooos::wire::Write16(block + 8, static_cast<uint16_t>(new_count));
  ooos::wire::Write64(block + 16, new_generation);
  return true;
}

void InitializeBtreePage(uint8_t* block, OofsV2TreeKind kind, uint8_t level,
                         uint16_t entry_count, uint16_t key_bytes,
                         uint16_t value_bytes, uint64_t generation,
                         uint64_t right_sibling, uint64_t first_child) {
  for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
    block[byte] = 0;
  block[0] = 'O';
  block[1] = 'O';
  block[2] = 'B';
  block[3] = 'T';
  ooos::wire::Write16(block + 4, kOofsV2FormatVersion);
  block[6] = static_cast<uint8_t>(kind);
  block[7] = level;
  ooos::wire::Write16(block + 8, entry_count);
  ooos::wire::Write16(block + 10, key_bytes);
  ooos::wire::Write16(block + 12, value_bytes);
  ooos::wire::Write64(block + 16, generation);
  ooos::wire::Write64(block + 24, right_sibling);
  ooos::wire::Write64(block + 32, first_child);
}

void InitializeBitmapBlock(uint8_t* block, uint64_t group) {
  for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
    block[byte] = 0;
  block[0] = 'O';
  block[1] = 'O';
  block[2] = 'B';
  block[3] = 'M';
  ooos::wire::Write16(block + 4, kOofsV2FormatVersion);
  ooos::wire::Write16(block + 6, kOofsV2BitmapHeaderBytes);
  ooos::wire::Write64(block + 8, group);
}

bool InsertInternal(uint8_t* block, uint64_t block_number,
                    uint64_t volume_block_count, uint64_t old_generation,
                    uint64_t new_generation, OofsV2TreeKind kind,
                    uint16_t child_index, const uint8_t* separator_key,
                    uint64_t right_child) {
  OofsV2BtreePageView page{};
  if (DecodeOofsV2BtreePage(block, block_number, volume_block_count,
                            old_generation, kind, &page) !=
          OofsDiskStatus::kOk ||
      page.level == 0 || separator_key == nullptr || right_child == 0 ||
      child_index > page.entry_count) {
    return false;
  }
  const uint32_t stride = page.key_bytes + sizeof(uint64_t);
  const uint32_t capacity =
      (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) / stride;
  if (page.entry_count >= capacity) return false;
  uint8_t* entries = block + kOofsV2BtreePageHeaderBytes;
  if ((child_index != 0 &&
       CompareKey(kind, entries + (child_index - 1) * stride,
                  separator_key) >= 0) ||
      (child_index < page.entry_count &&
       CompareKey(kind, separator_key,
                  entries + child_index * stride) >= 0)) {
    return false;
  }
  for (uint32_t index = page.entry_count; index > child_index; --index) {
    for (uint32_t byte = 0; byte < stride; ++byte)
      entries[index * stride + byte] = entries[(index - 1) * stride + byte];
  }
  uint8_t* inserted = entries + child_index * stride;
  for (uint32_t byte = 0; byte < page.key_bytes; ++byte)
    inserted[byte] = separator_key[byte];
  ooos::wire::Write64(inserted + page.key_bytes, right_child);
  ooos::wire::Write16(block + 8, page.entry_count + 1);
  ooos::wire::Write64(block + 16, new_generation);
  return true;
}

OofsVolumeStatus MapJournalStatus(OofsJournalStatus status) {
  switch (status) {
    case OofsJournalStatus::kOk: return OofsVolumeStatus::kOk;
    case OofsJournalStatus::kInvalidArgument:
      return OofsVolumeStatus::kInvalidArgument;
    case OofsJournalStatus::kMalformed: return OofsVolumeStatus::kMalformed;
    case OofsJournalStatus::kIoError: return OofsVolumeStatus::kIoError;
    case OofsJournalStatus::kOutcomeUnknown:
      return OofsVolumeStatus::kOutcomeUnknown;
    case OofsJournalStatus::kTransactionTooLarge:
      return OofsVolumeStatus::kTransactionTooLarge;
  }
  return OofsVolumeStatus::kIoError;
}

}  // namespace

OofsVolumeStatus OofsVolume::Mount(
    OofsReadDeviceBlocks read_blocks, OofsWriteDeviceBlocks write_blocks,
    OofsFlushDevice flush, void* context, uint64_t device_first_block,
    uint64_t device_block_count, uint32_t device_block_size,
    uint64_t partition_first_block, uint64_t partition_block_count) {
  if (read_blocks == nullptr || write_blocks == nullptr || flush == nullptr ||
      device_block_size == 0 ||
      (device_block_size != 512 && device_block_size != 1024 &&
       device_block_size != 2048 && device_block_size != 4096) ||
      kOofsV2FilesystemBlockBytes % device_block_size != 0 ||
      device_block_count == 0 ||
      device_first_block > UINT64_MAX - device_block_count ||
      partition_block_count == 0 ||
      partition_first_block > device_block_count ||
      partition_block_count > device_block_count - partition_first_block) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  if (!flush(context)) return OofsVolumeStatus::kUnsupported;
  if (transaction_id_ != 0) ClearTransaction();
  for (SaveReceipt& receipt : save_receipts_) receipt = SaveReceipt{};
  save_receipt_count_ = 0;
  read_blocks_ = read_blocks;
  write_blocks_ = write_blocks;
  flush_ = flush;
  context_ = context;
  device_first_block_ = device_first_block;
  device_block_count_ = device_block_count;
  partition_first_block_ = partition_first_block;
  partition_block_count_ = partition_block_count;
  device_block_size_ = device_block_size;
  device_blocks_per_oofs_block_ =
      kOofsV2FilesystemBlockBytes / device_block_size;
  volume_block_count_ = partition_block_count / device_blocks_per_oofs_block_;
  if (workspace_ != nullptr)
    reader_.SetMountScratch(&workspace_->readonly_mount);
  if (partition_block_count % device_blocks_per_oofs_block_ != 0 ||
      volume_block_count_ <= kOofsV2FirstTreePageBlock) {
    return OofsVolumeStatus::kOutOfRange;
  }
  if (workspace_ != nullptr) {
    OofsJournalStatus journal_status = journal_.Initialize(
        JournalReadBlock, JournalWriteBlock, JournalFlush, this,
        volume_block_count_);
    if (journal_status != OofsJournalStatus::kOk)
      return MapJournalStatus(journal_status);
    journal_.SetScratch(&workspace_->journal);
    journal_status = journal_.Recover();
    if (journal_status != OofsJournalStatus::kOk)
      return MapJournalStatus(journal_status);
  }
  const OofsReadOnlyStatus read_status = reader_.Mount(
      ReadReaderBlocks, this, device_first_block_, device_block_count_,
      device_block_size_, partition_first_block_, partition_block_count_);
  return MapReaderStatus(read_status);
}

bool OofsVolume::JournalReadBlock(void* context, uint64_t block,
                                  uint8_t* output) {
  return static_cast<OofsVolume*>(context)->ReadVolumeBlock(block, output);
}

bool OofsVolume::ReadReaderBlocks(void* context, uint64_t first_block,
                                  uint32_t block_count, uint8_t* output,
                                  uint32_t capacity) {
  auto* volume = static_cast<OofsVolume*>(context);
  if (volume == nullptr || volume->read_blocks_ == nullptr || output == nullptr ||
      block_count == 0 || volume->device_block_size_ == 0 ||
      block_count > capacity / volume->device_block_size_ ||
      first_block > UINT64_MAX - block_count) {
    return false;
  }
  if (!volume->read_blocks_(volume->context_, first_block, block_count, output,
                            capacity)) {
    return false;
  }
  const uint64_t request_bytes =
      static_cast<uint64_t>(block_count) * volume->device_block_size_;
  const uint64_t request_end = first_block + block_count;
  for (uint32_t index = 0; index < volume->transaction_block_count_; ++index) {
    const uint64_t home_block = volume->transaction_blocks_[index].home_block;
    if (home_block > UINT64_MAX / volume->device_blocks_per_oofs_block_)
      return false;
    const uint64_t relative = home_block * volume->device_blocks_per_oofs_block_;
    if (volume->partition_first_block_ > UINT64_MAX - relative ||
        volume->device_first_block_ >
            UINT64_MAX - volume->partition_first_block_ - relative) {
      return false;
    }
    const uint64_t staged_first = volume->device_first_block_ +
                                  volume->partition_first_block_ + relative;
    if (staged_first > UINT64_MAX - volume->device_blocks_per_oofs_block_)
      return false;
    const uint64_t staged_end =
        staged_first + volume->device_blocks_per_oofs_block_;
    const uint64_t overlap_first =
        first_block > staged_first ? first_block : staged_first;
    const uint64_t overlap_end = request_end < staged_end ? request_end
                                                           : staged_end;
    if (overlap_first >= overlap_end) continue;
    const uint64_t output_offset =
        (overlap_first - first_block) * volume->device_block_size_;
    const uint64_t image_offset =
        (overlap_first - staged_first) * volume->device_block_size_;
    const uint64_t overlap_bytes =
        (overlap_end - overlap_first) * volume->device_block_size_;
    if (output_offset > request_bytes ||
        overlap_bytes > request_bytes - output_offset ||
        image_offset > kOofsV2FilesystemBlockBytes ||
        overlap_bytes > kOofsV2FilesystemBlockBytes - image_offset) {
      return false;
    }
    for (uint64_t byte = 0; byte < overlap_bytes; ++byte) {
      output[output_offset + byte] =
          volume->transaction_blocks_[index].image[image_offset + byte];
    }
  }
  return true;
}

bool OofsVolume::JournalWriteBlock(void* context, uint64_t block,
                                   const uint8_t* input) {
  return static_cast<OofsVolume*>(context)->WriteVolumeBlock(block, input);
}

bool OofsVolume::JournalFlush(void* context) {
  OofsVolume* volume = static_cast<OofsVolume*>(context);
  return volume->flush_ != nullptr && volume->flush_(volume->context_);
}

bool OofsVolume::ReadVolumeBlock(uint64_t block, uint8_t* output) {
  if (read_blocks_ == nullptr || output == nullptr ||
      block >= volume_block_count_ ||
      block > UINT64_MAX / device_blocks_per_oofs_block_) {
    return false;
  }
  for (uint32_t index = 0; index < transaction_block_count_; ++index) {
    if (transaction_blocks_[index].home_block == block) {
      for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
        output[byte] = transaction_blocks_[index].image[byte];
      return true;
    }
  }
  const uint64_t offset = block * device_blocks_per_oofs_block_;
  if (partition_first_block_ > UINT64_MAX - offset) return false;
  const uint64_t relative = partition_first_block_ + offset;
  if (device_first_block_ > UINT64_MAX - relative) return false;
  const uint64_t first = device_first_block_ + relative;
  const uint64_t device_end = device_first_block_ + device_block_count_;
  return first <= device_end &&
         device_blocks_per_oofs_block_ <= device_end - first &&
         read_blocks_(context_, first, device_blocks_per_oofs_block_, output,
                      kOofsV2FilesystemBlockBytes);
}

bool OofsVolume::WriteVolumeBlock(uint64_t block, const uint8_t* input) {
  if (write_blocks_ == nullptr || input == nullptr ||
      block >= volume_block_count_ ||
      block > UINT64_MAX / device_blocks_per_oofs_block_) {
    return false;
  }
  const uint64_t offset = block * device_blocks_per_oofs_block_;
  if (partition_first_block_ > UINT64_MAX - offset) return false;
  const uint64_t relative = partition_first_block_ + offset;
  if (device_first_block_ > UINT64_MAX - relative) return false;
  const uint64_t first = device_first_block_ + relative;
  const uint64_t device_end = device_first_block_ + device_block_count_;
  return first <= device_end &&
         device_blocks_per_oofs_block_ <= device_end - first &&
         write_blocks_(context_, first, device_blocks_per_oofs_block_, input,
                       kOofsV2FilesystemBlockBytes);
}

bool OofsVolume::FindLeaf(uint64_t root, OofsV2TreeKind kind,
                          const uint8_t* key, uint16_t key_bytes,
                          uint64_t* leaf_block, uint8_t* leaf_image,
                          uint64_t* path_blocks, uint16_t* path_children,
                          uint32_t path_capacity, uint32_t* path_count) {
  if (root < kOofsV2FirstTreePageBlock || key == nullptr ||
      leaf_block == nullptr || leaf_image == nullptr) {
    return false;
  }
  if (path_count != nullptr) {
    *path_count = 0;
    if (path_blocks == nullptr || path_children == nullptr ||
        path_capacity == 0) {
      return false;
    }
  }
  uint64_t current = root;
  for (uint32_t depth = 0; depth < kOofsV2MaximumTreeDepth; ++depth) {
    if (path_count != nullptr && depth >= path_capacity) {
      return false;
    }
    if (!ReadVolumeBlock(current, scratch_)) {
      return false;
    }
    OofsV2BtreePageView page{};
    const OofsDiskStatus decode_status = DecodeOofsV2BtreePage(
        scratch_, current, volume_block_count_, UINT64_MAX, kind, &page);
    if (decode_status != OofsDiskStatus::kOk || page.key_bytes != key_bytes) {
      return false;
    }
    if (page.level == 0) {
      *leaf_block = current;
      for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
        leaf_image[byte] = scratch_[byte];
      if (path_count != nullptr) {
        path_blocks[depth] = current;
        *path_count = depth + 1;
      }
      return true;
    }
    uint64_t child = page.first_child;
    uint16_t child_index = 0;
    for (uint32_t index = 0; index < page.entry_count; ++index) {
      const uint8_t* entry = page.entries + index * page.entry_stride;
      if (CompareKey(kind, key, entry) < 0) break;
      child = ooos::wire::Read64(entry + page.key_bytes);
      child_index = static_cast<uint16_t>(index + 1);
    }
    if (path_count != nullptr) {
      path_blocks[depth] = current;
      path_children[depth] = child_index;
    }
    current = child;
  }
  return false;
}

OofsVolumeStatus OofsVolume::Lookup(uint64_t parent_id, const uint8_t* name,
                                    uint8_t name_length,
                                    OofsReadOnlyEntry* entry) {
  return MapReaderStatus(reader_.Lookup(parent_id, name, name_length, entry));
}

OofsVolumeStatus OofsVolume::Enumerate(
    uint64_t parent_id, uint64_t cursor, uint16_t maximum_entries,
    OofsReadOnlyEntry* entries, uint16_t entry_capacity,
    uint16_t* entry_count, uint64_t* next_cursor) {
  return MapReaderStatus(reader_.Enumerate(
      parent_id, cursor, maximum_entries, entries, entry_capacity, entry_count,
      next_cursor));
}

OofsVolumeStatus OofsVolume::ReadRange(uint64_t object_id, uint64_t offset,
                                       uint8_t* output, uint32_t capacity,
                                       uint32_t* bytes_read) {
  return MapReaderStatus(
      reader_.ReadRange(object_id, offset, output, capacity, bytes_read));
}

OofsVolumeStatus OofsVolume::ReadMetadata(uint64_t object_id, uint8_t* output,
                                          uint32_t capacity,
                                          uint32_t* bytes_read) {
  if (!reader_.mounted()) return OofsVolumeStatus::kInvalidArgument;
  return MapReaderStatus(
      reader_.ReadMetadata(object_id, output, capacity, bytes_read));
}

OofsVolumeStatus OofsVolume::GetMetadataField(
    uint64_t object_id, const uint8_t* field_name,
    uint16_t field_name_length, uint8_t* encoded_value,
    uint32_t value_capacity, uint32_t* value_length, uint64_t* revision) {
  if (!reader_.mounted() || object_id == 0 || field_name == nullptr ||
      field_name_length == 0 || value_length == nullptr || revision == nullptr ||
      (value_capacity != 0 && encoded_value == nullptr)) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  *value_length = 0;
  uint64_t metadata_size = 0;
  OofsReadOnlyStatus status =
      reader_.MetadataInfo(object_id, &metadata_size, revision);
  if (status != OofsReadOnlyStatus::kOk) return MapReaderStatus(status);
  if (metadata_size == 0) return OofsVolumeStatus::kNotFound;
  if (metadata_size > UINT32_MAX || workspace_ == nullptr)
    return OofsVolumeStatus::kUnsupported;
  MutationBuffer<uint8_t> metadata(workspace_);
  if (!metadata.Initialize(metadata_size)) return OofsVolumeStatus::kNoSpace;
  uint32_t metadata_length = 0;
  OofsVolumeStatus read_status = ReadMetadata(
      object_id, metadata.begin(), static_cast<uint32_t>(metadata_size),
      &metadata_length);
  if (read_status != OofsVolumeStatus::kOk) return read_status;
  const ooos::ValueAllocator allocator{
      workspace_, AllocateSerializedValue, ReleaseSerializedValue};
  ooos::ValueDocument document{};
  if (ooos::DeserializeValue(metadata.begin(), metadata_length, allocator,
                             &document) != ooos::SerializationStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  if (document.root.type != ooos::ValueType::kMap) {
    ooos::ReleaseValueDocument(allocator, &document);
    return OofsVolumeStatus::kMalformed;
  }
  const ooos::Value* selected = nullptr;
  for (uint32_t index = 0; index < document.root.entry_count; ++index) {
    const ooos::ValueMapEntry& entry = document.root.entries[index];
    if (FieldNameMatches(entry, field_name, field_name_length)) {
      selected = entry.value;
      break;
    }
  }
  if (selected == nullptr) {
    ooos::ReleaseValueDocument(allocator, &document);
    return OofsVolumeStatus::kNotFound;
  }
  ooos::SerializedValue serialized{};
  const auto serialize_status =
      ooos::SerializeValue(*selected, allocator, &serialized);
  if (serialize_status != ooos::SerializationStatus::kOk) {
    ooos::ReleaseValueDocument(allocator, &document);
    return serialize_status == ooos::SerializationStatus::kOutOfMemory
               ? OofsVolumeStatus::kNoSpace
               : OofsVolumeStatus::kMalformed;
  }
  if (serialized.length > UINT32_MAX) {
    ooos::ReleaseSerializedValue(allocator, &serialized);
    ooos::ReleaseValueDocument(allocator, &document);
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  *value_length = static_cast<uint32_t>(serialized.length);
  if (serialized.length > value_capacity) {
    ooos::ReleaseSerializedValue(allocator, &serialized);
    ooos::ReleaseValueDocument(allocator, &document);
    return OofsVolumeStatus::kNoSpace;
  }
  for (uint32_t index = 0; index < *value_length; ++index)
    encoded_value[index] = serialized.data[index];
  ooos::ReleaseSerializedValue(allocator, &serialized);
  ooos::ReleaseValueDocument(allocator, &document);
  return OofsVolumeStatus::kOk;
}

OofsVolumeStatus OofsVolume::SetMetadataField(
    uint64_t object_id, const uint8_t* field_name,
    uint16_t field_name_length, const uint8_t* encoded_value,
    uint16_t value_length, uint64_t expected_revision,
    uint64_t* new_revision) {
  return SetMetadataFieldInternal(object_id, field_name, field_name_length,
                                  encoded_value, value_length,
                                  expected_revision, new_revision, false);
}

OofsVolumeStatus OofsVolume::SetPermissionsField(
    uint64_t object_id, const uint8_t* encoded_value, uint16_t value_length,
    uint64_t expected_revision, uint64_t* new_revision) {
  constexpr char kPermissionsField[] = "oo.permissions";
  return SetMetadataFieldInternal(
      object_id, reinterpret_cast<const uint8_t*>(kPermissionsField),
      sizeof(kPermissionsField) - 1, encoded_value, value_length,
      expected_revision, new_revision, true);
}

OofsVolumeStatus OofsVolume::SetMetadataFieldInternal(
    uint64_t object_id, const uint8_t* field_name,
    uint16_t field_name_length, const uint8_t* encoded_value,
    uint16_t value_length, uint64_t expected_revision,
    uint64_t* new_revision, bool allow_permissions) {
  if (!reader_.mounted() || object_id == 0 || field_name == nullptr ||
      field_name_length == 0 || encoded_value == nullptr || value_length == 0 ||
      expected_revision == 0 || new_revision == nullptr ||
      (IsManagedFieldName(field_name, field_name_length) &&
       !(allow_permissions &&
         IsPermissionsFieldName(field_name, field_name_length)))) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  if (workspace_ == nullptr || workspace_->allocate == nullptr ||
      workspace_->free == nullptr) {
    return OofsVolumeStatus::kUnsupported;
  }
  const ooos::ValueAllocator allocator{
      workspace_, AllocateSerializedValue, ReleaseSerializedValue};
  ooos::ValueDocument new_value{};
  if (ooos::DeserializeValue(encoded_value, value_length, allocator,
                             &new_value) != ooos::SerializationStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  uint64_t metadata_size = 0;
  uint64_t current_revision = 0;
  OofsReadOnlyStatus info_status =
      reader_.MetadataInfo(object_id, &metadata_size, &current_revision);
  if (info_status != OofsReadOnlyStatus::kOk) {
    ooos::ReleaseValueDocument(allocator, &new_value);
    return MapReaderStatus(info_status);
  }
  if (current_revision != expected_revision) {
    ooos::ReleaseValueDocument(allocator, &new_value);
    return OofsVolumeStatus::kConflict;
  }
  if (metadata_size > UINT32_MAX) {
    ooos::ReleaseValueDocument(allocator, &new_value);
    return OofsVolumeStatus::kUnsupported;
  }
  MutationBuffer<uint8_t> old_bytes(workspace_);
  if (metadata_size != 0 && !old_bytes.Initialize(metadata_size)) {
    ooos::ReleaseValueDocument(allocator, &new_value);
    return OofsVolumeStatus::kNoSpace;
  }
  ooos::ValueDocument old_document{};
  uint32_t old_count = 0;
  if (metadata_size != 0) {
    uint32_t bytes_read = 0;
    const OofsVolumeStatus read_status = ReadMetadata(
        object_id, old_bytes.begin(), static_cast<uint32_t>(metadata_size),
        &bytes_read);
    if (read_status != OofsVolumeStatus::kOk ||
        ooos::DeserializeValue(old_bytes.begin(), bytes_read, allocator,
                               &old_document) !=
            ooos::SerializationStatus::kOk ||
        old_document.root.type != ooos::ValueType::kMap) {
      if (old_document.allocation != nullptr)
        ooos::ReleaseValueDocument(allocator, &old_document);
      ooos::ReleaseValueDocument(allocator, &new_value);
      return read_status == OofsVolumeStatus::kOk ? OofsVolumeStatus::kMalformed
                                                   : read_status;
    }
    old_count = old_document.root.entry_count;
  }
  uint32_t replace_index = UINT32_MAX;
  for (uint32_t index = 0; index < old_count; ++index) {
    if (FieldNameMatches(old_document.root.entries[index], field_name,
                         field_name_length)) {
      replace_index = index;
      break;
    }
  }
  const uint32_t new_count =
      old_count + (replace_index == UINT32_MAX ? 1u : 0u);
  const uint64_t entries_size =
      static_cast<uint64_t>(new_count) * sizeof(ooos::ValueMapEntry);
  if (new_count < old_count || entries_size > UINT32_MAX) {
    if (metadata_size != 0)
      ooos::ReleaseValueDocument(allocator, &old_document);
    ooos::ReleaseValueDocument(allocator, &new_value);
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  auto* entries = static_cast<ooos::ValueMapEntry*>(
      workspace_->allocate(workspace_->allocator_context, entries_size));
  if (entries == nullptr && entries_size != 0) {
    if (metadata_size != 0)
      ooos::ReleaseValueDocument(allocator, &old_document);
    ooos::ReleaseValueDocument(allocator, &new_value);
    return OofsVolumeStatus::kNoSpace;
  }
  for (uint32_t index = 0; index < old_count; ++index)
    entries[index] = old_document.root.entries[index];
  if (replace_index == UINT32_MAX) {
    entries[old_count] =
        ooos::ValueMapEntry{field_name_length, field_name, &new_value.root};
  } else {
    entries[replace_index].value = &new_value.root;
  }
  ooos::Value map{};
  map.type = ooos::ValueType::kMap;
  map.entries = entries;
  map.entry_count = new_count;
  ooos::SerializedValue serialized{};
  const auto serialize_status =
      ooos::SerializeValue(map, allocator, &serialized);
  OofsVolumeStatus result = OofsVolumeStatus::kMalformed;
  if (serialize_status == ooos::SerializationStatus::kOk) {
    result = serialized.length > UINT32_MAX
                 ? OofsVolumeStatus::kTransactionTooLarge
                 : SetMetadata(object_id, serialized.data,
                               static_cast<uint32_t>(serialized.length),
                               expected_revision, new_revision);
    ooos::ReleaseSerializedValue(allocator, &serialized);
  } else if (serialize_status == ooos::SerializationStatus::kOutOfMemory) {
    result = OofsVolumeStatus::kNoSpace;
  }
  if (entries != nullptr)
    workspace_->free(workspace_->allocator_context, entries, entries_size);
  if (metadata_size != 0)
    ooos::ReleaseValueDocument(allocator, &old_document);
  ooos::ReleaseValueDocument(allocator, &new_value);
  return result;
}

OofsVolumeStatus OofsVolume::WriteRange(
    uint64_t object_id, uint64_t offset, const uint8_t* data, uint32_t length,
    uint64_t expected_revision, uint64_t* new_revision, uint64_t* new_size_out) {
  if (object_id == 0 || data == nullptr || length == 0 ||
      expected_revision == 0 ||
      new_revision == nullptr || new_size_out == nullptr ||
      offset > UINT64_MAX - length) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  if (workspace_ == nullptr) return OofsVolumeStatus::kUnsupported;
  if (offset + length > kOofsV2MaximumMutableFileBytes)
    return OofsVolumeStatus::kTransactionTooLarge;

  // Resolve the current size here; ReplaceFileData checks the revision again
  // immediately before it plans and commits the COW replacement.
  uint8_t object_key[8]{};
  ooos::wire::Write64(object_key, object_id);
  uint8_t catalog_image[kOofsV2FilesystemBlockBytes]{};
  if (!ReadVolumeBlock(kOofsV2RootCatalogBlock, catalog_image))
    return OofsVolumeStatus::kIoError;
  OofsV2RootCatalogView catalog{};
  if (DecodeOofsV2RootCatalog(catalog_image, volume_block_count_, &catalog) !=
      OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  uint64_t object_leaf = 0;
  uint8_t object_image[kOofsV2FilesystemBlockBytes]{};
  if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, object_key,
                sizeof(object_key), &object_leaf, object_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV2BtreePageView object_page{};
  if (DecodeOofsV2BtreePage(object_image, object_leaf, volume_block_count_,
                            catalog.generation, OofsV2TreeKind::kObject,
                            &object_page) != OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  uint8_t object_value[kOofsV2ObjectValueBytes]{};
  bool found_object = false;
  for (uint32_t index = 0; index < object_page.entry_count; ++index) {
    const uint8_t* record = object_page.entries + index * object_page.entry_stride;
    if (ooos::wire::Read64(record) != object_id) continue;
    OofsV2ObjectView object{};
    if (DecodeOofsV2ObjectValue(object_id, record + object_page.key_bytes,
                                &object) != OofsDiskStatus::kOk) {
      return OofsVolumeStatus::kMalformed;
    }
    if (object.kind != 2) return OofsVolumeStatus::kInvalidArgument;
    if (object.revision != expected_revision) return OofsVolumeStatus::kConflict;
    if (object.logical_size > kOofsV2MaximumMutableFileBytes)
      return OofsVolumeStatus::kMalformed;
    for (uint32_t byte = 0; byte < sizeof(object_value); ++byte)
      object_value[byte] = record[object_page.key_bytes + byte];
    found_object = true;
    break;
  }
  if (!found_object) return OofsVolumeStatus::kNotFound;
  const uint64_t old_size = ooos::wire::Read64(object_value + 24);
  const uint64_t new_size = old_size > offset + length ? old_size : offset + length;
  return ReplaceFileData(object_id, new_size, offset, data, length,
                         expected_revision, new_revision, new_size_out);
}

OofsVolumeStatus OofsVolume::Resize(uint64_t object_id, uint64_t new_size,
                                    uint64_t expected_revision,
                                    uint64_t* new_revision,
                                    uint64_t* committed_size) {
  if (object_id == 0 || expected_revision == 0 || new_revision == nullptr ||
      committed_size == nullptr ||
      new_size > kOofsV2MaximumMutableFileBytes) {
    return new_size > kOofsV2MaximumMutableFileBytes
               ? OofsVolumeStatus::kTransactionTooLarge
               : OofsVolumeStatus::kInvalidArgument;
  }
  if (workspace_ == nullptr) return OofsVolumeStatus::kUnsupported;
  return ReplaceFileData(object_id, new_size, 0, nullptr, 0,
                         expected_revision, new_revision, committed_size);
}

OofsVolumeStatus OofsVolume::SetMetadata(
    uint64_t object_id, const uint8_t* encoded, uint32_t encoded_length,
    uint64_t expected_revision, uint64_t* new_revision) {
  if (object_id == 0 || object_id >= (1ull << 63) ||
      expected_revision == 0 || new_revision == nullptr ||
      (encoded_length != 0 && encoded == nullptr)) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  if (workspace_ == nullptr) return OofsVolumeStatus::kUnsupported;
  if (encoded_length != 0 &&
      !IsObjectMetadataMap(workspace_, encoded, encoded_length)) {
    return OofsVolumeStatus::kMalformed;
  }
  uint64_t committed_size = 0;
  return ReplaceFileData(object_id, encoded_length, 0, encoded,
                         encoded_length, expected_revision, new_revision,
                         &committed_size, false, 0, nullptr, 0, true);
}

OofsVolumeStatus OofsVolume::ReplaceFileData(
    uint64_t object_id, uint64_t new_size, uint64_t write_offset,
    const uint8_t* write_data, uint32_t write_length,
    uint64_t expected_revision, uint64_t* new_revision,
    uint64_t* committed_size, bool remove_object,
    uint64_t remove_parent_id, const uint8_t* remove_name,
    uint8_t remove_name_length, bool metadata_update) {
  if (!reader_.mounted() || object_id == 0 ||
      (!metadata_update && new_size > kOofsV2MaximumMutableFileBytes) ||
      (metadata_update && new_size > UINT32_MAX) ||
      (write_length != 0 && write_data == nullptr) ||
      write_offset > new_size || write_length > new_size - write_offset ||
      expected_revision == 0 ||
      (remove_object &&
       (metadata_update || new_size != 0 || remove_parent_id == 0 ||
        !ValidName(remove_name, remove_name_length))) ||
      new_revision == nullptr || committed_size == nullptr) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  if (workspace_ == nullptr) return OofsVolumeStatus::kUnsupported;
  MutationBuffer<uint8_t> catalog_image_buffer(workspace_);
  if (!catalog_image_buffer.Initialize(kOofsV2FilesystemBlockBytes))
    return OofsVolumeStatus::kNoSpace;
  uint8_t* catalog_image = catalog_image_buffer.begin();
  if (!ReadVolumeBlock(kOofsV2RootCatalogBlock, catalog_image))
    return OofsVolumeStatus::kIoError;
  OofsV2RootCatalogView catalog{};
  if (DecodeOofsV2RootCatalog(catalog_image, volume_block_count_, &catalog) !=
      OofsDiskStatus::kOk || catalog.generation == UINT64_MAX) {
    return OofsVolumeStatus::kMalformed;
  }
  const uint64_t generation = catalog.generation + 1;

  uint8_t object_key[8]{};
  ooos::wire::Write64(object_key, object_id);
  uint64_t object_leaf = 0;
  MutationBuffer<uint8_t> object_image_buffer(workspace_);
  if (!object_image_buffer.Initialize(kOofsV2FilesystemBlockBytes))
    return OofsVolumeStatus::kNoSpace;
  uint8_t* object_image = object_image_buffer.begin();
  if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, object_key,
                sizeof(object_key), &object_leaf, object_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV2BtreePageView object_page{};
  if (DecodeOofsV2BtreePage(object_image, object_leaf, volume_block_count_,
                            catalog.generation, OofsV2TreeKind::kObject,
                            &object_page) != OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  uint32_t object_index = object_page.entry_count;
  OofsV2ObjectView object{};
  for (uint32_t index = 0; index < object_page.entry_count; ++index) {
    const uint8_t* record = object_page.entries + index * object_page.entry_stride;
    if (ooos::wire::Read64(record) == object_id) {
      object_index = index;
      if (DecodeOofsV2ObjectValue(object_id,
                                  record + object_page.key_bytes, &object) !=
          OofsDiskStatus::kOk) {
        return OofsVolumeStatus::kMalformed;
      }
      break;
    }
  }
  if (object_index == object_page.entry_count) return OofsVolumeStatus::kNotFound;
  if (!metadata_update && !remove_object && object.kind != 2)
    return OofsVolumeStatus::kInvalidArgument;
  if (object.revision != expected_revision) return OofsVolumeStatus::kConflict;
  const uint64_t old_stream_size =
      metadata_update ? object.metadata_size : object.logical_size;
  const uint64_t old_extent_size =
      metadata_update && old_stream_size <= kOofsV2ObjectInlineMetadataBytes
          ? 0
          : old_stream_size;
  const uint64_t stream_id =
      metadata_update ? object_id | (1ull << 63) : object_id;
  const uint64_t metadata_stream_id = object_id | (1ull << 63);
  const bool remove_external_metadata =
      remove_object &&
      object.metadata_size > kOofsV2ObjectInlineMetadataBytes;
  if ((!metadata_update && old_stream_size > kOofsV2MaximumMutableFileBytes) ||
      (metadata_update && old_stream_size > UINT32_MAX))
    return OofsVolumeStatus::kUnsupported;
  uint64_t next_revision = object.revision;
  if (!remove_object) {
    const OofsVolumeStatus revision_status = TransactionRevision(
        object_id, expected_revision, false, &next_revision);
    if (revision_status != OofsVolumeStatus::kOk) return revision_status;
  }
  if (workspace_->allocate == nullptr || workspace_->free == nullptr)
    return OofsVolumeStatus::kUnsupported;

  MutationBuffer<OofsV2ExtentView> old_extents(workspace_);
  uint32_t old_extent_count = 0;
  uint64_t old_logical_bytes = 0;
  uint64_t old_metadata_logical_bytes = 0;
  uint64_t extent_leaf = 0;
  uint64_t extent_path_blocks[kOofsV2MaximumTreeDepth]{};
  uint16_t extent_path_children[kOofsV2MaximumTreeDepth]{};
  uint32_t extent_path_count = 0;
  const uint64_t original_extent_root = catalog.extent_root;
  MutationBuffer<ExtentLeafMutation> removal_leaves(workspace_);
  uint32_t removal_leaf_count = 0;
  MutationBuffer<uint8_t> extent_image_buffer(workspace_);
  if (!extent_image_buffer.Initialize(kOofsV2FilesystemBlockBytes))
    return OofsVolumeStatus::kNoSpace;
  uint8_t* extent_image = extent_image_buffer.begin();
  uint8_t extent_key[kOofsV2ExtentKeyBytes]{};
  ooos::wire::Write64(extent_key, stream_id);
  auto scan_stream_leaves = [&](uint64_t target_stream, auto&& visitor) {
    if (catalog.extent_root == 0) return true;
    uint8_t key[kOofsV2ExtentKeyBytes]{};
    ooos::wire::Write64(key, target_stream);
    uint64_t leaf_block = 0;
    uint8_t image[kOofsV2FilesystemBlockBytes]{};
    if (!FindLeaf(catalog.extent_root, OofsV2TreeKind::kExtent, key,
                  sizeof(key), &leaf_block, image)) {
      return false;
    }
    for (uint64_t visited = 0; visited < volume_block_count_; ++visited) {
      OofsV2BtreePageView page{};
      if (DecodeOofsV2BtreePage(image, leaf_block, volume_block_count_,
                                catalog.generation, OofsV2TreeKind::kExtent,
                                &page) != OofsDiskStatus::kOk ||
          page.level != 0) {
        return false;
      }
      if (page.entry_count == 0) return true;
      const uint8_t* entries = image + kOofsV2BtreePageHeaderBytes;
      const uint64_t first_stream = ooos::wire::Read64(entries);
      const uint64_t last_stream = ooos::wire::Read64(
          entries + (page.entry_count - 1) * page.entry_stride);
      if (last_stream < target_stream) {
        if (page.right_sibling == 0) return true;
        leaf_block = page.right_sibling;
        if (!ReadVolumeBlock(leaf_block, image)) return false;
        continue;
      }
      if (first_stream > target_stream) return true;
      bool has_stream = false;
      for (uint32_t index = 0; index < page.entry_count; ++index) {
        if (ooos::wire::Read64(entries + index * page.entry_stride) ==
            target_stream) {
          has_stream = true;
          break;
        }
      }
      if (has_stream && !visitor(leaf_block, image, page)) {
        return false;
      }
      if (last_stream > target_stream || page.right_sibling == 0) return true;
      leaf_block = page.right_sibling;
      if (!ReadVolumeBlock(leaf_block, image)) {
        return false;
      }
    }
    return false;
  };
  if (remove_object) {
    uint32_t leaf_capacity = 0;
    uint64_t counted_leaf_blocks[kOofsV2JournalMaximumImages]{};
    bool too_many_leaves = false;
    auto count_stream = [&](uint64_t target_stream) {
      return scan_stream_leaves(
          target_stream,
          [&](uint64_t block, const uint8_t*,
              const OofsV2BtreePageView& page) {
            bool seen = false;
            for (uint32_t index = 0; index < leaf_capacity; ++index) {
              if (counted_leaf_blocks[index] == block) {
                seen = true;
                break;
              }
            }
            if (!seen) {
              if (leaf_capacity == kOofsV2JournalMaximumImages) {
                too_many_leaves = true;
                return false;
              }
              counted_leaf_blocks[leaf_capacity++] = block;
            }
            for (uint32_t index = 0; index < page.entry_count; ++index) {
              if (ooos::wire::Read64(page.entries +
                                     index * page.entry_stride) ==
                  target_stream) {
                ++old_extent_count;
              }
            }
            return old_extent_count <=
                       kOofsV2JournalMaximumImages *
                           kOofsV2ExtentLeafCapacity;
          });
    };
    const bool file_stream_counted = count_stream(stream_id);
    const bool metadata_stream_counted =
        !remove_external_metadata || count_stream(metadata_stream_id);
    if (!file_stream_counted || !metadata_stream_counted) {
      return too_many_leaves
                 ? OofsVolumeStatus::kTransactionTooLarge
                 : OofsVolumeStatus::kMalformed;
    }
    removal_leaf_count = leaf_capacity;
    if (!removal_leaves.Initialize(removal_leaf_count) ||
        !old_extents.Initialize(old_extent_count)) {
      return OofsVolumeStatus::kNoSpace;
    }
    uint32_t next_leaf = 0;
    old_extent_count = 0;
    auto collect_stream = [&](uint64_t target_stream, uint64_t stream_size,
                              uint64_t* logical_bytes) {
      return scan_stream_leaves(
          target_stream,
          [&](uint64_t block, const uint8_t*,
              const OofsV2BtreePageView& page) {
            ExtentLeafMutation* leaf = nullptr;
            for (uint32_t index = 0; index < next_leaf; ++index) {
              if (removal_leaves[index].block == block) {
                leaf = &removal_leaves[index];
                break;
              }
            }
            if (leaf == nullptr) {
              if (next_leaf >= removal_leaf_count) return false;
              leaf = &removal_leaves[next_leaf++];
              leaf->block = block;
              leaf->path_count = 0;
            }
            uint8_t first_key[kOofsV2ExtentKeyBytes]{};
            bool found_first = false;
            for (uint32_t index = 0; index < page.entry_count; ++index) {
              const uint8_t* item =
                  page.entries + index * page.entry_stride;
              if (ooos::wire::Read64(item) != target_stream) continue;
              OofsV2ExtentView extent{};
              if (DecodeOofsV2ExtentRecord(
                      item, item + page.key_bytes, volume_block_count_,
                      &extent) != OofsDiskStatus::kOk ||
                  extent.logical_offset != *logical_bytes ||
                  *logical_bytes > stream_size ||
                  extent.logical_bytes > stream_size - *logical_bytes) {
                return false;
              }
              if (!found_first) {
                for (uint32_t byte = 0; byte < sizeof(first_key); ++byte)
                  first_key[byte] = item[byte];
                found_first = true;
              }
              old_extents[old_extent_count++] = extent;
              *logical_bytes += extent.logical_bytes;
            }
            if (!found_first) return false;
            if (leaf->path_count == 0) {
              uint64_t located_leaf = 0;
              if (!FindLeaf(catalog.extent_root, OofsV2TreeKind::kExtent,
                            first_key, sizeof(first_key), &located_leaf,
                            leaf->image, leaf->path_blocks,
                            leaf->path_children, kOofsV2MaximumTreeDepth,
                            &leaf->path_count) ||
                  located_leaf != block) {
                return false;
              }
              leaf->block = located_leaf;
            }
            return true;
          });
    };
    if (!collect_stream(stream_id, old_extent_size, &old_logical_bytes) ||
        (remove_external_metadata &&
         !collect_stream(metadata_stream_id, object.metadata_size,
                         &old_metadata_logical_bytes)) ||
        next_leaf != removal_leaf_count) {
      return OofsVolumeStatus::kMalformed;
    }
  } else if (catalog.extent_root != 0) {
    if (!FindLeaf(catalog.extent_root, OofsV2TreeKind::kExtent, extent_key,
                  sizeof(extent_key), &extent_leaf, extent_image,
                  extent_path_blocks, extent_path_children,
                  kOofsV2MaximumTreeDepth, &extent_path_count)) {
      return OofsVolumeStatus::kMalformed;
    }
    OofsV2BtreePageView extent_page{};
    if (DecodeOofsV2BtreePage(extent_image, extent_leaf, volume_block_count_,
                              catalog.generation, OofsV2TreeKind::kExtent,
                              &extent_page) != OofsDiskStatus::kOk) {
      return OofsVolumeStatus::kMalformed;
    }
    if (remove_external_metadata) {
      if (extent_path_count > 1) return OofsVolumeStatus::kUnsupported;
      uint8_t metadata_key[kOofsV2ExtentKeyBytes]{};
      ooos::wire::Write64(metadata_key, metadata_stream_id);
      uint64_t metadata_leaf = 0;
      if (!FindLeaf(catalog.extent_root, OofsV2TreeKind::kExtent,
                    metadata_key, sizeof(metadata_key), &metadata_leaf,
                    workspace_->data) ||
          metadata_leaf != extent_leaf) {
        return OofsVolumeStatus::kUnsupported;
      }
    }
    for (uint32_t index = 0; index < extent_page.entry_count; ++index) {
      const uint8_t* item =
          extent_page.entries + index * extent_page.entry_stride;
      const uint64_t item_stream = ooos::wire::Read64(item);
      if (item_stream == stream_id ||
          (remove_external_metadata && item_stream == metadata_stream_id)) {
        ++old_extent_count;
      }
    }
    if (!old_extents.Initialize(old_extent_count))
      return OofsVolumeStatus::kNoSpace;
    old_extent_count = 0;
    for (uint32_t index = 0; index < extent_page.entry_count; ++index) {
      const uint8_t* item = extent_page.entries + index * extent_page.entry_stride;
      const uint64_t item_stream = ooos::wire::Read64(item);
      if (item_stream != stream_id &&
          (!remove_external_metadata || item_stream != metadata_stream_id)) {
        continue;
      }
      OofsV2ExtentView extent{};
      if (DecodeOofsV2ExtentRecord(item,
                                   item + extent_page.key_bytes,
                                   volume_block_count_, &extent) !=
          OofsDiskStatus::kOk) {
        return OofsVolumeStatus::kMalformed;
      }
      uint64_t* logical_bytes =
          item_stream == stream_id ? &old_logical_bytes
                                   : &old_metadata_logical_bytes;
      const uint64_t stream_size =
          item_stream == stream_id ? old_extent_size : object.metadata_size;
      if (extent.logical_offset != *logical_bytes ||
          *logical_bytes > stream_size ||
          extent.logical_bytes > stream_size - *logical_bytes) {
        return OofsVolumeStatus::kMalformed;
      }
      old_extents[old_extent_count++] = extent;
      *logical_bytes += extent.logical_bytes;
    }
    const uint64_t last_stream =
        extent_page.entry_count == 0
            ? 0
            : ooos::wire::Read64(extent_page.entries +
                                 (extent_page.entry_count - 1) *
                                     extent_page.entry_stride);
    if (old_extent_count != 0 &&
        (last_stream == stream_id ||
         (remove_external_metadata && last_stream == metadata_stream_id)) &&
        extent_page.right_sibling != 0) {
      uint8_t* sibling_image = workspace_->data;
      if (!ReadVolumeBlock(extent_page.right_sibling, sibling_image))
        return OofsVolumeStatus::kIoError;
      OofsV2BtreePageView sibling_page{};
      if (DecodeOofsV2BtreePage(
              sibling_image, extent_page.right_sibling, volume_block_count_,
              catalog.generation, OofsV2TreeKind::kExtent, &sibling_page) !=
              OofsDiskStatus::kOk ||
          sibling_page.entry_count == 0) {
        return OofsVolumeStatus::kMalformed;
      }
      const uint64_t first_sibling_stream =
          ooos::wire::Read64(sibling_page.entries);
      if (first_sibling_stream == stream_id ||
          (remove_external_metadata &&
           first_sibling_stream == metadata_stream_id))
        return OofsVolumeStatus::kUnsupported;
    }
  } else if (!old_extents.Initialize(0)) {
    return OofsVolumeStatus::kNoSpace;
  }
  if (old_logical_bytes != old_extent_size ||
      (old_extent_size == 0 && old_logical_bytes != 0)) {
    return OofsVolumeStatus::kMalformed;
  }
  if (remove_external_metadata &&
      (old_metadata_logical_bytes != object.metadata_size ||
       old_metadata_logical_bytes == 0)) {
    return OofsVolumeStatus::kMalformed;
  }
  if (!remove_external_metadata && old_metadata_logical_bytes != 0) {
    return OofsVolumeStatus::kMalformed;
  }
  if ((old_extent_size == 0 && !remove_external_metadata) !=
      (old_extent_count == 0)) {
    return OofsVolumeStatus::kMalformed;
  }

  if (catalog.allocation_bitmap_root == 0)
    return OofsVolumeStatus::kUnsupported;
  const uint64_t bitmap_group_count =
      1 + (volume_block_count_ - 1) / kOofsV2BitmapGroupBlocks;
  const uint32_t bitmap_state_capacity = static_cast<uint32_t>(
      bitmap_group_count < kOofsV2MutationMaximumBitmapStates
          ? bitmap_group_count
          : kOofsV2MutationMaximumBitmapStates);
  MutationBuffer<OofsMutationWorkspace::BitmapState> bitmap_states(workspace_);
  if (!bitmap_states.Initialize(bitmap_state_capacity))
    return OofsVolumeStatus::kNoSpace;
  for (OofsMutationWorkspace::BitmapState& state : bitmap_states) {
    state.occupied = false;
    state.dirty = false;
    state.pinned = false;
  }
  OofsVolumeStatus bitmap_status = OofsVolumeStatus::kOk;
  uint64_t bitmap_index_root_after_commit = catalog.allocation_bitmap_root;
  bool bitmap_index_leaf_modified = false;
  uint64_t bitmap_index_leaf_block = 0;
  MutationBuffer<uint8_t> bitmap_index_leaf_image(workspace_);
  bool bitmap_index_parent_modified[kOofsV2MaximumTreeDepth]{};
  uint64_t bitmap_index_parent_blocks[kOofsV2MaximumTreeDepth]{};
  uint32_t bitmap_index_parent_count = 0;
  MutationBuffer<uint8_t> bitmap_index_parent_images(workspace_);
  MutationBuffer<StagedTreePage> bitmap_index_staged_pages(workspace_);
  uint32_t bitmap_index_staged_page_count = 0;
  bool bitmap_group_created = false;
  uint64_t created_bitmap_group = UINT64_MAX;
  auto load_bitmap = [&](uint64_t group,
                         OofsMutationWorkspace::BitmapState** output) {
    *output = nullptr;
    for (OofsMutationWorkspace::BitmapState& state : bitmap_states) {
      if (state.occupied && state.group == group) {
        *output = &state;
        return true;
      }
    }
    uint8_t key[kOofsV2BitmapKeyBytes]{};
    ooos::wire::Write64(key, group);
    uint64_t index_leaf = 0;
    uint8_t index_image[kOofsV2FilesystemBlockBytes]{};
    if (!FindLeaf(catalog.allocation_bitmap_root, OofsV2TreeKind::kBitmap,
                  key, sizeof(key), &index_leaf, index_image)) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    OofsV2BtreePageView index_page{};
    if (DecodeOofsV2BtreePage(index_image, index_leaf, volume_block_count_,
                              catalog.generation, OofsV2TreeKind::kBitmap,
                              &index_page) != OofsDiskStatus::kOk) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    uint64_t bitmap_block = 0;
    for (uint32_t index = 0; index < index_page.entry_count; ++index) {
      const uint8_t* item =
          index_page.entries + index * index_page.entry_stride;
      if (ooos::wire::Read64(item) == group) {
        bitmap_block = ooos::wire::Read64(item + index_page.key_bytes);
        break;
      }
    }
    if (bitmap_block == 0) return true;
    OofsMutationWorkspace::BitmapState* free_state = nullptr;
    for (OofsMutationWorkspace::BitmapState& state : bitmap_states) {
      if (!state.occupied || (!state.dirty && !state.pinned)) {
        free_state = &state;
        break;
      }
    }
    if (free_state == nullptr) {
      bitmap_status = OofsVolumeStatus::kTransactionTooLarge;
      return false;
    }
    free_state->occupied = false;
    if (!ReadVolumeBlock(bitmap_block, free_state->image)) {
      bitmap_status = OofsVolumeStatus::kIoError;
      return false;
    }
    OofsV2BitmapView bitmap{};
    if (DecodeOofsV2BitmapBlock(free_state->image, group, &bitmap) !=
        OofsDiskStatus::kOk) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    free_state->occupied = true;
    free_state->dirty = false;
    free_state->pinned = false;
    free_state->group = group;
    free_state->block = bitmap_block;
    *output = free_state;
    return true;
  };
  auto reserve_group_block = [&](OofsMutationWorkspace::BitmapState* state,
                                 uint64_t* block_out) {
    if (state == nullptr || block_out == nullptr) return false;
    const uint64_t group_start = state->group * kOofsV2BitmapGroupBlocks;
    const uint64_t group_end =
        volume_block_count_ - group_start < kOofsV2BitmapGroupBlocks
            ? volume_block_count_
            : group_start + kOofsV2BitmapGroupBlocks;
    for (uint64_t block = group_start + 1; block < group_end; ++block) {
      const uint64_t bit = block - group_start;
      uint8_t& byte = state->image[kOofsV2BitmapHeaderBytes + bit / 8];
      const uint8_t mask = static_cast<uint8_t>(1u << (bit % 8));
      if ((byte & mask) != 0) continue;
      byte |= mask;
      state->dirty = true;
      *block_out = block;
      return true;
    }
    return false;
  };
  auto insert_bitmap_index = [&](uint64_t group, uint64_t bitmap_block,
                                 OofsMutationWorkspace::BitmapState* state) {
    uint8_t key[kOofsV2BitmapKeyBytes]{};
    uint8_t value[kOofsV2BitmapValueBytes]{};
    ooos::wire::Write64(key, group);
    ooos::wire::Write64(value, bitmap_block);
    if (catalog.allocation_bitmap_root == 0) {
      uint64_t root_block = 0;
      if (!reserve_group_block(state, &root_block)) {
        bitmap_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      if (!bitmap_index_staged_pages.Initialize(1)) {
        bitmap_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      StagedTreePage& root =
          bitmap_index_staged_pages[bitmap_index_staged_page_count++];
      root.block = root_block;
      InitializeBtreePage(root.image, OofsV2TreeKind::kBitmap, 0, 0,
                          kOofsV2BitmapKeyBytes, kOofsV2BitmapValueBytes,
                          generation, 0, 0);
      if (!InsertLeaf(root.image, root_block, volume_block_count_, generation,
                      generation, OofsV2TreeKind::kBitmap, key, sizeof(key),
                      value, sizeof(value))) {
        bitmap_status = OofsVolumeStatus::kMalformed;
        return false;
      }
      bitmap_index_root_after_commit = root_block;
      return true;
    }

    uint64_t path_blocks[kOofsV2MaximumTreeDepth]{};
    uint16_t path_children[kOofsV2MaximumTreeDepth]{};
    uint32_t path_count = 0;
    MutationBuffer<uint8_t> leaf_image(workspace_);
    if (!leaf_image.Initialize(kOofsV2FilesystemBlockBytes)) {
      bitmap_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    uint64_t leaf_block = 0;
    if (!FindLeaf(catalog.allocation_bitmap_root, OofsV2TreeKind::kBitmap,
                  key, sizeof(key), &leaf_block, leaf_image.begin(), path_blocks,
                  path_children, kOofsV2MaximumTreeDepth, &path_count) ||
        path_count == 0) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    OofsV2BtreePageView leaf_page{};
    if (DecodeOofsV2BtreePage(leaf_image.begin(), leaf_block, volume_block_count_,
                              catalog.generation, OofsV2TreeKind::kBitmap,
                              &leaf_page) != OofsDiskStatus::kOk) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    if (leaf_page.entry_count < kOofsV2BitmapIndexCapacity) {
      if (!InsertLeaf(leaf_image.begin(), leaf_block, volume_block_count_,
                      catalog.generation, generation,
                      OofsV2TreeKind::kBitmap, key, sizeof(key), value,
                      sizeof(value))) {
        bitmap_status = OofsVolumeStatus::kMalformed;
        return false;
      }
      if (!bitmap_index_leaf_image.Initialize(kOofsV2FilesystemBlockBytes)) {
        bitmap_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      bitmap_index_leaf_block = leaf_block;
      for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
        bitmap_index_leaf_image[byte] = leaf_image[byte];
      bitmap_index_leaf_modified = true;
      bitmap_index_root_after_commit = catalog.allocation_bitmap_root;
      return true;
    }

    if (path_count + 1 > UINT32_MAX / sizeof(StagedTreePage) ||
        !bitmap_index_staged_pages.Initialize(path_count + 1)) {
      bitmap_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    const uint32_t merged_count = leaf_page.entry_count + 1;
    MutationBuffer<uint8_t> merged_entries(workspace_);
    if (!merged_entries.Initialize(
            static_cast<uint64_t>(merged_count) *
            (kOofsV2BitmapKeyBytes + kOofsV2BitmapValueBytes))) {
      bitmap_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    const uint32_t stride = kOofsV2BitmapKeyBytes + kOofsV2BitmapValueBytes;
    uint32_t old_index = 0;
    uint32_t output_index = 0;
    bool inserted = false;
    while (old_index < leaf_page.entry_count || !inserted) {
      const uint8_t* old_entry =
          old_index < leaf_page.entry_count
              ? leaf_page.entries + old_index * leaf_page.entry_stride
              : nullptr;
      const bool take_new =
          !inserted &&
          (old_entry == nullptr || CompareKey(OofsV2TreeKind::kBitmap, key,
                                              old_entry) < 0);
      uint8_t* destination = merged_entries.begin() + output_index * stride;
      if (take_new) {
        for (uint32_t byte = 0; byte < sizeof(key); ++byte)
          destination[byte] = key[byte];
        for (uint32_t byte = 0; byte < sizeof(value); ++byte)
          destination[sizeof(key) + byte] = value[byte];
        inserted = true;
      } else {
        if (old_entry == nullptr ||
            CompareKey(OofsV2TreeKind::kBitmap, key, old_entry) == 0) {
          bitmap_status = OofsVolumeStatus::kMalformed;
          return false;
        }
        for (uint32_t byte = 0; byte < stride; ++byte)
          destination[byte] = old_entry[byte];
        ++old_index;
      }
      ++output_index;
    }

    uint64_t right_leaf_block = 0;
    if (!reserve_group_block(state, &right_leaf_block)) {
      bitmap_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    const uint32_t split_index = merged_count / 2;
    InitializeBtreePage(leaf_image.begin(), OofsV2TreeKind::kBitmap, 0,
                        static_cast<uint16_t>(split_index),
                        kOofsV2BitmapKeyBytes, kOofsV2BitmapValueBytes,
                        generation, right_leaf_block, 0);
    for (uint32_t byte = 0; byte < split_index * stride; ++byte)
      leaf_image[kOofsV2BtreePageHeaderBytes + byte] = merged_entries[byte];
    bitmap_index_leaf_block = leaf_block;
    if (!bitmap_index_leaf_image.Initialize(kOofsV2FilesystemBlockBytes)) {
      bitmap_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
      bitmap_index_leaf_image[byte] = leaf_image[byte];
    bitmap_index_leaf_modified = true;

    StagedTreePage& right_leaf =
        bitmap_index_staged_pages[bitmap_index_staged_page_count++];
    right_leaf.block = right_leaf_block;
    const uint32_t right_count = merged_count - split_index;
    InitializeBtreePage(right_leaf.image, OofsV2TreeKind::kBitmap, 0,
                        static_cast<uint16_t>(right_count),
                        kOofsV2BitmapKeyBytes, kOofsV2BitmapValueBytes,
                        generation, leaf_page.right_sibling, 0);
    for (uint32_t byte = 0; byte < right_count * stride; ++byte)
      right_leaf.image[kOofsV2BtreePageHeaderBytes + byte] =
          merged_entries[split_index * stride + byte];
    uint8_t separator_key[kOofsV2BitmapKeyBytes]{};
    for (uint32_t byte = 0; byte < sizeof(separator_key); ++byte)
      separator_key[byte] = merged_entries[split_index * stride + byte];
    uint64_t split_right_child = right_leaf_block;
    bool propagate_split = true;
    const uint32_t parent_count = path_count - 1;
    bitmap_index_parent_count = parent_count;
    if (parent_count != 0 &&
        !bitmap_index_parent_images.Initialize(
            static_cast<uint64_t>(parent_count) *
            kOofsV2FilesystemBlockBytes)) {
      bitmap_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    for (uint32_t parent_index = 0; parent_index < parent_count;
         ++parent_index) {
      bitmap_index_parent_blocks[parent_index] = path_blocks[parent_index];
      uint8_t* parent_image =
          bitmap_index_parent_images.begin() +
          static_cast<uint64_t>(parent_index) *
              kOofsV2FilesystemBlockBytes;
      if (!ReadVolumeBlock(path_blocks[parent_index], parent_image)) {
        bitmap_status = OofsVolumeStatus::kIoError;
        return false;
      }
    }
    for (int32_t parent_index = static_cast<int32_t>(parent_count) - 1;
         parent_index >= 0 && propagate_split; --parent_index) {
      uint8_t* parent_image =
          bitmap_index_parent_images.begin() +
          static_cast<uint64_t>(parent_index) *
              kOofsV2FilesystemBlockBytes;
      OofsV2BtreePageView parent_page{};
      if (DecodeOofsV2BtreePage(
              parent_image, path_blocks[parent_index], volume_block_count_,
              catalog.generation, OofsV2TreeKind::kBitmap, &parent_page) !=
          OofsDiskStatus::kOk) {
        bitmap_status = OofsVolumeStatus::kMalformed;
        return false;
      }
      const uint16_t child_index = path_children[parent_index];
      if (child_index > parent_page.entry_count) {
        bitmap_status = OofsVolumeStatus::kMalformed;
        return false;
      }
      const uint32_t internal_stride =
          kOofsV2BitmapKeyBytes + sizeof(uint64_t);
      if (parent_page.entry_count < kOofsV2BitmapIndexCapacity) {
        if (!InsertInternal(
                parent_image, path_blocks[parent_index], volume_block_count_,
                catalog.generation, generation, OofsV2TreeKind::kBitmap,
                child_index, separator_key, split_right_child)) {
          bitmap_status = OofsVolumeStatus::kMalformed;
          return false;
        }
        bitmap_index_parent_modified[parent_index] = true;
        propagate_split = false;
        break;
      }

      MutationBuffer<uint8_t> combined_internal(workspace_);
      const uint32_t combined_count = parent_page.entry_count + 1;
      if (!combined_internal.Initialize(
              static_cast<uint64_t>(combined_count) * internal_stride)) {
        bitmap_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      uint32_t old_internal_index = 0;
      for (uint32_t combined_index = 0; combined_index < combined_count;
           ++combined_index) {
        uint8_t* destination =
            combined_internal.begin() + combined_index * internal_stride;
        if (combined_index == child_index) {
          for (uint32_t byte = 0; byte < sizeof(separator_key); ++byte)
            destination[byte] = separator_key[byte];
          ooos::wire::Write64(destination + sizeof(separator_key),
                              split_right_child);
        } else {
          const uint8_t* source =
              parent_page.entries + old_internal_index * internal_stride;
          for (uint32_t byte = 0; byte < internal_stride; ++byte)
            destination[byte] = source[byte];
          ++old_internal_index;
        }
      }
      const uint32_t promote_index = combined_count / 2;
      const uint8_t* promoted =
          combined_internal.begin() + promote_index * internal_stride;
      for (uint32_t byte = 0; byte < sizeof(separator_key); ++byte)
        separator_key[byte] = promoted[byte];
      const uint64_t right_first_child =
          ooos::wire::Read64(promoted + sizeof(separator_key));
      uint64_t right_internal_block = 0;
      if (!reserve_group_block(state, &right_internal_block)) {
        bitmap_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      InitializeBtreePage(
          parent_image, OofsV2TreeKind::kBitmap, parent_page.level,
          static_cast<uint16_t>(promote_index), kOofsV2BitmapKeyBytes, 0,
          generation, 0, parent_page.first_child);
      for (uint32_t byte = 0; byte < promote_index * internal_stride; ++byte)
        parent_image[kOofsV2BtreePageHeaderBytes + byte] =
            combined_internal[byte];
      bitmap_index_parent_modified[parent_index] = true;
      StagedTreePage& right_internal =
          bitmap_index_staged_pages[bitmap_index_staged_page_count++];
      right_internal.block = right_internal_block;
      const uint32_t right_internal_count =
          combined_count - promote_index - 1;
      InitializeBtreePage(
          right_internal.image, OofsV2TreeKind::kBitmap, parent_page.level,
          static_cast<uint16_t>(right_internal_count),
          kOofsV2BitmapKeyBytes, 0, generation, 0, right_first_child);
      for (uint32_t byte = 0; byte < right_internal_count * internal_stride;
           ++byte) {
        right_internal.image[kOofsV2BtreePageHeaderBytes + byte] =
            combined_internal[(promote_index + 1) * internal_stride + byte];
      }
      split_right_child = right_internal_block;
    }
    if (propagate_split) {
      const uint8_t root_level =
          parent_count == 0
              ? 0
              : bitmap_index_parent_images.begin()[7];
      if (root_level >= kOofsV2MaximumTreeLevel) {
        bitmap_status = OofsVolumeStatus::kTransactionTooLarge;
        return false;
      }
      uint64_t root_block = 0;
      if (!reserve_group_block(state, &root_block)) {
        bitmap_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      StagedTreePage& root =
          bitmap_index_staged_pages[bitmap_index_staged_page_count++];
      root.block = root_block;
      InitializeBtreePage(root.image, OofsV2TreeKind::kBitmap,
                          root_level + 1, 1, kOofsV2BitmapKeyBytes, 0,
                          generation, 0, path_blocks[0]);
      uint8_t* root_entry =
          root.image + kOofsV2BtreePageHeaderBytes;
      for (uint32_t byte = 0; byte < sizeof(separator_key); ++byte)
        root_entry[byte] = separator_key[byte];
      ooos::wire::Write64(root_entry + sizeof(separator_key),
                          split_right_child);
      bitmap_index_root_after_commit = root_block;
    } else {
      bitmap_index_root_after_commit = catalog.allocation_bitmap_root;
    }
    return true;
  };
  auto create_bitmap_group = [&](uint64_t group,
                                 OofsMutationWorkspace::BitmapState** output) {
    *output = nullptr;
    if (bitmap_group_created) {
      bitmap_status = OofsVolumeStatus::kTransactionTooLarge;
      return false;
    }
    OofsMutationWorkspace::BitmapState* state = nullptr;
    for (OofsMutationWorkspace::BitmapState& candidate : bitmap_states) {
      if (!candidate.occupied ||
          (!candidate.dirty && !candidate.pinned)) {
        state = &candidate;
        break;
      }
    }
    if (state == nullptr) {
      bitmap_status = OofsVolumeStatus::kTransactionTooLarge;
      return false;
    }
    if (group == 0 || group > UINT64_MAX / kOofsV2BitmapGroupBlocks) {
      bitmap_status = OofsVolumeStatus::kOutOfRange;
      return false;
    }
    const uint64_t group_start = group * kOofsV2BitmapGroupBlocks;
    if (group_start >= volume_block_count_) {
      bitmap_status = OofsVolumeStatus::kOutOfRange;
      return false;
    }
    state->occupied = true;
    state->dirty = true;
    state->pinned = true;
    state->group = group;
    state->block = group_start;
    InitializeBitmapBlock(state->image, group);
    state->image[kOofsV2BitmapHeaderBytes] |= 1;
    if (!insert_bitmap_index(group, group_start, state)) return false;
    bitmap_group_created = true;
    created_bitmap_group = group;
    *output = state;
    return true;
  };
  for (uint32_t index = 0; index < old_extent_count; ++index) {
    OofsMutationWorkspace::BitmapState* state = nullptr;
    const uint64_t group =
        old_extents[index].physical_start_block / kOofsV2BitmapGroupBlocks;
    if (!load_bitmap(group, &state)) return bitmap_status;
    if (state == nullptr) return bitmap_status;
    state->pinned = true;
  }
  auto set_bit = [&](uint64_t block, bool allocated) {
    OofsMutationWorkspace::BitmapState* state = nullptr;
    if (!load_bitmap(block / kOofsV2BitmapGroupBlocks, &state)) return false;
    if (state == nullptr) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    const uint64_t bit = block % kOofsV2BitmapGroupBlocks;
    uint8_t& byte = state->image[kOofsV2BitmapHeaderBytes + bit / 8];
    const uint8_t mask = static_cast<uint8_t>(1u << (bit % 8));
    if (allocated) byte |= mask;
    else byte &= static_cast<uint8_t>(~mask);
    state->dirty = true;
    return true;
  };
  auto allocate_run = [&](uint32_t block_count, uint64_t* allocated_block,
                          uint32_t* allocated_count) {
    if (allocated_count != nullptr) *allocated_count = 0;
    if (allocated_block == nullptr || block_count == 0 ||
        allocated_count == nullptr ||
        block_count > kOofsV2BitmapGroupBlocks) {
      bitmap_status = OofsVolumeStatus::kInvalidArgument;
      return false;
    }
    const uint64_t group_count =
        1 + (volume_block_count_ - 1) / kOofsV2BitmapGroupBlocks;
    for (uint64_t group = 0; group < group_count; ++group) {
      OofsMutationWorkspace::BitmapState* state = nullptr;
      if (!load_bitmap(group, &state)) return false;
      if (state == nullptr &&
          !create_bitmap_group(group, &state)) {
        return false;
      }
      if (state == nullptr) {
        bitmap_status = OofsVolumeStatus::kMalformed;
        return false;
      }
      const uint64_t group_start = group * kOofsV2BitmapGroupBlocks;
      const uint64_t first = group_start < kOofsV2FirstTreePageBlock
                                 ? kOofsV2FirstTreePageBlock
                                 : group_start;
      const uint64_t group_end =
          volume_block_count_ - group_start < kOofsV2BitmapGroupBlocks
              ? volume_block_count_
              : group_start + kOofsV2BitmapGroupBlocks;
      uint32_t free_run = 0;
      uint64_t free_run_start = 0;
      for (uint64_t block = first; block < group_end; ++block) {
        const uint64_t bit = block - group_start;
        const bool occupied =
            ((state->image[kOofsV2BitmapHeaderBytes + bit / 8] >>
              (bit % 8)) & 1u) != 0;
        if (occupied) {
          free_run = 0;
          continue;
        }
        if (free_run == 0) free_run_start = block;
        ++free_run;
        const bool complete = free_run == block_count;
        const bool new_group_remainder =
            group == created_bitmap_group && block + 1 == group_end &&
            free_run != 0;
        if (!complete && !new_group_remainder) continue;
        const uint32_t allocated = complete ? block_count : free_run;
        for (uint32_t index = 0; index < allocated; ++index) {
          if (!set_bit(free_run_start + index, true)) return false;
        }
        *allocated_block = free_run_start;
        *allocated_count = allocated;
        return true;
      }
    }
    return true;
  };
  struct NewDataExtent {
    uint64_t logical_offset;
    uint64_t physical_start_block;
    uint64_t logical_bytes;
    uint32_t block_count;
  };
  uint32_t new_extent_count = 0;
  const uint64_t new_extent_size =
      metadata_update && new_size <= kOofsV2ObjectInlineMetadataBytes
          ? 0
          : new_size;
  const uint64_t rounded_new_blocks =
      new_extent_size / kOofsV2FilesystemBlockBytes +
      (new_extent_size % kOofsV2FilesystemBlockBytes != 0 ? 1 : 0);
  const uint32_t new_data_blocks = static_cast<uint32_t>(rounded_new_blocks);
  const uint32_t minimum_extent_capacity =
      new_data_blocks == 0
          ? 0
          : static_cast<uint32_t>(
                1 + (static_cast<uint64_t>(new_data_blocks) - 1) /
                        kOofsV2BitmapGroupBlocks);
  const uint32_t new_extent_capacity =
      new_data_blocks == 0
          ? 0
          : minimum_extent_capacity < kOofsV2ExtentLeafCapacity
                ? minimum_extent_capacity + 1
                : kOofsV2ExtentLeafCapacity;
  MutationBuffer<NewDataExtent> new_extents(workspace_);
  if (!new_extents.Initialize(new_extent_capacity))
    return OofsVolumeStatus::kNoSpace;
  uint32_t blocks_left = new_data_blocks;
  uint64_t logical_block = 0;
  while (blocks_left != 0) {
    const uint32_t run_blocks =
        blocks_left > kOofsV2BitmapGroupBlocks
            ? static_cast<uint32_t>(kOofsV2BitmapGroupBlocks)
            : blocks_left;
    uint64_t physical_start = 0;
    uint32_t allocated_blocks = 0;
    if (!allocate_run(run_blocks, &physical_start, &allocated_blocks))
      return bitmap_status;
    if (physical_start == 0) return OofsVolumeStatus::kNoSpace;
    if (allocated_blocks == 0 || new_extent_count >= new_extent_capacity)
      return OofsVolumeStatus::kTransactionTooLarge;
    NewDataExtent& extent = new_extents[new_extent_count++];
    extent.logical_offset = logical_block * kOofsV2FilesystemBlockBytes;
    extent.physical_start_block = physical_start;
    extent.block_count = allocated_blocks;
    const uint64_t extent_capacity =
        static_cast<uint64_t>(allocated_blocks) *
        kOofsV2FilesystemBlockBytes;
    extent.logical_bytes =
        new_extent_size - extent.logical_offset < extent_capacity
                               ? new_extent_size - extent.logical_offset
                               : extent_capacity;
    logical_block += allocated_blocks;
    blocks_left -= allocated_blocks;
  }
  for (uint32_t extent_index = 0; extent_index < old_extent_count;
       ++extent_index) {
    for (uint32_t index = 0; index < old_extents[extent_index].block_count;
         ++index) {
      if (!set_bit(old_extents[extent_index].physical_start_block + index,
                   false)) {
        return bitmap_status;
      }
    }
  }
  catalog.allocation_bitmap_root = bitmap_index_root_after_commit;

  if (new_extent_size != 0) {
    uint8_t* data_block = workspace_->data;
    for (uint32_t index = 0; index < new_data_blocks; ++index) {
      const uint64_t logical_offset =
          static_cast<uint64_t>(index) * kOofsV2FilesystemBlockBytes;
      for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
        data_block[byte] = 0;
      if (!metadata_update && logical_offset < object.logical_size) {
        const uint32_t old_bytes = static_cast<uint32_t>(
            object.logical_size - logical_offset < kOofsV2FilesystemBlockBytes
                ? object.logical_size - logical_offset
                : kOofsV2FilesystemBlockBytes);
        uint32_t bytes_read = 0;
        const OofsVolumeStatus read_status = ReadRange(
            object_id, logical_offset, data_block, old_bytes, &bytes_read);
        if (read_status != OofsVolumeStatus::kOk || bytes_read != old_bytes)
          return read_status == OofsVolumeStatus::kOk
                     ? OofsVolumeStatus::kMalformed
                     : read_status;
      }
      const uint64_t block_end = logical_offset + kOofsV2FilesystemBlockBytes;
      const uint64_t write_end = write_offset + write_length;
      const uint64_t overlap_start =
          logical_offset > write_offset ? logical_offset : write_offset;
      const uint64_t overlap_end = block_end < write_end ? block_end : write_end;
      for (uint64_t position = overlap_start; position < overlap_end; ++position)
        data_block[position - logical_offset] =
            write_data[position - write_offset];
      uint64_t physical_block = 0;
      for (uint32_t extent_index = 0; extent_index < new_extent_count;
           ++extent_index) {
        const NewDataExtent& extent = new_extents[extent_index];
        const uint64_t first_logical_block =
            extent.logical_offset / kOofsV2FilesystemBlockBytes;
        if (index >= first_logical_block &&
            index - first_logical_block < extent.block_count) {
          physical_block = extent.physical_start_block +
                           index - first_logical_block;
          break;
        }
      }
      if (physical_block == 0 || !WriteVolumeBlock(physical_block, data_block))
        return OofsVolumeStatus::kIoError;
    }
    if (!flush_(context_)) return OofsVolumeStatus::kIoError;
  }

  MutationBuffer<uint8_t> updated_extent_image_buffer(workspace_);
  if (!updated_extent_image_buffer.Initialize(kOofsV2FilesystemBlockBytes))
    return OofsVolumeStatus::kNoSpace;
  uint8_t* updated_extent_image = updated_extent_image_buffer.begin();
  uint64_t updated_extent_leaf = extent_leaf;
  bool has_extent_update = false;
  bool modified_parent[kOofsV2MaximumTreeDepth]{};
  MutationBuffer<uint8_t> parent_images(workspace_);
  MutationBuffer<StagedTreePage> staged_tree_pages(workspace_);
  uint32_t staged_tree_page_count = 0;
  MutationBuffer<TreePageMutation> removal_parent_pages(workspace_);
  uint32_t removal_parent_count = 0;
  MutationBuffer<TreeSiblingMutation> removal_sibling_pages(workspace_);
  uint32_t removal_sibling_count = 0;

  if (remove_object) {
    uint64_t parent_reference_count = 0;
    for (uint32_t leaf_index = 0; leaf_index < removal_leaf_count;
         ++leaf_index) {
      const ExtentLeafMutation& leaf = removal_leaves[leaf_index];
      if (leaf.path_count == 0 || leaf.path_count > kOofsV2MaximumTreeDepth)
        return OofsVolumeStatus::kMalformed;
      parent_reference_count += leaf.path_count - 1;
    }
    uint32_t unique_parent_count = 0;
    for (uint32_t leaf_index = 0; leaf_index < removal_leaf_count;
         ++leaf_index) {
      const ExtentLeafMutation& leaf = removal_leaves[leaf_index];
      for (uint32_t path_index = 0; path_index + 1 < leaf.path_count;
           ++path_index) {
        const uint64_t block = leaf.path_blocks[path_index];
        bool seen = false;
        for (uint32_t prior_leaf = 0; prior_leaf <= leaf_index && !seen;
             ++prior_leaf) {
          const ExtentLeafMutation& prior = removal_leaves[prior_leaf];
          const uint32_t path_limit =
              prior_leaf == leaf_index ? path_index : prior.path_count - 1;
          for (uint32_t prior_path = 0; prior_path < path_limit; ++prior_path) {
            if (prior.path_blocks[prior_path] == block) {
              seen = true;
              break;
            }
          }
        }
        if (!seen) ++unique_parent_count;
      }
    }
    if (unique_parent_count > parent_reference_count ||
        !removal_parent_pages.Initialize(unique_parent_count)) {
      return OofsVolumeStatus::kNoSpace;
    }
    for (uint32_t leaf_index = 0; leaf_index < removal_leaf_count;
         ++leaf_index) {
      const ExtentLeafMutation& leaf = removal_leaves[leaf_index];
      for (uint32_t path_index = 0; path_index + 1 < leaf.path_count;
           ++path_index) {
        const uint64_t block = leaf.path_blocks[path_index];
        bool present = false;
        for (uint32_t parent_index = 0;
             parent_index < removal_parent_count; ++parent_index) {
          if (removal_parent_pages[parent_index].block == block) {
            present = true;
            break;
          }
        }
        if (present) continue;
        TreePageMutation& parent =
            removal_parent_pages[removal_parent_count++];
        parent.block = block;
        parent.dirty = false;
        parent.freed = false;
        if (!ReadVolumeBlock(block, parent.image))
          return OofsVolumeStatus::kIoError;
      }
    }
    auto find_parent_page = [&](uint64_t block) -> TreePageMutation* {
      for (uint32_t index = 0; index < removal_parent_count; ++index) {
        if (removal_parent_pages[index].block == block)
          return &removal_parent_pages[index];
      }
      return nullptr;
    };
    auto find_removal_leaf = [&](uint64_t block) -> ExtentLeafMutation* {
      for (uint32_t index = 0; index < removal_leaf_count; ++index) {
        if (removal_leaves[index].block == block)
          return &removal_leaves[index];
      }
      return nullptr;
    };
    for (uint32_t reverse = removal_leaf_count; reverse != 0; --reverse) {
      ExtentLeafMutation& leaf = removal_leaves[reverse - 1];
      OofsV2BtreePageView old_page{};
      if (DecodeOofsV2BtreePage(leaf.image, leaf.block, volume_block_count_,
                                catalog.generation, OofsV2TreeKind::kExtent,
                                &old_page) != OofsDiskStatus::kOk) {
        return OofsVolumeStatus::kMalformed;
      }
      uint8_t old_minimum[kOofsV2ExtentKeyBytes]{};
      if (old_page.entry_count != 0) {
        for (uint32_t byte = 0; byte < sizeof(old_minimum); ++byte)
          old_minimum[byte] = leaf.image[kOofsV2BtreePageHeaderBytes + byte];
      }
      uint8_t* entries = leaf.image + kOofsV2BtreePageHeaderBytes;
      uint32_t entry_count = old_page.entry_count;
      for (uint32_t index = 0; index < entry_count;) {
        const uint64_t item_stream = ooos::wire::Read64(entries + index *
                                                        old_page.entry_stride);
        if (item_stream != object_id &&
            (!remove_external_metadata ||
             item_stream != metadata_stream_id)) {
          ++index;
          continue;
        }
        for (uint32_t move = index; move + 1 < entry_count; ++move) {
          for (uint32_t byte = 0; byte < old_page.entry_stride; ++byte)
            entries[move * old_page.entry_stride + byte] =
                entries[(move + 1) * old_page.entry_stride + byte];
        }
        --entry_count;
        for (uint32_t byte = 0; byte < old_page.entry_stride; ++byte)
          entries[entry_count * old_page.entry_stride + byte] = 0;
      }
      if (entry_count == old_page.entry_count) return OofsVolumeStatus::kMalformed;
      ooos::wire::Write16(leaf.image + 8, static_cast<uint16_t>(entry_count));
      if (entry_count == 0) {
        if (leaf.path_count == 1) {
          if (catalog.extent_root != leaf.block)
            return OofsVolumeStatus::kMalformed;
          if (!set_bit(leaf.block, false)) return bitmap_status;
          catalog.extent_root = 0;
          continue;
        }
        uint64_t child_block = leaf.block;
        for (int32_t path_index =
                 static_cast<int32_t>(leaf.path_count) - 2;
             path_index >= 0; --path_index) {
          TreePageMutation* parent =
              find_parent_page(leaf.path_blocks[path_index]);
          if (parent == nullptr || parent->freed)
            return OofsVolumeStatus::kMalformed;
          OofsV2BtreePageView parent_view{};
          if (DecodeOofsV2BtreePage(
                  parent->image, parent->block, volume_block_count_,
                  generation, OofsV2TreeKind::kExtent, &parent_view) !=
              OofsDiskStatus::kOk) {
            return OofsVolumeStatus::kMalformed;
          }
          const uint16_t child_index = leaf.path_children[path_index];
          if (child_index > parent_view.entry_count) {
            return OofsVolumeStatus::kMalformed;
          }
          if (parent_view.entry_count == 0) {
            if (parent_view.first_child != child_block)
              return OofsVolumeStatus::kMalformed;
            parent->freed = true;
            parent->dirty = false;
            if (!set_bit(parent->block, false)) return bitmap_status;
            child_block = parent->block;
            if (path_index == 0) catalog.extent_root = 0;
            continue;
          }
          bool parent_became_empty = false;
          if (!RemoveInternalChild(parent->image, parent->block,
                                   volume_block_count_, generation, generation,
                                   OofsV2TreeKind::kExtent, child_index,
                                   &parent_became_empty) ||
              parent_became_empty) {
            return OofsVolumeStatus::kMalformed;
          }
          parent->dirty = true;
          break;
        }
        if (!set_bit(leaf.block, false)) return bitmap_status;
      } else {
        ooos::wire::Write64(leaf.image + 16, generation);
        bool minimum_changed = false;
        for (uint32_t byte = 0; byte < sizeof(old_minimum); ++byte) {
          if (old_minimum[byte] != entries[byte]) {
            minimum_changed = true;
            break;
          }
        }
        if (minimum_changed) {
          for (int32_t path_index =
                   static_cast<int32_t>(leaf.path_count) - 2;
               path_index >= 0; --path_index) {
            TreePageMutation* parent =
                find_parent_page(leaf.path_blocks[path_index]);
            if (parent == nullptr || parent->freed)
              return OofsVolumeStatus::kMalformed;
            OofsV2BtreePageView parent_view{};
            if (DecodeOofsV2BtreePage(
                    parent->image, parent->block, volume_block_count_,
                    generation, OofsV2TreeKind::kExtent, &parent_view) !=
                OofsDiskStatus::kOk) {
              return OofsVolumeStatus::kMalformed;
            }
            const uint16_t child_index = leaf.path_children[path_index];
            if (child_index > parent_view.entry_count)
              return OofsVolumeStatus::kMalformed;
            if (child_index == 0) continue;
            uint8_t* separator =
                parent->image + kOofsV2BtreePageHeaderBytes +
                static_cast<uint32_t>(child_index - 1) *
                    (parent_view.key_bytes + sizeof(uint64_t));
            for (uint32_t byte = 0; byte < sizeof(old_minimum); ++byte)
              separator[byte] = entries[byte];
            ooos::wire::Write64(parent->image + 16, generation);
            parent->dirty = true;
            break;
          }
        }
      }
    }
    auto find_previous_leaf = [&](uint64_t target, uint64_t* previous) {
      *previous = 0;
      if (original_extent_root == 0) return true;
      uint8_t first_key[kOofsV2ExtentKeyBytes]{};
      uint64_t current = 0;
      uint8_t image[kOofsV2FilesystemBlockBytes]{};
      if (!FindLeaf(original_extent_root, OofsV2TreeKind::kExtent, first_key,
                    sizeof(first_key), &current, image)) {
        return false;
      }
      for (uint64_t visited = 0; visited < volume_block_count_; ++visited) {
        OofsV2BtreePageView page{};
        if (DecodeOofsV2BtreePage(image, current, volume_block_count_,
                                  catalog.generation,
                                  OofsV2TreeKind::kExtent, &page) !=
                OofsDiskStatus::kOk ||
            page.level != 0) {
          return false;
        }
        if (page.right_sibling == target) {
          *previous = current;
          return true;
        }
        if (page.right_sibling == 0) return true;
        current = page.right_sibling;
        if (!ReadVolumeBlock(current, image)) return false;
      }
      return false;
    };
    uint32_t external_sibling_count = 0;
    for (uint32_t leaf_index = 0; leaf_index < removal_leaf_count;
         ++leaf_index) {
      const ExtentLeafMutation& leaf = removal_leaves[leaf_index];
      if (ooos::wire::Read16(leaf.image + 8) != 0) continue;
      uint64_t previous = 0;
      if (!find_previous_leaf(leaf.block, &previous))
        return OofsVolumeStatus::kMalformed;
      if (previous != 0 && find_removal_leaf(previous) == nullptr)
        ++external_sibling_count;
    }
    if (!removal_sibling_pages.Initialize(external_sibling_count))
      return OofsVolumeStatus::kNoSpace;
    for (uint32_t reverse = removal_leaf_count; reverse != 0; --reverse) {
      ExtentLeafMutation& leaf = removal_leaves[reverse - 1];
      if (ooos::wire::Read16(leaf.image + 8) != 0) continue;
      uint64_t previous = 0;
      if (!find_previous_leaf(leaf.block, &previous))
        return OofsVolumeStatus::kMalformed;
      if (previous == 0) continue;
      const uint64_t successor = ooos::wire::Read64(leaf.image + 24);
      ExtentLeafMutation* previous_target = find_removal_leaf(previous);
      if (previous_target != nullptr) {
        if (ooos::wire::Read64(previous_target->image + 24) != leaf.block)
          return OofsVolumeStatus::kMalformed;
        ooos::wire::Write64(previous_target->image + 24, successor);
        ooos::wire::Write64(previous_target->image + 16, generation);
        continue;
      }
      bool already_staged = false;
      for (uint32_t sibling_index = 0;
           sibling_index < removal_sibling_count; ++sibling_index) {
        if (removal_sibling_pages[sibling_index].block == previous) {
          already_staged = true;
          break;
        }
      }
      if (already_staged) return OofsVolumeStatus::kMalformed;
      if (removal_sibling_count >= external_sibling_count)
        return OofsVolumeStatus::kMalformed;
      TreeSiblingMutation& sibling =
          removal_sibling_pages[removal_sibling_count++];
      sibling.block = previous;
      if (!ReadVolumeBlock(previous, sibling.image))
        return OofsVolumeStatus::kIoError;
      OofsV2BtreePageView sibling_view{};
      if (DecodeOofsV2BtreePage(sibling.image, previous, volume_block_count_,
                                catalog.generation,
                                OofsV2TreeKind::kExtent, &sibling_view) !=
              OofsDiskStatus::kOk ||
          sibling_view.level != 0 || sibling_view.right_sibling != leaf.block) {
        return OofsVolumeStatus::kMalformed;
      }
      ooos::wire::Write64(sibling.image + 24, successor);
      ooos::wire::Write64(sibling.image + 16, generation);
    }
    for (uint32_t leaf_index = 0; leaf_index < removal_leaf_count;
         ++leaf_index) {
      const ExtentLeafMutation& leaf = removal_leaves[leaf_index];
      if (ooos::wire::Read16(leaf.image + 8) == 0) continue;
      if (leaf.path_count == 1) {
        if (catalog.extent_root != leaf.block)
          return OofsVolumeStatus::kMalformed;
        catalog.extent_root = leaf.block;
      }
    }
    for (uint32_t parent_index = 0; parent_index < removal_parent_count;
         ++parent_index) {
      TreePageMutation& parent = removal_parent_pages[parent_index];
      if (!parent.freed || parent.block == catalog.extent_root) continue;
    }
    while (catalog.extent_root != 0) {
      TreePageMutation* root_mutation =
          find_parent_page(catalog.extent_root);
      uint8_t root_image[kOofsV2FilesystemBlockBytes]{};
      const uint8_t* root_bytes = nullptr;
      if (root_mutation != nullptr) {
        if (root_mutation->freed) return OofsVolumeStatus::kMalformed;
        root_bytes = root_mutation->image;
      } else {
        if (!ReadVolumeBlock(catalog.extent_root, root_image))
          return OofsVolumeStatus::kIoError;
        root_bytes = root_image;
      }
      OofsV2BtreePageView root_page{};
      if (DecodeOofsV2BtreePage(root_bytes, catalog.extent_root,
                                volume_block_count_, generation,
                                OofsV2TreeKind::kExtent, &root_page) !=
          OofsDiskStatus::kOk) {
        return OofsVolumeStatus::kMalformed;
      }
      if (root_page.level == 0 || root_page.entry_count != 0) break;
      const uint64_t old_root = catalog.extent_root;
      catalog.extent_root = root_page.first_child;
      if (root_mutation != nullptr) {
        root_mutation->freed = true;
        root_mutation->dirty = false;
      }
      if (!set_bit(old_root, false)) return bitmap_status;
    }
    has_extent_update = removal_leaf_count != 0;
  } else if (catalog.extent_root == 0 && new_size != 0) {
    uint32_t allocated_blocks = 0;
    if (!allocate_run(1, &updated_extent_leaf, &allocated_blocks))
      return bitmap_status;
    if (allocated_blocks != 1) return OofsVolumeStatus::kMalformed;
    if (updated_extent_leaf == 0) return OofsVolumeStatus::kNoSpace;
    InitializeBtreePage(updated_extent_image, OofsV2TreeKind::kExtent, 0, 0,
                        kOofsV2ExtentKeyBytes, kOofsV2ExtentValueBytes,
                        generation, 0, 0);
    for (uint32_t index = 0; index < new_extent_count; ++index) {
      const NewDataExtent& extent = new_extents[index];
      uint8_t key[kOofsV2ExtentKeyBytes]{};
      uint8_t value[kOofsV2ExtentValueBytes]{};
      ooos::wire::Write64(key, stream_id);
      ooos::wire::Write64(key + 8, extent.logical_offset);
      ooos::wire::Write64(value, extent.physical_start_block);
      ooos::wire::Write32(value + 8, extent.block_count);
      ooos::wire::Write32(
          value + 12,
          static_cast<uint32_t>(extent.logical_bytes -
                                static_cast<uint64_t>(extent.block_count - 1) *
                                    kOofsV2FilesystemBlockBytes));
      if (!InsertLeaf(updated_extent_image, updated_extent_leaf,
                      volume_block_count_, generation, generation,
                      OofsV2TreeKind::kExtent, key, sizeof(key), value,
                      sizeof(value))) {
        return OofsVolumeStatus::kMalformed;
      }
    }
    catalog.extent_root = updated_extent_leaf;
    has_extent_update = true;
  } else if (catalog.extent_root != 0) {
    for (uint32_t index = 0; index < kOofsV2FilesystemBlockBytes; ++index)
      updated_extent_image[index] = extent_image[index];
    OofsV2BtreePageView extent_page{};
    if (DecodeOofsV2BtreePage(updated_extent_image, updated_extent_leaf,
                              volume_block_count_, catalog.generation,
                              OofsV2TreeKind::kExtent, &extent_page) !=
        OofsDiskStatus::kOk) {
      return OofsVolumeStatus::kMalformed;
    }
    const uint32_t stride = extent_page.entry_stride;
    uint8_t* entries = updated_extent_image + kOofsV2BtreePageHeaderBytes;
    uint32_t entry_count = extent_page.entry_count;
    bool removed_extent = false;
    uint32_t index = 0;
    while (index < entry_count) {
      uint8_t* item = entries + index * stride;
      const uint64_t item_stream = ooos::wire::Read64(item);
      if (item_stream != stream_id &&
          (!remove_external_metadata || item_stream != metadata_stream_id)) {
        ++index;
        continue;
      }
      for (uint32_t move = index; move + 1 < entry_count; ++move) {
        for (uint32_t byte = 0; byte < stride; ++byte)
          entries[move * stride + byte] =
              entries[(move + 1) * stride + byte];
      }
      --entry_count;
      removed_extent = true;
      for (uint32_t byte = 0; byte < stride; ++byte)
        entries[entry_count * stride + byte] = 0;
    }
    ooos::wire::Write16(updated_extent_image + 8,
                        static_cast<uint16_t>(entry_count));
    ooos::wire::Write64(updated_extent_image + 16, catalog.generation);
    const uint32_t final_entry_count = entry_count + new_extent_count;
    has_extent_update = removed_extent || new_extent_count != 0;

    auto WriteExtentEntry = [&](uint8_t* destination,
                                const NewDataExtent& extent) {
      ooos::wire::Write64(destination, stream_id);
      ooos::wire::Write64(destination + 8, extent.logical_offset);
      ooos::wire::Write64(destination + kOofsV2ExtentKeyBytes,
                          extent.physical_start_block);
      ooos::wire::Write32(destination + kOofsV2ExtentKeyBytes + 8,
                          extent.block_count);
      ooos::wire::Write32(
          destination + kOofsV2ExtentKeyBytes + 12,
          static_cast<uint32_t>(extent.logical_bytes -
                                static_cast<uint64_t>(extent.block_count - 1) *
                                    kOofsV2FilesystemBlockBytes));
    };

    if (final_entry_count <= kOofsV2ExtentLeafCapacity) {
      uint64_t page_generation = catalog.generation;
      for (uint32_t new_index = 0; new_index < new_extent_count; ++new_index) {
        const NewDataExtent& extent = new_extents[new_index];
        uint8_t key[kOofsV2ExtentKeyBytes]{};
        uint8_t value[kOofsV2ExtentValueBytes]{};
        uint8_t entry[kOofsV2ExtentKeyBytes + kOofsV2ExtentValueBytes]{};
        WriteExtentEntry(entry, extent);
        for (uint32_t byte = 0; byte < sizeof(key); ++byte)
          key[byte] = entry[byte];
        for (uint32_t byte = 0; byte < sizeof(value); ++byte)
          value[byte] = entry[sizeof(key) + byte];
        if (!InsertLeaf(updated_extent_image, updated_extent_leaf,
                        volume_block_count_, page_generation, generation,
                        OofsV2TreeKind::kExtent, key, sizeof(key), value,
                        sizeof(value))) {
          return OofsVolumeStatus::kMalformed;
        }
        page_generation = generation;
      }
    } else {
      if (extent_path_count == 0 ||
          final_entry_count > 2 * kOofsV2ExtentLeafCapacity) {
        return OofsVolumeStatus::kTransactionTooLarge;
      }
      const uint32_t merged_bytes =
          final_entry_count * (kOofsV2ExtentKeyBytes +
                               kOofsV2ExtentValueBytes);
      MutationBuffer<uint8_t> merged_entries(workspace_);
      if (!merged_entries.Initialize(merged_bytes))
        return OofsVolumeStatus::kNoSpace;
      const uint8_t* old_entries =
          updated_extent_image + kOofsV2BtreePageHeaderBytes;
      uint32_t old_index = 0;
      uint32_t new_index = 0;
      uint32_t output_index = 0;
      while (old_index < entry_count || new_index < new_extent_count) {
        uint8_t new_entry[kOofsV2ExtentKeyBytes + kOofsV2ExtentValueBytes]{};
        if (new_index < new_extent_count)
          WriteExtentEntry(new_entry, new_extents[new_index]);
        const bool take_new =
            old_index == entry_count ||
            (new_index < new_extent_count &&
             CompareKey(OofsV2TreeKind::kExtent,
                        new_entry,
                        old_entries + old_index * stride) < 0);
        uint8_t* destination = merged_entries.begin() +
                               output_index * stride;
        if (take_new) {
          for (uint32_t byte = 0; byte < stride; ++byte)
            destination[byte] = new_entry[byte];
          ++new_index;
        } else {
          if (new_index < new_extent_count &&
              CompareKey(OofsV2TreeKind::kExtent, new_entry,
                         old_entries + old_index * stride) == 0) {
            return OofsVolumeStatus::kMalformed;
          }
          for (uint32_t byte = 0; byte < stride; ++byte)
            destination[byte] = old_entries[old_index * stride + byte];
          ++old_index;
        }
        ++output_index;
      }
      if (output_index != final_entry_count)
        return OofsVolumeStatus::kMalformed;

      const uint32_t minimum_left =
          final_entry_count - kOofsV2ExtentLeafCapacity;
      const uint32_t maximum_left = kOofsV2ExtentLeafCapacity;
      const uint32_t middle = final_entry_count / 2;
      uint32_t split_index = 0;
      uint32_t best_distance = UINT32_MAX;
      for (uint32_t candidate = minimum_left; candidate <= maximum_left;
           ++candidate) {
        const uint8_t* left_key =
            merged_entries.begin() + (candidate - 1) * stride;
        const uint8_t* right_key = merged_entries.begin() + candidate * stride;
        if (ooos::wire::Read64(left_key) == ooos::wire::Read64(right_key))
          continue;
        const uint32_t distance = candidate > middle ? candidate - middle
                                                       : middle - candidate;
        if (distance < best_distance) {
          split_index = candidate;
          best_distance = distance;
        }
      }
      if (split_index == 0) return OofsVolumeStatus::kTransactionTooLarge;
      if (!staged_tree_pages.Initialize(extent_path_count + 1))
        return OofsVolumeStatus::kNoSpace;
      uint64_t right_leaf_block = 0;
      uint32_t allocated_blocks = 0;
      if (!allocate_run(1, &right_leaf_block, &allocated_blocks))
        return bitmap_status;
      if (allocated_blocks != 1) return OofsVolumeStatus::kMalformed;
      if (right_leaf_block == 0) return OofsVolumeStatus::kNoSpace;
      const uint64_t old_right_sibling = extent_page.right_sibling;
      InitializeBtreePage(
          updated_extent_image, OofsV2TreeKind::kExtent, 0,
          static_cast<uint16_t>(split_index), kOofsV2ExtentKeyBytes,
          kOofsV2ExtentValueBytes, generation, right_leaf_block, 0);
      for (uint32_t byte = 0; byte < split_index * stride; ++byte)
        updated_extent_image[kOofsV2BtreePageHeaderBytes + byte] =
            merged_entries[byte];
      StagedTreePage& right_leaf =
          staged_tree_pages[staged_tree_page_count++];
      right_leaf.block = right_leaf_block;
      const uint32_t right_count = final_entry_count - split_index;
      InitializeBtreePage(right_leaf.image, OofsV2TreeKind::kExtent, 0,
                          static_cast<uint16_t>(right_count),
                          kOofsV2ExtentKeyBytes, kOofsV2ExtentValueBytes,
                          generation, old_right_sibling, 0);
      for (uint32_t byte = 0; byte < right_count * stride; ++byte)
        right_leaf.image[kOofsV2BtreePageHeaderBytes + byte] =
            merged_entries[split_index * stride + byte];

      const uint32_t parent_count = extent_path_count - 1;
      if (!parent_images.Initialize(
              static_cast<uint64_t>(parent_count) *
              kOofsV2FilesystemBlockBytes)) {
        return OofsVolumeStatus::kNoSpace;
      }
      for (uint32_t parent_index = 0; parent_index < parent_count;
           ++parent_index) {
        uint8_t* parent_image =
            parent_images.begin() +
            static_cast<uint64_t>(parent_index) *
                kOofsV2FilesystemBlockBytes;
        if (!ReadVolumeBlock(extent_path_blocks[parent_index], parent_image))
          return OofsVolumeStatus::kIoError;
      }

      uint8_t separator_key[kOofsV2ExtentKeyBytes]{};
      const uint8_t* first_right_key =
          merged_entries.begin() + split_index * stride;
      for (uint32_t byte = 0; byte < sizeof(separator_key); ++byte)
        separator_key[byte] = first_right_key[byte];
      uint64_t split_right_child = right_leaf_block;
      bool propagate_split = true;
      for (int32_t parent_index = static_cast<int32_t>(parent_count) - 1;
           parent_index >= 0 && propagate_split; --parent_index) {
        uint8_t* parent_image =
            parent_images.begin() +
            static_cast<uint64_t>(parent_index) *
                kOofsV2FilesystemBlockBytes;
        OofsV2BtreePageView parent_page{};
        if (DecodeOofsV2BtreePage(
                parent_image, extent_path_blocks[parent_index],
                volume_block_count_, catalog.generation,
                OofsV2TreeKind::kExtent, &parent_page) !=
            OofsDiskStatus::kOk) {
          return OofsVolumeStatus::kMalformed;
        }
        const uint16_t child_index = extent_path_children[parent_index];
        if (child_index > parent_page.entry_count) {
          return OofsVolumeStatus::kMalformed;
        }
        const uint32_t internal_stride =
            parent_page.key_bytes + sizeof(uint64_t);
        const uint32_t internal_capacity =
            (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) /
            internal_stride;
        if (parent_page.entry_count < internal_capacity) {
          if (!InsertInternal(
                  parent_image, extent_path_blocks[parent_index],
                  volume_block_count_, catalog.generation, generation,
                  OofsV2TreeKind::kExtent, child_index, separator_key,
                  split_right_child)) {
            return OofsVolumeStatus::kMalformed;
          }
          modified_parent[parent_index] = true;
          propagate_split = false;
          break;
        }

        MutationBuffer<uint8_t> combined_internal(workspace_);
        const uint32_t combined_count = parent_page.entry_count + 1;
        if (!combined_internal.Initialize(
                static_cast<uint64_t>(combined_count) * internal_stride)) {
          return OofsVolumeStatus::kNoSpace;
        }
        const uint8_t* old_internal_entries = parent_page.entries;
        uint32_t old_internal_index = 0;
        for (uint32_t combined_index = 0; combined_index < combined_count;
             ++combined_index) {
          uint8_t* destination =
              combined_internal.begin() + combined_index * internal_stride;
          if (combined_index == child_index) {
            for (uint32_t byte = 0; byte < parent_page.key_bytes; ++byte)
              destination[byte] = separator_key[byte];
            ooos::wire::Write64(destination + parent_page.key_bytes,
                                split_right_child);
          } else {
            const uint8_t* source =
                old_internal_entries + old_internal_index * internal_stride;
            for (uint32_t byte = 0; byte < internal_stride; ++byte)
              destination[byte] = source[byte];
            ++old_internal_index;
          }
        }
        const uint32_t promote_index = combined_count / 2;
        const uint8_t* promoted =
            combined_internal.begin() + promote_index * internal_stride;
        for (uint32_t byte = 0; byte < sizeof(separator_key); ++byte)
          separator_key[byte] = promoted[byte];
        const uint64_t right_first_child =
            ooos::wire::Read64(promoted + parent_page.key_bytes);
        uint64_t right_internal_block = 0;
        uint32_t allocated_blocks = 0;
        if (!allocate_run(1, &right_internal_block, &allocated_blocks))
          return bitmap_status;
        if (allocated_blocks != 1) return OofsVolumeStatus::kMalformed;
        if (right_internal_block == 0) return OofsVolumeStatus::kNoSpace;

        InitializeBtreePage(
            parent_image, OofsV2TreeKind::kExtent, parent_page.level,
            static_cast<uint16_t>(promote_index), parent_page.key_bytes, 0,
            generation, 0, parent_page.first_child);
        for (uint32_t byte = 0; byte < promote_index * internal_stride; ++byte)
          parent_image[kOofsV2BtreePageHeaderBytes + byte] =
              combined_internal[byte];
        StagedTreePage& right_internal =
            staged_tree_pages[staged_tree_page_count++];
        right_internal.block = right_internal_block;
        const uint32_t right_internal_count =
            combined_count - promote_index - 1;
        InitializeBtreePage(
            right_internal.image, OofsV2TreeKind::kExtent,
            parent_page.level, static_cast<uint16_t>(right_internal_count),
            parent_page.key_bytes, 0, generation, 0, right_first_child);
        for (uint32_t byte = 0;
             byte < right_internal_count * internal_stride; ++byte) {
          right_internal.image[kOofsV2BtreePageHeaderBytes + byte] =
              combined_internal[(promote_index + 1) * internal_stride + byte];
        }
        split_right_child = right_internal_block;
        modified_parent[parent_index] = true;
      }

      if (propagate_split) {
        const uint8_t root_level =
            parent_count == 0
                ? 0
                : parent_images.begin()[7];
        if (root_level >= kOofsV2MaximumTreeLevel)
          return OofsVolumeStatus::kTransactionTooLarge;
        uint64_t new_root_block = 0;
        uint32_t allocated_blocks = 0;
        if (!allocate_run(1, &new_root_block, &allocated_blocks))
          return bitmap_status;
        if (allocated_blocks != 1) return OofsVolumeStatus::kMalformed;
        if (new_root_block == 0) return OofsVolumeStatus::kNoSpace;
        StagedTreePage& new_root =
            staged_tree_pages[staged_tree_page_count++];
        new_root.block = new_root_block;
        InitializeBtreePage(new_root.image, OofsV2TreeKind::kExtent,
                            root_level + 1, 1, kOofsV2ExtentKeyBytes, 0,
                            generation, 0, extent_path_blocks[0]);
        uint8_t* root_entry =
            new_root.image + kOofsV2BtreePageHeaderBytes;
        for (uint32_t byte = 0; byte < sizeof(separator_key); ++byte)
          root_entry[byte] = separator_key[byte];
        ooos::wire::Write64(root_entry + sizeof(separator_key),
                            split_right_child);
        catalog.extent_root = new_root_block;
      }
    }
  }
  uint8_t* removed_directory_image = nullptr;
  uint64_t removed_directory_leaf = 0;
  MutationBuffer<uint8_t> removed_directory_buffer(workspace_);
  if (remove_object) {
    uint8_t directory_key[kOofsV2DirectoryKeyBytes]{};
    ooos::wire::Write64(directory_key, remove_parent_id);
    directory_key[8] = remove_name_length;
    for (uint32_t index = 0; index < remove_name_length; ++index)
      directory_key[9 + index] = remove_name[index];
    if (!removed_directory_buffer.Initialize(kOofsV2FilesystemBlockBytes))
      return OofsVolumeStatus::kNoSpace;
    removed_directory_image = removed_directory_buffer.begin();
    if (!FindLeaf(catalog.directory_root, OofsV2TreeKind::kDirectory,
                  directory_key, sizeof(directory_key),
                  &removed_directory_leaf, removed_directory_image) ||
        !RemoveLeafEntry(removed_directory_image, removed_directory_leaf,
                         volume_block_count_, catalog.generation, generation,
                         OofsV2TreeKind::kDirectory, directory_key,
                         sizeof(directory_key), kOofsV2DirectoryValueBytes)) {
      return OofsVolumeStatus::kMalformed;
    }
    if (!RemoveLeafEntry(object_image, object_leaf, volume_block_count_,
                         catalog.generation, generation,
                         OofsV2TreeKind::kObject, object_key,
                         sizeof(object_key), kOofsV2ObjectValueBytes)) {
      return OofsVolumeStatus::kMalformed;
    }
  } else {
    uint8_t* object_record = object_image + kOofsV2BtreePageHeaderBytes +
                             object_index * object_page.entry_stride +
                             object_page.key_bytes;
    ooos::wire::Write64(object_record + 8, next_revision);
    if (metadata_update) {
      ooos::wire::Write64(object_record + 32, new_size);
      const uint8_t inline_length =
          new_size <= kOofsV2ObjectInlineMetadataBytes
              ? static_cast<uint8_t>(new_size)
              : 0;
      object_record[40] = inline_length;
      for (uint32_t byte = 0; byte < kOofsV2ObjectInlineMetadataBytes; ++byte)
        object_record[41 + byte] = byte < inline_length ? write_data[byte] : 0;
    } else {
      ooos::wire::Write64(object_record + 24, new_size);
    }
    ooos::wire::Write64(object_image + 16, generation);
  }
  ooos::wire::Write64(catalog_image + 8, generation);
  ooos::wire::Write64(catalog_image + 32, catalog.extent_root);
  ooos::wire::Write64(catalog_image + 48, catalog.allocation_bitmap_root);

  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(kOofsV2RootCatalogBlock, catalog_image) !=
          OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(object_leaf, object_image) !=
          OofsMetadataPlanStatus::kOk) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  if (remove_object &&
      plan.AddReplacement(removed_directory_leaf, removed_directory_image) !=
          OofsMetadataPlanStatus::kOk) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  if (remove_object) {
    for (uint32_t leaf_index = 0; leaf_index < removal_leaf_count;
         ++leaf_index) {
      const ExtentLeafMutation& leaf = removal_leaves[leaf_index];
      if (ooos::wire::Read16(leaf.image + 8) != 0 &&
          plan.AddReplacement(leaf.block, leaf.image) !=
              OofsMetadataPlanStatus::kOk) {
        return OofsVolumeStatus::kTransactionTooLarge;
      }
    }
    for (uint32_t parent_index = 0; parent_index < removal_parent_count;
         ++parent_index) {
      const TreePageMutation& parent = removal_parent_pages[parent_index];
      if (parent.dirty && !parent.freed &&
          plan.AddReplacement(parent.block, parent.image) !=
              OofsMetadataPlanStatus::kOk) {
        return OofsVolumeStatus::kTransactionTooLarge;
      }
    }
    for (uint32_t sibling_index = 0;
         sibling_index < removal_sibling_count; ++sibling_index) {
      const TreeSiblingMutation& sibling =
          removal_sibling_pages[sibling_index];
      if (plan.AddReplacement(sibling.block, sibling.image) !=
          OofsMetadataPlanStatus::kOk) {
        return OofsVolumeStatus::kTransactionTooLarge;
      }
    }
  } else if (has_extent_update &&
             plan.AddReplacement(updated_extent_leaf,
                                 updated_extent_image) !=
                 OofsMetadataPlanStatus::kOk) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  if (bitmap_index_leaf_modified &&
      plan.AddReplacement(bitmap_index_leaf_block,
                          bitmap_index_leaf_image.begin()) !=
          OofsMetadataPlanStatus::kOk) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  for (uint32_t parent_index = 0; parent_index < bitmap_index_parent_count;
       ++parent_index) {
    if (!bitmap_index_parent_modified[parent_index]) continue;
    const uint8_t* parent_image =
        bitmap_index_parent_images.begin() +
        static_cast<uint64_t>(parent_index) *
            kOofsV2FilesystemBlockBytes;
    const uint64_t parent_block = bitmap_index_parent_blocks[parent_index];
    if (plan.AddReplacement(parent_block, parent_image) !=
        OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  for (uint32_t page_index = 0; page_index < bitmap_index_staged_page_count;
       ++page_index) {
    if (plan.AddReplacement(bitmap_index_staged_pages[page_index].block,
                            bitmap_index_staged_pages[page_index].image) !=
        OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  const uint32_t extent_parent_count =
      extent_path_count == 0 ? 0 : extent_path_count - 1;
  for (uint32_t parent_index = 0; parent_index < extent_parent_count;
       ++parent_index) {
    if (!modified_parent[parent_index]) continue;
    const uint8_t* parent_image =
        parent_images.begin() +
        static_cast<uint64_t>(parent_index) *
            kOofsV2FilesystemBlockBytes;
    if (plan.AddReplacement(extent_path_blocks[parent_index], parent_image) !=
        OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  for (uint32_t page_index = 0; page_index < staged_tree_page_count;
       ++page_index) {
    if (plan.AddReplacement(staged_tree_pages[page_index].block,
                            staged_tree_pages[page_index].image) !=
        OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  for (const OofsMutationWorkspace::BitmapState& state : bitmap_states) {
    if (state.occupied && state.dirty &&
        plan.AddReplacement(state.block, state.image) !=
            OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  const OofsVolumeStatus commit = CommitMetadataPlan(plan);
  if (commit != OofsVolumeStatus::kOk) return commit;
  const OofsVolumeStatus refreshed = RefreshReader();
  if (refreshed != OofsVolumeStatus::kOk)
    return OofsVolumeStatus::kOutcomeUnknown;
  *new_revision = next_revision;
  *committed_size = new_size;
  return OofsVolumeStatus::kOk;
}

OofsVolumeStatus OofsVolume::RefreshReader() {
  return MapReaderStatus(reader_.Mount(
      ReadReaderBlocks, this, device_first_block_, device_block_count_,
      device_block_size_, partition_first_block_, partition_block_count_));
}

OofsVolumeStatus OofsVolume::BeginTransaction(
    uint64_t transaction_id,
    const uint8_t save_id[kOofsV2TransactionSaveIdBytes]) {
  if (!mounted() || transaction_id == 0 || save_id == nullptr ||
      transaction_id_ != 0 || workspace_ == nullptr ||
      workspace_->allocate == nullptr || workspace_->free == nullptr) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  uint8_t previous_fingerprint[kOofsV2SaveFingerprintBytes]{};
  OofsSaveOutcome previous_outcome{};
  const OofsVolumeStatus receipt_status =
      QuerySave(save_id, previous_fingerprint, &previous_outcome);
  if (receipt_status == OofsVolumeStatus::kOk)
    return OofsVolumeStatus::kConflict;
  if (receipt_status != OofsVolumeStatus::kOutcomeUnknown)
    return receipt_status;
  transaction_id_ = transaction_id;
  for (uint32_t index = 0; index < kOofsV2TransactionSaveIdBytes; ++index)
    transaction_save_id_[index] = save_id[index];
  return OofsVolumeStatus::kOk;
}

OofsVolumeStatus OofsVolume::ExpectTransactionObject(
    uint64_t transaction_id, uint64_t object_id,
    uint64_t expected_revision) {
  if (transaction_id == 0 || transaction_id != transaction_id_ ||
      object_id == 0 || expected_revision == 0) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  uint64_t logical_size = 0;
  uint64_t revision = 0;
  const OofsReadOnlyStatus status =
      reader_.MetadataInfo(object_id, &logical_size, &revision);
  if (status != OofsReadOnlyStatus::kOk) return MapReaderStatus(status);
  return revision == expected_revision ? OofsVolumeStatus::kOk
                                       : OofsVolumeStatus::kConflict;
}

OofsVolumeStatus OofsVolume::ExpectTransactionName(
    uint64_t transaction_id, uint64_t parent_id, const uint8_t* name,
    uint8_t name_length, uint64_t expected_parent_revision) {
  if (transaction_id == 0 || transaction_id != transaction_id_ ||
      parent_id == 0 || expected_parent_revision == 0 ||
      !ValidName(name, name_length)) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  uint64_t parent_size = 0;
  uint64_t parent_revision = 0;
  const OofsReadOnlyStatus info_status =
      reader_.MetadataInfo(parent_id, &parent_size, &parent_revision);
  if (info_status != OofsReadOnlyStatus::kOk)
    return MapReaderStatus(info_status);
  if (parent_revision != expected_parent_revision)
    return OofsVolumeStatus::kConflict;
  OofsReadOnlyEntry entry{};
  const OofsReadOnlyStatus lookup_status =
      reader_.Lookup(parent_id, name, name_length, &entry);
  if (lookup_status == OofsReadOnlyStatus::kNotFound)
    return OofsVolumeStatus::kOk;
  return lookup_status == OofsReadOnlyStatus::kOk
             ? OofsVolumeStatus::kConflict
             : MapReaderStatus(lookup_status);
}

OofsVolumeStatus OofsVolume::StageMetadataPlan(const OofsMetadataPlan& plan) {
  if (transaction_id_ == 0 || plan.volume_block_count() != volume_block_count_)
    return OofsVolumeStatus::kInvalidArgument;

  uint32_t additional_blocks = 0;
  for (uint32_t index = 0; index < plan.count(); ++index) {
    OofsMetadataReplacement replacement{};
    if (plan.Get(index, &replacement) != OofsMetadataPlanStatus::kOk ||
        replacement.image == nullptr) {
      return OofsVolumeStatus::kInvalidArgument;
    }
    bool already_present = false;
    for (uint32_t staged = 0; staged < transaction_block_count_; ++staged)
      already_present |=
          transaction_blocks_[staged].home_block == replacement.home_block;
    if (!already_present) ++additional_blocks;
  }
  if (additional_blocks >
      kOofsJournalMaximumMetadataBlocks - transaction_block_count_) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }

  const uint32_t required_capacity = transaction_block_count_ + additional_blocks;
  if (required_capacity > transaction_block_capacity_) {
    if (workspace_ == nullptr || workspace_->allocate == nullptr ||
        workspace_->free == nullptr) {
      return OofsVolumeStatus::kNoSpace;
    }
    const uint64_t bytes =
        static_cast<uint64_t>(required_capacity) * sizeof(StagedMetadataBlock);
    auto* replacement_blocks = static_cast<StagedMetadataBlock*>(
        workspace_->allocate(workspace_->allocator_context, bytes));
    if (replacement_blocks == nullptr) return OofsVolumeStatus::kNoSpace;
    for (uint32_t index = 0; index < transaction_block_count_; ++index) {
      replacement_blocks[index].home_block =
          transaction_blocks_[index].home_block;
      for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
        replacement_blocks[index].image[byte] =
            transaction_blocks_[index].image[byte];
    }
    if (transaction_blocks_ != nullptr) {
      const uint64_t previous_bytes =
          static_cast<uint64_t>(transaction_block_capacity_) *
          sizeof(StagedMetadataBlock);
      workspace_->free(workspace_->allocator_context, transaction_blocks_,
                       previous_bytes);
    }
    transaction_blocks_ = replacement_blocks;
    transaction_block_capacity_ = required_capacity;
  }

  for (uint32_t index = 0; index < plan.count(); ++index) {
    OofsMetadataReplacement replacement{};
    if (plan.Get(index, &replacement) != OofsMetadataPlanStatus::kOk ||
        replacement.image == nullptr) {
      return OofsVolumeStatus::kInvalidArgument;
    }
    uint32_t staged = 0;
    while (staged < transaction_block_count_ &&
           transaction_blocks_[staged].home_block != replacement.home_block) {
      ++staged;
    }
    if (staged == transaction_block_count_) {
      transaction_blocks_[staged].home_block = replacement.home_block;
      ++transaction_block_count_;
    }
    for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
      transaction_blocks_[staged].image[byte] = replacement.image[byte];
  }
  return OofsVolumeStatus::kOk;
}

OofsVolumeStatus OofsVolume::TransactionRevision(
    uint64_t object_id, uint64_t expected_revision, bool created,
    uint64_t* next_revision) {
  if (object_id == 0 || next_revision == nullptr ||
      (created && expected_revision != 0) ||
      (!created && expected_revision == 0)) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  if (transaction_id_ == 0) {
    if (created) {
      *next_revision = 1;
      return OofsVolumeStatus::kOk;
    }
    if (expected_revision == UINT64_MAX) return OofsVolumeStatus::kNoSpace;
    *next_revision = expected_revision + 1;
    return OofsVolumeStatus::kOk;
  }

  for (uint32_t index = 0; index < transaction_object_count_; ++index) {
    const TransactionObjectRevision& tracked = transaction_objects_[index];
    if (tracked.object_id != object_id) continue;
    *next_revision = tracked.created ? 1 : tracked.base_revision + 1;
    return OofsVolumeStatus::kOk;
  }
  if (!created && expected_revision == UINT64_MAX)
    return OofsVolumeStatus::kNoSpace;

  if (transaction_object_count_ == transaction_object_capacity_) {
    if (workspace_ == nullptr || workspace_->allocate == nullptr ||
        workspace_->free == nullptr || transaction_object_capacity_ >
                                           UINT32_MAX / 2) {
      return OofsVolumeStatus::kNoSpace;
    }
    const uint32_t capacity = transaction_object_capacity_ == 0
                                  ? 8
                                  : transaction_object_capacity_ * 2;
    const uint64_t bytes =
        static_cast<uint64_t>(capacity) * sizeof(TransactionObjectRevision);
    auto* replacement = static_cast<TransactionObjectRevision*>(
        workspace_->allocate(workspace_->allocator_context, bytes));
    if (replacement == nullptr) return OofsVolumeStatus::kNoSpace;
    for (uint32_t index = 0; index < transaction_object_count_; ++index)
      replacement[index] = transaction_objects_[index];
    if (transaction_objects_ != nullptr) {
      workspace_->free(
          workspace_->allocator_context, transaction_objects_,
          static_cast<uint64_t>(transaction_object_capacity_) *
              sizeof(TransactionObjectRevision));
    }
    transaction_objects_ = replacement;
    transaction_object_capacity_ = capacity;
  }
  transaction_objects_[transaction_object_count_++] =
      TransactionObjectRevision{object_id, created ? 0 : expected_revision,
                                created};
  *next_revision = created ? 1 : expected_revision + 1;
  return OofsVolumeStatus::kOk;
}

void OofsVolume::ClearTransactionRevision(uint64_t object_id) {
  for (uint32_t index = 0; index < transaction_object_count_; ++index) {
    if (transaction_objects_[index].object_id != object_id) continue;
    for (uint32_t next = index + 1; next < transaction_object_count_; ++next)
      transaction_objects_[next - 1] = transaction_objects_[next];
    --transaction_object_count_;
    return;
  }
}

OofsVolumeStatus OofsVolume::CommitMetadataPlan(const OofsMetadataPlan& plan) {
  if (transaction_id_ != 0) return StageMetadataPlan(plan);
  return MapJournalStatus(journal_.Commit(plan));
}

void OofsVolume::ClearTransaction() {
  if (transaction_blocks_ != nullptr && workspace_ != nullptr &&
      workspace_->free != nullptr) {
    workspace_->free(
        workspace_->allocator_context, transaction_blocks_,
        static_cast<uint64_t>(transaction_block_capacity_) *
            sizeof(StagedMetadataBlock));
  }
  transaction_blocks_ = nullptr;
  transaction_block_count_ = 0;
  transaction_block_capacity_ = 0;
  if (transaction_objects_ != nullptr && workspace_ != nullptr &&
      workspace_->free != nullptr) {
    workspace_->free(
        workspace_->allocator_context, transaction_objects_,
        static_cast<uint64_t>(transaction_object_capacity_) *
            sizeof(TransactionObjectRevision));
  }
  transaction_objects_ = nullptr;
  transaction_object_count_ = 0;
  transaction_object_capacity_ = 0;
  transaction_id_ = 0;
  for (uint32_t index = 0; index < kOofsV2TransactionSaveIdBytes; ++index)
    transaction_save_id_[index] = 0;
}

OofsVolumeStatus OofsVolume::CommitTransaction(
    uint64_t transaction_id, const uint8_t* fingerprint) {
  if (transaction_id == 0 || transaction_id != transaction_id_)
    return OofsVolumeStatus::kInvalidArgument;
  const OofsVolumeStatus receipt_status = PrepareSaveReceipt(
      fingerprint, OofsSaveOutcome::kCommitted);
  if (receipt_status != OofsVolumeStatus::kOk) return receipt_status;
  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk)
    return OofsVolumeStatus::kTransactionTooLarge;
  for (uint32_t index = 0; index < transaction_block_count_; ++index) {
    if (plan.AddReplacement(transaction_blocks_[index].home_block,
                            transaction_blocks_[index].image) !=
        OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  if (plan.count() == 0) {
    ClearTransaction();
    return RefreshReader();
  }
  const OofsVolumeStatus status = MapJournalStatus(journal_.Commit(plan));
  if (status != OofsVolumeStatus::kOk) {
    const OofsJournalStatus recovered = journal_.Recover();
    ClearTransaction();
    if (recovered != OofsJournalStatus::kOk)
      return OofsVolumeStatus::kOutcomeUnknown;
    const OofsVolumeStatus refreshed = RefreshReader();
    return refreshed == OofsVolumeStatus::kOk ? status
                                               : OofsVolumeStatus::kOutcomeUnknown;
  }
  ClearTransaction();
  const OofsVolumeStatus refreshed = RefreshReader();
  return refreshed == OofsVolumeStatus::kOk ? OofsVolumeStatus::kOk
                                             : OofsVolumeStatus::kOutcomeUnknown;
}

OofsVolumeStatus OofsVolume::AbortTransaction(
    uint64_t transaction_id, const uint8_t* fingerprint) {
  if (transaction_id == 0 || transaction_id != transaction_id_)
    return OofsVolumeStatus::kInvalidArgument;
  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk)
    return OofsVolumeStatus::kTransactionTooLarge;
  const uint32_t staged_block_count = transaction_block_count_;
  transaction_block_count_ = 0;
  const OofsVolumeStatus receipt_status = PrepareSaveReceipt(
      fingerprint, OofsSaveOutcome::kAborted);
  if (receipt_status != OofsVolumeStatus::kOk) {
    transaction_block_count_ = staged_block_count;
    return receipt_status;
  }
  for (uint32_t index = 0; index < transaction_block_count_; ++index) {
    if (plan.AddReplacement(transaction_blocks_[index].home_block,
                            transaction_blocks_[index].image) !=
        OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  if (plan.count() != 0) {
    const OofsVolumeStatus commit = MapJournalStatus(journal_.Commit(plan));
    if (commit != OofsVolumeStatus::kOk) {
      const OofsJournalStatus recovered = journal_.Recover();
      ClearTransaction();
      if (recovered != OofsJournalStatus::kOk)
        return OofsVolumeStatus::kOutcomeUnknown;
      const OofsVolumeStatus refreshed = RefreshReader();
      return refreshed == OofsVolumeStatus::kOk
                 ? commit
                 : OofsVolumeStatus::kOutcomeUnknown;
    }
  }
  ClearTransaction();
  const OofsVolumeStatus refreshed = RefreshReader();
  return refreshed == OofsVolumeStatus::kOk ? OofsVolumeStatus::kOk
                                             : OofsVolumeStatus::kOutcomeUnknown;
}

OofsVolumeStatus OofsVolume::LoadSaveReceipts(
    const OofsV2RootCatalogView& catalog, uint64_t catalog_generation) {
  save_receipt_count_ = 0;
  if (catalog.receipt_root == 0) return OofsVolumeStatus::kUnsupported;
  uint64_t current = catalog.receipt_root;
  OofsV2BtreePageView page{};
  for (uint32_t depth = 0; depth < kOofsV2MaximumTreeDepth; ++depth) {
    if (!ReadVolumeBlock(current, scratch_))
      return OofsVolumeStatus::kIoError;
    if (DecodeOofsV2BtreePage(scratch_, current, volume_block_count_,
                              catalog_generation, OofsV2TreeKind::kReceipt,
                              &page) != OofsDiskStatus::kOk) {
      return OofsVolumeStatus::kMalformed;
    }
    if (page.level == 0) break;
    current = page.first_child;
    if (depth + 1 == kOofsV2MaximumTreeDepth)
      return OofsVolumeStatus::kMalformed;
  }

  uint32_t leaves_visited = 0;
  while (true) {
    if (leaves_visited == 2) return OofsVolumeStatus::kMalformed;
    ++leaves_visited;
    if (!ReadVolumeBlock(current, scratch_))
      return OofsVolumeStatus::kIoError;
    if (DecodeOofsV2BtreePage(scratch_, current, volume_block_count_,
                              catalog_generation, OofsV2TreeKind::kReceipt,
                              &page) != OofsDiskStatus::kOk ||
        page.level != 0) {
      return OofsVolumeStatus::kMalformed;
    }
    for (uint32_t index = 0; index < page.entry_count; ++index) {
      if (save_receipt_count_ == kOofsV2MaximumSaveReceipts)
        return OofsVolumeStatus::kMalformed;
      const uint8_t* entry = page.entries + index * page.entry_stride;
      SaveReceipt& receipt = save_receipts_[save_receipt_count_];
      receipt.occupied = true;
      for (uint32_t byte = 0; byte < kOofsV2TransactionSaveIdBytes; ++byte)
        receipt.save_id[byte] = entry[byte];
      const uint8_t* value = entry + kOofsV2ReceiptKeyBytes;
      for (uint32_t byte = 0; byte < kOofsV2SaveFingerprintBytes; ++byte)
        receipt.fingerprint[byte] = value[byte];
      receipt.outcome = static_cast<OofsSaveOutcome>(
          value[kOofsV2SaveFingerprintBytes]);
      receipt.sequence = ooos::wire::Read64(
          value + kOofsV2SaveFingerprintBytes + sizeof(uint8_t));
      for (uint32_t prior = 0; prior < save_receipt_count_; ++prior) {
        if (save_receipts_[prior].sequence == receipt.sequence)
          return OofsVolumeStatus::kMalformed;
        bool duplicate_id = true;
        for (uint32_t byte = 0; byte < kOofsV2TransactionSaveIdBytes; ++byte)
          duplicate_id = duplicate_id &&
                         save_receipts_[prior].save_id[byte] == receipt.save_id[byte];
        if (duplicate_id) return OofsVolumeStatus::kMalformed;
      }
      ++save_receipt_count_;
    }
    if (page.right_sibling == 0) break;
    current = page.right_sibling;
  }
  return OofsVolumeStatus::kOk;
}

OofsVolumeStatus OofsVolume::PrepareSaveReceipt(
    const uint8_t* fingerprint, OofsSaveOutcome outcome) {
  if (fingerprint == nullptr) return OofsVolumeStatus::kOk;
  if (transaction_id_ == 0)
    return OofsVolumeStatus::kInvalidArgument;
  MutationBuffer<uint8_t> catalog_buffer(workspace_);
  MutationBuffer<uint8_t> left_buffer(workspace_);
  MutationBuffer<uint8_t> right_buffer(workspace_);
  MutationBuffer<uint8_t> root_buffer(workspace_);
  if (!catalog_buffer.Initialize(kOofsV2FilesystemBlockBytes) ||
      !left_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
    return OofsVolumeStatus::kNoSpace;
  }
  uint8_t* catalog_image = catalog_buffer.begin();
  if (!ReadVolumeBlock(kOofsV2RootCatalogBlock, catalog_image))
    return OofsVolumeStatus::kIoError;
  OofsV2RootCatalogView catalog{};
  if (DecodeOofsV2RootCatalog(catalog_image, volume_block_count_, &catalog) !=
      OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  const OofsVolumeStatus loaded =
      LoadSaveReceipts(catalog, catalog.generation);
  if (loaded != OofsVolumeStatus::kOk) return loaded;

  for (uint32_t index = 0; index < save_receipt_count_; ++index) {
    bool matches = true;
    for (uint32_t byte = 0; byte < kOofsV2TransactionSaveIdBytes; ++byte)
      matches = matches &&
                save_receipts_[index].save_id[byte] == transaction_save_id_[byte];
    if (matches) return OofsVolumeStatus::kConflict;
  }
  if (catalog.generation == UINT64_MAX)
    return OofsVolumeStatus::kNoSpace;

  uint64_t greatest_sequence = 0;
  for (uint32_t index = 0; index < save_receipt_count_; ++index)
    if (save_receipts_[index].sequence > greatest_sequence)
      greatest_sequence = save_receipts_[index].sequence;
  if (greatest_sequence == UINT64_MAX) {
    for (uint32_t index = 0; index < save_receipt_count_; ++index) {
      uint32_t rank = 1;
      for (uint32_t other = 0; other < save_receipt_count_; ++other)
        rank += save_receipts_[other].sequence < save_receipts_[index].sequence;
      save_receipts_[index].sequence = rank;
    }
    greatest_sequence = save_receipt_count_;
  }

  uint32_t slot = save_receipt_count_;
  if (slot == kOofsV2MaximumSaveReceipts) {
    slot = 0;
    for (uint32_t index = 1; index < save_receipt_count_; ++index)
      if (save_receipts_[index].sequence < save_receipts_[slot].sequence)
        slot = index;
  } else {
    ++save_receipt_count_;
  }
  SaveReceipt& receipt = save_receipts_[slot];
  receipt.occupied = true;
  for (uint32_t byte = 0; byte < kOofsV2TransactionSaveIdBytes; ++byte)
    receipt.save_id[byte] = transaction_save_id_[byte];
  for (uint32_t byte = 0; byte < kOofsV2SaveFingerprintBytes; ++byte)
    receipt.fingerprint[byte] = fingerprint[byte];
  receipt.outcome = outcome;
  receipt.sequence = greatest_sequence + 1;

  for (uint32_t index = 1; index < save_receipt_count_; ++index) {
    SaveReceipt value = save_receipts_[index];
    uint32_t position = index;
    while (position != 0) {
      int order = 0;
      for (uint32_t byte = 0; byte < kOofsV2TransactionSaveIdBytes; ++byte) {
        if (save_receipts_[position - 1].save_id[byte] == value.save_id[byte])
          continue;
        order = save_receipts_[position - 1].save_id[byte] < value.save_id[byte]
                    ? -1
                    : 1;
        break;
      }
      if (order <= 0) break;
      save_receipts_[position] = save_receipts_[position - 1];
      --position;
    }
    save_receipts_[position] = value;
  }

  const uint64_t next_generation = catalog.generation + 1;
  ooos::wire::Write16(catalog_image + 6, kOofsV2RootCatalogHeaderBytes);
  ooos::wire::Write64(catalog_image + 8, next_generation);
  const bool split = save_receipt_count_ > kOofsV2ReceiptLeafCapacity;
  if (split &&
      (!right_buffer.Initialize(kOofsV2FilesystemBlockBytes) ||
       !root_buffer.Initialize(kOofsV2FilesystemBlockBytes))) {
    return OofsVolumeStatus::kNoSpace;
  }
  const uint32_t left_count = split ? save_receipt_count_ / 2
                                    : save_receipt_count_;
  const uint32_t right_count = save_receipt_count_ - left_count;
  auto initialize_page = [next_generation](uint8_t* image, uint8_t level,
                                            uint16_t count, uint64_t sibling,
                                            uint64_t first_child) {
    for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
      image[byte] = 0;
    image[0] = 'O'; image[1] = 'O'; image[2] = 'B'; image[3] = 'T';
    ooos::wire::Write16(image + 4, kOofsV2FormatVersion);
    image[6] = static_cast<uint8_t>(OofsV2TreeKind::kReceipt);
    image[7] = level;
    ooos::wire::Write16(image + 8, count);
    ooos::wire::Write16(image + 10, kOofsV2ReceiptKeyBytes);
    ooos::wire::Write16(image + 12,
                        level == 0 ? kOofsV2ReceiptValueBytes : 0);
    ooos::wire::Write64(image + 16, next_generation);
    ooos::wire::Write64(image + 24, sibling);
    ooos::wire::Write64(image + 32, first_child);
  };
  auto write_leaf_entries = [this](uint8_t* image, uint32_t first,
                                    uint32_t count) {
    uint8_t* entries = image + kOofsV2BtreePageHeaderBytes;
    const uint32_t stride = kOofsV2ReceiptKeyBytes + kOofsV2ReceiptValueBytes;
    for (uint32_t index = 0; index < count; ++index) {
      const SaveReceipt& source = save_receipts_[first + index];
      uint8_t* destination = entries + index * stride;
      for (uint32_t byte = 0; byte < kOofsV2TransactionSaveIdBytes; ++byte)
        destination[byte] = source.save_id[byte];
      uint8_t* value = destination + kOofsV2ReceiptKeyBytes;
      for (uint32_t byte = 0; byte < kOofsV2SaveFingerprintBytes; ++byte)
        value[byte] = source.fingerprint[byte];
      value[kOofsV2SaveFingerprintBytes] =
          static_cast<uint8_t>(source.outcome);
      ooos::wire::Write64(
          value + kOofsV2SaveFingerprintBytes + sizeof(uint8_t),
          source.sequence);
    }
  };
  initialize_page(left_buffer.begin(), 0, static_cast<uint16_t>(left_count),
                  split ? kOofsV2ReceiptRightLeafBlock : 0, 0);
  write_leaf_entries(left_buffer.begin(), 0, left_count);
  if (split) {
    initialize_page(right_buffer.begin(), 0,
                    static_cast<uint16_t>(right_count), 0, 0);
    write_leaf_entries(right_buffer.begin(), left_count, right_count);
    initialize_page(root_buffer.begin(), 1, 1, 0,
                    kOofsV2ReceiptLeafBlock);
    uint8_t* separator = root_buffer.begin() + kOofsV2BtreePageHeaderBytes;
    for (uint32_t byte = 0; byte < kOofsV2ReceiptKeyBytes; ++byte)
      separator[byte] = save_receipts_[left_count].save_id[byte];
    ooos::wire::Write64(separator + kOofsV2ReceiptKeyBytes,
                        kOofsV2ReceiptRightLeafBlock);
    catalog.receipt_root = kOofsV2ReceiptRootBlock;
    ooos::wire::Write64(catalog_image + 56, catalog.receipt_root);
  } else {
    catalog.receipt_root = kOofsV2ReceiptLeafBlock;
  }

  ooos::wire::Write64(catalog_image + 8, next_generation);
  OofsMetadataPlan receipt_plan;
  if (receipt_plan.Initialize(volume_block_count_) !=
      OofsMetadataPlanStatus::kOk) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  if (receipt_plan.AddReplacement(kOofsV2RootCatalogBlock, catalog_image) !=
          OofsMetadataPlanStatus::kOk ||
      receipt_plan.AddReplacement(kOofsV2ReceiptLeafBlock, left_buffer.begin()) !=
          OofsMetadataPlanStatus::kOk ||
      (split &&
       (receipt_plan.AddReplacement(kOofsV2ReceiptRightLeafBlock,
                                    right_buffer.begin()) !=
            OofsMetadataPlanStatus::kOk ||
        receipt_plan.AddReplacement(kOofsV2ReceiptRootBlock,
                                    root_buffer.begin()) !=
            OofsMetadataPlanStatus::kOk))) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  return StageMetadataPlan(receipt_plan);
}

OofsVolumeStatus OofsVolume::QuerySave(
    const uint8_t* save_id, uint8_t* fingerprint,
    OofsSaveOutcome* outcome) {
  if (save_id == nullptr || fingerprint == nullptr || outcome == nullptr)
    return OofsVolumeStatus::kInvalidArgument;
  if (!mounted() || !ReadVolumeBlock(kOofsV2RootCatalogBlock, scratch_))
    return OofsVolumeStatus::kIoError;
  OofsV2RootCatalogView catalog{};
  if (DecodeOofsV2RootCatalog(scratch_, volume_block_count_, &catalog) !=
      OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  if (catalog.receipt_root == 0) return OofsVolumeStatus::kOutcomeUnknown;
  uint64_t leaf_block = 0;
  if (!FindLeaf(catalog.receipt_root, OofsV2TreeKind::kReceipt, save_id,
                kOofsV2TransactionSaveIdBytes, &leaf_block, scratch_)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV2BtreePageView page{};
  if (DecodeOofsV2BtreePage(scratch_, leaf_block, volume_block_count_,
                            catalog.generation, OofsV2TreeKind::kReceipt,
                            &page) != OofsDiskStatus::kOk ||
      page.level != 0) {
    return OofsVolumeStatus::kMalformed;
  }
  for (uint32_t index = 0; index < page.entry_count; ++index) {
    const uint8_t* entry = page.entries + index * page.entry_stride;
    int order = 0;
    for (uint32_t byte = 0; byte < kOofsV2TransactionSaveIdBytes; ++byte) {
      if (entry[byte] == save_id[byte]) continue;
      order = entry[byte] < save_id[byte] ? -1 : 1;
      break;
    }
    if (order == 0) {
      const uint8_t* value = entry + kOofsV2ReceiptKeyBytes;
      for (uint32_t byte = 0; byte < kOofsV2SaveFingerprintBytes; ++byte)
        fingerprint[byte] = value[byte];
      *outcome = static_cast<OofsSaveOutcome>(
          value[kOofsV2SaveFingerprintBytes]);
      return OofsVolumeStatus::kOk;
    }
    if (order > 0) break;
  }
  return OofsVolumeStatus::kOutcomeUnknown;
}

OofsVolumeStatus OofsVolume::CreateDirectory(
    uint64_t parent_id, const uint8_t* name, uint8_t name_length,
    uint64_t* object_id, uint64_t* revision) {
  return CreateObject(parent_id, name, name_length, 1, 0, object_id, revision);
}

OofsVolumeStatus OofsVolume::CreateFile(uint64_t parent_id,
                                        const uint8_t* name,
                                        uint8_t name_length,
                                        uint64_t* object_id,
                                        uint64_t* revision) {
  return CreateObject(parent_id, name, name_length, 2, 0, object_id, revision);
}

OofsVolumeStatus OofsVolume::CreateDirectoryForUser(
    uint64_t parent_id, const uint8_t* name, uint8_t name_length,
    uint64_t owner_user_id, uint64_t* object_id, uint64_t* revision) {
  if (owner_user_id == 0) return OofsVolumeStatus::kInvalidArgument;
  return CreateObject(parent_id, name, name_length, 1, owner_user_id,
                      object_id, revision);
}

OofsVolumeStatus OofsVolume::CreateFileForUser(
    uint64_t parent_id, const uint8_t* name, uint8_t name_length,
    uint64_t owner_user_id, uint64_t* object_id, uint64_t* revision) {
  if (owner_user_id == 0) return OofsVolumeStatus::kInvalidArgument;
  return CreateObject(parent_id, name, name_length, 2, owner_user_id,
                      object_id, revision);
}

OofsVolumeStatus OofsVolume::CreateObject(
    uint64_t parent_id, const uint8_t* name, uint8_t name_length, uint8_t kind,
    uint64_t owner_user_id, uint64_t* object_id, uint64_t* revision) {
  if (!reader_.mounted() || parent_id == 0 || object_id == nullptr ||
      revision == nullptr || (kind != 1 && kind != 2) ||
      !ValidName(name, name_length)) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  OofsReadOnlyEntry existing{};
  const OofsReadOnlyStatus lookup =
      reader_.Lookup(parent_id, name, name_length, &existing);
  if (lookup == OofsReadOnlyStatus::kOk)
    return OofsVolumeStatus::kAlreadyExists;
  if (lookup != OofsReadOnlyStatus::kNotFound)
    return MapReaderStatus(lookup);

  MutationBuffer<uint8_t> catalog_buffer(workspace_);
  MutationBuffer<uint8_t> parent_buffer(workspace_);
  if (!catalog_buffer.Initialize(kOofsV2FilesystemBlockBytes) ||
      !parent_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
    return OofsVolumeStatus::kNoSpace;
  }
  uint8_t* catalog_image = catalog_buffer.begin();
  uint8_t* parent_image = parent_buffer.begin();
  if (!ReadVolumeBlock(kOofsV2RootCatalogBlock, catalog_image))
    return OofsVolumeStatus::kIoError;
  OofsV2RootCatalogView catalog{};
  if (DecodeOofsV2RootCatalog(catalog_image, volume_block_count_, &catalog) !=
      OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  if (catalog.generation == UINT64_MAX) return OofsVolumeStatus::kNoSpace;
  const uint64_t new_generation = catalog.generation + 1;

  uint8_t key[8]{};
  ooos::wire::Write64(key, parent_id);
  uint64_t parent_leaf = 0;
  if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, key, sizeof(key),
                &parent_leaf, parent_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV2BtreePageView parent_page{};
  if (DecodeOofsV2BtreePage(parent_image, parent_leaf, volume_block_count_,
                            catalog.generation, OofsV2TreeKind::kObject,
                            &parent_page) != OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV2ObjectView parent{};
  bool parent_found = false;
  for (uint32_t index = 0; index < parent_page.entry_count; ++index) {
    const uint8_t* record = parent_page.entries + index * parent_page.entry_stride;
    if (ooos::wire::Read64(record) == parent_id) {
      parent_found = DecodeOofsV2ObjectValue(
                         parent_id, record + parent_page.key_bytes, &parent) ==
                     OofsDiskStatus::kOk;
      break;
    }
  }
  if (!parent_found || parent.kind != 1)
    return OofsVolumeStatus::kNotFound;

  uint8_t maximum_key[8];
  for (uint32_t index = 0; index < sizeof(maximum_key); ++index)
    maximum_key[index] = 0xFF;
  uint64_t object_leaf = 0;
  if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, maximum_key,
                sizeof(maximum_key), &object_leaf, parent_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV2BtreePageView object_page{};
  if (DecodeOofsV2BtreePage(parent_image, object_leaf, volume_block_count_,
                            catalog.generation, OofsV2TreeKind::kObject,
                            &object_page) != OofsDiskStatus::kOk ||
      object_page.level != 0 || object_page.entry_count == 0) {
    return OofsVolumeStatus::kNoSpace;
  }
  const uint64_t last_id = ooos::wire::Read64(
      object_page.entries + (object_page.entry_count - 1) *
                                 object_page.entry_stride);
  if (last_id >= (1ull << 63) - 1) return OofsVolumeStatus::kNoSpace;
  const uint64_t next_id = last_id + 1;

  uint8_t directory_key[kOofsV2DirectoryKeyBytes]{};
  ooos::wire::Write64(directory_key, parent_id);
  directory_key[8] = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    directory_key[9 + index] = name[index];
  uint8_t object_key[8]{};
  uint8_t object_value[kOofsV2ObjectValueBytes]{};
  ooos::wire::Write64(object_key, next_id);
  object_value[0] = kind;
  ooos::wire::Write64(object_value + 8, 1);
  ooos::wire::Write64(object_value + 16, parent_id);
  if (owner_user_id != 0) {
    ooos::wire::Write64(object_value + kObjectMetadataSizeOffsetBytes,
                        kOwnerMetadataBytes);
    object_value[kObjectInlineMetadataLengthOffsetBytes] =
        static_cast<uint8_t>(kOwnerMetadataBytes);
    EncodeOwnerMetadata(owner_user_id,
                        object_value + kObjectInlineMetadataOffsetBytes);
  }

  MutationBuffer<OofsMutationWorkspace::BitmapState> bitmap_states(workspace_);
  uint32_t bitmap_state_count = 0;
  uint32_t bitmap_state_capacity = 0;
  bool bitmap_states_initialized = false;
  OofsVolumeStatus index_status = OofsVolumeStatus::kOk;
  auto allocate_index_page = [&](uint64_t* block_out) {
    if (block_out == nullptr || catalog.allocation_bitmap_root == 0) {
      index_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    const uint64_t group_count =
        volume_block_count_ / kOofsV2BitmapGroupBlocks +
        (volume_block_count_ % kOofsV2BitmapGroupBlocks != 0 ? 1 : 0);
    if (!bitmap_states_initialized) {
      bitmap_state_capacity =
          group_count < kOofsV2MutationMaximumBitmapStates
              ? static_cast<uint32_t>(group_count)
              : kOofsV2MutationMaximumBitmapStates;
      if (bitmap_state_capacity == 0 ||
          !bitmap_states.Initialize(bitmap_state_capacity)) {
        index_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      for (uint32_t index = 0; index < bitmap_state_capacity; ++index) {
        bitmap_states[index].occupied = false;
        bitmap_states[index].dirty = false;
        bitmap_states[index].pinned = false;
      }
      bitmap_states_initialized = true;
    }
    for (uint64_t group = 0; group < group_count; ++group) {
      OofsMutationWorkspace::BitmapState* state = nullptr;
      for (uint32_t index = 0; index < bitmap_state_count; ++index) {
        if (bitmap_states[index].occupied &&
            bitmap_states[index].group == group) {
          state = &bitmap_states[index];
          break;
        }
      }
      if (state == nullptr) {
        uint8_t bitmap_key[kOofsV2BitmapKeyBytes]{};
        ooos::wire::Write64(bitmap_key, group);
        uint64_t bitmap_index_leaf = 0;
        MutationBuffer<uint8_t> bitmap_index_buffer(workspace_);
        if (!bitmap_index_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
          index_status = OofsVolumeStatus::kNoSpace;
          return false;
        }
        uint8_t* bitmap_index_image = bitmap_index_buffer.begin();
        if (!FindLeaf(catalog.allocation_bitmap_root,
                      OofsV2TreeKind::kBitmap, bitmap_key,
                      sizeof(bitmap_key), &bitmap_index_leaf,
                      bitmap_index_image)) {
          index_status = OofsVolumeStatus::kMalformed;
          return false;
        }
        OofsV2BtreePageView bitmap_index_page{};
        if (DecodeOofsV2BtreePage(
                bitmap_index_image, bitmap_index_leaf, volume_block_count_,
                catalog.generation, OofsV2TreeKind::kBitmap,
                &bitmap_index_page) != OofsDiskStatus::kOk) {
          index_status = OofsVolumeStatus::kMalformed;
          return false;
        }
        uint64_t bitmap_block = 0;
        for (uint32_t entry = 0; entry < bitmap_index_page.entry_count;
             ++entry) {
          const uint8_t* record =
              bitmap_index_page.entries + entry * bitmap_index_page.entry_stride;
          if (ooos::wire::Read64(record) == group) {
            bitmap_block =
                ooos::wire::Read64(record + bitmap_index_page.key_bytes);
            break;
          }
        }
        if (bitmap_block == 0) continue;
        uint32_t available_state = kOofsV2MutationMaximumBitmapStates;
        for (uint32_t index = 0;
             index < bitmap_state_capacity; ++index) {
          if (!bitmap_states[index].occupied) {
            available_state = index;
            break;
          }
        }
        if (available_state == bitmap_state_capacity) {
          index_status = OofsVolumeStatus::kTransactionTooLarge;
          return false;
        }
        state = &bitmap_states[available_state];
        ++bitmap_state_count;
        state->occupied = true;
        state->dirty = false;
        state->pinned = false;
        state->group = group;
        state->block = bitmap_block;
        if (!ReadVolumeBlock(bitmap_block, state->image)) {
          index_status = OofsVolumeStatus::kIoError;
          return false;
        }
        OofsV2BitmapView bitmap{};
        if (DecodeOofsV2BitmapBlock(state->image, group, &bitmap) !=
            OofsDiskStatus::kOk) {
          index_status = OofsVolumeStatus::kMalformed;
          return false;
        }
      }

      const uint64_t group_start = group * kOofsV2BitmapGroupBlocks;
      const uint64_t group_end =
          volume_block_count_ - group_start < kOofsV2BitmapGroupBlocks
              ? volume_block_count_
              : group_start + kOofsV2BitmapGroupBlocks;
      for (uint64_t block = group_start + 1; block < group_end; ++block) {
        const uint64_t bit = block - group_start;
        uint8_t& byte = state->image[kOofsV2BitmapHeaderBytes + bit / 8];
        const uint8_t mask = static_cast<uint8_t>(1u << (bit % 8));
        if ((byte & mask) != 0) continue;
        byte |= mask;
        state->dirty = true;
        *block_out = block;
        return true;
      }
      if (!state->dirty) {
        state->occupied = false;
        --bitmap_state_count;
      }
    }
    index_status = OofsVolumeStatus::kNoSpace;
    return false;
  };

  uint64_t object_path_blocks[kOofsV2MaximumTreeDepth]{};
  uint16_t object_path_children[kOofsV2MaximumTreeDepth]{};
  uint32_t object_path_count = 0;
  uint64_t directory_path_blocks[kOofsV2MaximumTreeDepth]{};
  uint16_t directory_path_children[kOofsV2MaximumTreeDepth]{};
  uint32_t directory_path_count = 0;
  uint64_t target_leaf = 0;
  if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, object_key,
                sizeof(object_key), &target_leaf, parent_image,
                object_path_blocks, object_path_children,
                kOofsV2MaximumTreeDepth, &object_path_count) ||
      !FindLeaf(catalog.directory_root, OofsV2TreeKind::kDirectory,
                directory_key, sizeof(directory_key), &target_leaf,
                parent_image, directory_path_blocks,
                directory_path_children, kOofsV2MaximumTreeDepth,
                &directory_path_count) ||
      object_path_count == 0 || directory_path_count == 0) {
    return OofsVolumeStatus::kMalformed;
  }
  uint64_t maximum_index_page_count =
      2ull * object_path_count + 1 + 2ull * directory_path_count + 1;
  if (maximum_index_page_count > kOofsV2JournalMaximumImages)
    maximum_index_page_count = kOofsV2JournalMaximumImages;
  MutationBuffer<StagedTreePage> index_pages(workspace_);
  if (!index_pages.Initialize(maximum_index_page_count))
    return OofsVolumeStatus::kNoSpace;
  uint32_t index_page_count = 0;
  auto stage_index_page = [&](uint64_t block, const uint8_t* image) {
    for (uint32_t index = 0; index < index_page_count; ++index) {
      if (index_pages[index].block != block) continue;
      for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
        index_pages[index].image[byte] = image[byte];
      return true;
    }
    if (index_page_count == maximum_index_page_count) {
      index_status = OofsVolumeStatus::kTransactionTooLarge;
      return false;
    }
    StagedTreePage& staged = index_pages[index_page_count++];
    staged.block = block;
    for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
      staged.image[byte] = image[byte];
    return true;
  };
  auto insert_tree_entry = [&](uint64_t* root, OofsV2TreeKind tree_kind,
                               const uint8_t* insert_key,
                               uint16_t insert_key_bytes,
                               const uint8_t* insert_value,
                               uint16_t insert_value_bytes) {
    uint64_t path_blocks[kOofsV2MaximumTreeDepth]{};
    uint16_t path_children[kOofsV2MaximumTreeDepth]{};
    uint32_t path_count = 0;
    uint64_t leaf_block = 0;
    MutationBuffer<uint8_t> leaf_buffer(workspace_);
    if (!leaf_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
      index_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    uint8_t* leaf_image = leaf_buffer.begin();
    if (root == nullptr || *root == 0 ||
        !FindLeaf(*root, tree_kind, insert_key, insert_key_bytes, &leaf_block,
                  leaf_image, path_blocks, path_children,
                  kOofsV2MaximumTreeDepth, &path_count)) {
      index_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    OofsV2BtreePageView leaf_page{};
    if (DecodeOofsV2BtreePage(leaf_image, leaf_block, volume_block_count_,
                              catalog.generation, tree_kind, &leaf_page) !=
        OofsDiskStatus::kOk ||
        leaf_page.level != 0 || leaf_page.key_bytes != insert_key_bytes ||
        leaf_page.value_bytes != insert_value_bytes) {
      index_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    const uint32_t stride = insert_key_bytes + insert_value_bytes;
    const uint32_t capacity =
        (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) / stride;
    uint32_t insertion_index = 0;
    while (insertion_index < leaf_page.entry_count &&
           CompareKey(tree_kind,
                      leaf_page.entries + insertion_index * stride,
                      insert_key) < 0) {
      ++insertion_index;
    }
    if (insertion_index < leaf_page.entry_count &&
        CompareKey(tree_kind, leaf_page.entries + insertion_index * stride,
                   insert_key) == 0) {
      index_status = OofsVolumeStatus::kAlreadyExists;
      return false;
    }
    if (leaf_page.entry_count < capacity) {
      if (!InsertLeaf(leaf_image, leaf_block, volume_block_count_,
                      catalog.generation, new_generation, tree_kind,
                      insert_key, insert_key_bytes, insert_value,
                      insert_value_bytes) ||
          !stage_index_page(leaf_block, leaf_image)) {
        if (index_status == OofsVolumeStatus::kOk)
          index_status = OofsVolumeStatus::kMalformed;
        return false;
      }
      return true;
    }

    MutationBuffer<uint8_t> merged_entries(workspace_);
    const uint32_t combined_count = leaf_page.entry_count + 1;
    if (!merged_entries.Initialize(static_cast<uint64_t>(combined_count) *
                                   stride)) {
      index_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    uint32_t old_index = 0;
    for (uint32_t combined_index = 0; combined_index < combined_count;
         ++combined_index) {
      uint8_t* destination = merged_entries.begin() + combined_index * stride;
      if (combined_index == insertion_index) {
        for (uint32_t byte = 0; byte < insert_key_bytes; ++byte)
          destination[byte] = insert_key[byte];
        for (uint32_t byte = 0; byte < insert_value_bytes; ++byte)
          destination[insert_key_bytes + byte] = insert_value[byte];
      } else {
        const uint8_t* source = leaf_page.entries + old_index++ * stride;
        for (uint32_t byte = 0; byte < stride; ++byte)
          destination[byte] = source[byte];
      }
    }
    const uint32_t split_index = combined_count / 2;
    uint64_t right_leaf_block = 0;
    if (!allocate_index_page(&right_leaf_block)) return false;
    const uint64_t old_right_sibling = leaf_page.right_sibling;
    InitializeBtreePage(leaf_image, tree_kind, 0,
                        static_cast<uint16_t>(split_index), insert_key_bytes,
                        insert_value_bytes, new_generation, right_leaf_block,
                        0);
    for (uint32_t byte = 0; byte < split_index * stride; ++byte)
      leaf_image[kOofsV2BtreePageHeaderBytes + byte] = merged_entries[byte];
    MutationBuffer<uint8_t> right_leaf_buffer(workspace_);
    if (!right_leaf_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
      index_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    uint8_t* right_leaf_image = right_leaf_buffer.begin();
    const uint32_t right_count = combined_count - split_index;
    InitializeBtreePage(right_leaf_image, tree_kind, 0,
                        static_cast<uint16_t>(right_count), insert_key_bytes,
                        insert_value_bytes, new_generation, old_right_sibling,
                        0);
    for (uint32_t byte = 0; byte < right_count * stride; ++byte)
      right_leaf_image[kOofsV2BtreePageHeaderBytes + byte] =
          merged_entries[split_index * stride + byte];
    if (!stage_index_page(leaf_block, leaf_image) ||
        !stage_index_page(right_leaf_block, right_leaf_image)) {
      return false;
    }

    uint8_t separator_key[kOofsV2DirectoryKeyBytes]{};
    for (uint32_t byte = 0; byte < insert_key_bytes; ++byte)
      separator_key[byte] = merged_entries[split_index * stride + byte];
    uint64_t split_right_child = right_leaf_block;
    bool propagate_split = true;
    const uint32_t parent_count = path_count - 1;
    MutationBuffer<uint8_t> parent_images(workspace_);
    if (!parent_images.Initialize(static_cast<uint64_t>(parent_count) *
                                  kOofsV2FilesystemBlockBytes)) {
      index_status = OofsVolumeStatus::kNoSpace;
      return false;
    }
    for (uint32_t index = 0; index < parent_count; ++index) {
      if (!ReadVolumeBlock(path_blocks[index],
                           parent_images.begin() +
                               static_cast<uint64_t>(index) *
                                   kOofsV2FilesystemBlockBytes)) {
        index_status = OofsVolumeStatus::kIoError;
        return false;
      }
    }
    for (int32_t parent_index = static_cast<int32_t>(parent_count) - 1;
         parent_index >= 0 && propagate_split; --parent_index) {
      uint8_t* parent_image =
          parent_images.begin() +
          static_cast<uint64_t>(parent_index) *
              kOofsV2FilesystemBlockBytes;
      OofsV2BtreePageView parent_page{};
      if (DecodeOofsV2BtreePage(
              parent_image, path_blocks[parent_index], volume_block_count_,
              catalog.generation, tree_kind, &parent_page) !=
          OofsDiskStatus::kOk) {
        index_status = OofsVolumeStatus::kMalformed;
        return false;
      }
      const uint16_t child_index = path_children[parent_index];
      const uint32_t internal_stride = parent_page.key_bytes + sizeof(uint64_t);
      const uint32_t internal_capacity =
          (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) /
          internal_stride;
      if (child_index > parent_page.entry_count) {
        index_status = OofsVolumeStatus::kMalformed;
        return false;
      }
      if (parent_page.entry_count < internal_capacity) {
        if (!InsertInternal(parent_image, path_blocks[parent_index],
                            volume_block_count_, catalog.generation,
                            new_generation, tree_kind, child_index,
                            separator_key, split_right_child) ||
            !stage_index_page(path_blocks[parent_index], parent_image)) {
          if (index_status == OofsVolumeStatus::kOk)
            index_status = OofsVolumeStatus::kMalformed;
          return false;
        }
        propagate_split = false;
        break;
      }

      MutationBuffer<uint8_t> combined_internal(workspace_);
      const uint32_t combined_internal_count = parent_page.entry_count + 1;
      if (!combined_internal.Initialize(
              static_cast<uint64_t>(combined_internal_count) *
              internal_stride)) {
        index_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      uint32_t existing_index = 0;
      for (uint32_t index = 0; index < combined_internal_count; ++index) {
        uint8_t* destination = combined_internal.begin() + index * internal_stride;
        if (index == child_index) {
          for (uint32_t byte = 0; byte < parent_page.key_bytes; ++byte)
            destination[byte] = separator_key[byte];
          ooos::wire::Write64(destination + parent_page.key_bytes,
                              split_right_child);
        } else {
          const uint8_t* source = parent_page.entries +
                                  existing_index++ * internal_stride;
          for (uint32_t byte = 0; byte < internal_stride; ++byte)
            destination[byte] = source[byte];
        }
      }
      const uint32_t promote_index = combined_internal_count / 2;
      const uint8_t* promoted =
          combined_internal.begin() + promote_index * internal_stride;
      for (uint32_t byte = 0; byte < parent_page.key_bytes; ++byte)
        separator_key[byte] = promoted[byte];
      const uint64_t right_first_child =
          ooos::wire::Read64(promoted + parent_page.key_bytes);
      uint64_t right_internal_block = 0;
      if (!allocate_index_page(&right_internal_block)) return false;
      InitializeBtreePage(parent_image, tree_kind, parent_page.level,
                          static_cast<uint16_t>(promote_index),
                          parent_page.key_bytes, 0, new_generation, 0,
                          parent_page.first_child);
      for (uint32_t byte = 0; byte < promote_index * internal_stride; ++byte)
        parent_image[kOofsV2BtreePageHeaderBytes + byte] =
            combined_internal[byte];
      MutationBuffer<uint8_t> right_internal_buffer(workspace_);
      if (!right_internal_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
        index_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      uint8_t* right_internal_image = right_internal_buffer.begin();
      const uint32_t right_internal_count =
          combined_internal_count - promote_index - 1;
      InitializeBtreePage(right_internal_image, tree_kind, parent_page.level,
                          static_cast<uint16_t>(right_internal_count),
                          parent_page.key_bytes, 0, new_generation, 0,
                          right_first_child);
      for (uint32_t byte = 0; byte < right_internal_count * internal_stride;
           ++byte) {
        right_internal_image[kOofsV2BtreePageHeaderBytes + byte] =
            combined_internal[(promote_index + 1) * internal_stride + byte];
      }
      if (!stage_index_page(path_blocks[parent_index], parent_image) ||
          !stage_index_page(right_internal_block, right_internal_image)) {
        return false;
      }
      split_right_child = right_internal_block;
    }
    if (propagate_split) {
      const uint8_t root_level =
          parent_count == 0
              ? 0
              : parent_images.begin()[7];
      if (root_level >= kOofsV2MaximumTreeLevel) {
        index_status = OofsVolumeStatus::kTransactionTooLarge;
        return false;
      }
      uint64_t new_root_block = 0;
      if (!allocate_index_page(&new_root_block)) return false;
      MutationBuffer<uint8_t> new_root_buffer(workspace_);
      if (!new_root_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
        index_status = OofsVolumeStatus::kNoSpace;
        return false;
      }
      uint8_t* new_root_image = new_root_buffer.begin();
      InitializeBtreePage(new_root_image, tree_kind, root_level + 1, 1,
                          insert_key_bytes, 0, new_generation, 0,
                          path_blocks[0]);
      uint8_t* root_entry = new_root_image + kOofsV2BtreePageHeaderBytes;
      for (uint32_t byte = 0; byte < insert_key_bytes; ++byte)
        root_entry[byte] = separator_key[byte];
      ooos::wire::Write64(root_entry + insert_key_bytes, split_right_child);
      if (!stage_index_page(new_root_block, new_root_image)) return false;
      *root = new_root_block;
    }
    return true;
  };

  uint64_t object_root = catalog.object_root;
  uint64_t directory_root = catalog.directory_root;
  if (!insert_tree_entry(&object_root, OofsV2TreeKind::kObject, object_key,
                         sizeof(object_key), object_value,
                         sizeof(object_value)) ||
      !insert_tree_entry(&directory_root, OofsV2TreeKind::kDirectory,
                         directory_key, sizeof(directory_key), object_key,
                         sizeof(object_key))) {
    return index_status;
  }
  catalog.object_root = object_root;
  catalog.directory_root = directory_root;
  ooos::wire::Write64(catalog_image + 8, new_generation);
  ooos::wire::Write64(catalog_image + 16, catalog.object_root);
  ooos::wire::Write64(catalog_image + 24, catalog.directory_root);

  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(kOofsV2RootCatalogBlock, catalog_image) !=
          OofsMetadataPlanStatus::kOk) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  for (uint32_t index = 0; index < index_page_count; ++index) {
    if (plan.AddReplacement(index_pages[index].block,
                            index_pages[index].image) !=
        OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  for (uint32_t index = 0; index < bitmap_state_capacity; ++index) {
    const OofsMutationWorkspace::BitmapState& state = bitmap_states[index];
    if (state.occupied && state.dirty &&
        plan.AddReplacement(state.block, state.image) !=
            OofsMetadataPlanStatus::kOk) {
      return OofsVolumeStatus::kTransactionTooLarge;
    }
  }
  uint64_t created_revision = 1;
  OofsVolumeStatus status = OofsVolumeStatus::kOk;
  if (transaction_id_ != 0) {
    status = TransactionRevision(next_id, 0, true, &created_revision);
    if (status != OofsVolumeStatus::kOk) return status;
  }
  status = CommitMetadataPlan(plan);
  if (status != OofsVolumeStatus::kOk) {
    if (transaction_id_ != 0) ClearTransactionRevision(next_id);
    return status;
  }
  status = RefreshReader();
  if (status != OofsVolumeStatus::kOk) return OofsVolumeStatus::kOutcomeUnknown;
  *object_id = next_id;
  *revision = created_revision;
  return OofsVolumeStatus::kOk;
}

OofsVolumeStatus OofsVolume::Move(
    uint64_t source_parent_id, const uint8_t* source_name,
    uint8_t source_name_length, uint64_t destination_parent_id,
    const uint8_t* destination_name, uint8_t destination_name_length,
    uint64_t object_id, uint64_t expected_revision, uint64_t* new_revision) {
  if (!reader_.mounted() || source_parent_id == 0 ||
      destination_parent_id == 0 || object_id == 0 ||
      expected_revision == 0 || new_revision == nullptr ||
      !ValidName(source_name, source_name_length) ||
      !ValidName(destination_name, destination_name_length)) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  OofsReadOnlyEntry source_entry{};
  const OofsReadOnlyStatus source_status =
      reader_.Lookup(source_parent_id, source_name, source_name_length,
                     &source_entry);
  if (source_status != OofsReadOnlyStatus::kOk)
    return MapReaderStatus(source_status);
  if (source_entry.object_id != object_id)
    return OofsVolumeStatus::kConflict;
  if (source_entry.revision != expected_revision)
    return OofsVolumeStatus::kConflict;
  OofsReadOnlyEntry destination_entry{};
  const OofsReadOnlyStatus destination_status = reader_.Lookup(
      destination_parent_id, destination_name, destination_name_length,
      &destination_entry);
  bool same_name = source_parent_id == destination_parent_id &&
                   source_name_length == destination_name_length;
  for (uint32_t index = 0; same_name && index < source_name_length; ++index)
    same_name = source_name[index] == destination_name[index];
  if (destination_status == OofsReadOnlyStatus::kOk) {
    if (destination_entry.object_id != object_id)
      return OofsVolumeStatus::kAlreadyExists;
    if (!same_name) return OofsVolumeStatus::kMalformed;
  }
  if (destination_status != OofsReadOnlyStatus::kOk &&
      destination_status != OofsReadOnlyStatus::kNotFound) {
    return MapReaderStatus(destination_status);
  }
  if (same_name) {
    *new_revision = expected_revision;
    return OofsVolumeStatus::kOk;
  }
  uint64_t next_revision = 0;
  OofsVolumeStatus revision_status = TransactionRevision(
      object_id, expected_revision, false, &next_revision);
  if (revision_status != OofsVolumeStatus::kOk) return revision_status;

  MutationBuffer<uint8_t> catalog_buffer(workspace_);
  MutationBuffer<uint8_t> object_buffer(workspace_);
  MutationBuffer<uint8_t> source_directory_buffer(workspace_);
  MutationBuffer<uint8_t> destination_directory_buffer(workspace_);
  if (!catalog_buffer.Initialize(kOofsV2FilesystemBlockBytes) ||
      !object_buffer.Initialize(kOofsV2FilesystemBlockBytes) ||
      !source_directory_buffer.Initialize(kOofsV2FilesystemBlockBytes) ||
      !destination_directory_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
    return OofsVolumeStatus::kNoSpace;
  }
  uint8_t* catalog_image = catalog_buffer.begin();
  if (!ReadVolumeBlock(kOofsV2RootCatalogBlock, catalog_image))
    return OofsVolumeStatus::kIoError;
  OofsV2RootCatalogView catalog{};
  if (DecodeOofsV2RootCatalog(catalog_image, volume_block_count_, &catalog) !=
          OofsDiskStatus::kOk ||
      catalog.generation == UINT64_MAX) {
    return OofsVolumeStatus::kMalformed;
  }
  const uint64_t generation = catalog.generation + 1;

  uint64_t parent_leaf = 0;
  uint8_t parent_image[kOofsV2FilesystemBlockBytes]{};
  auto read_object = [&](uint64_t id, OofsV2ObjectView* object) {
    if (id == 0 || object == nullptr) return false;
    uint8_t key[sizeof(uint64_t)]{};
    ooos::wire::Write64(key, id);
    if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, key,
                  sizeof(key), &parent_leaf, parent_image)) {
      return false;
    }
    OofsV2BtreePageView page{};
    if (DecodeOofsV2BtreePage(parent_image, parent_leaf, volume_block_count_,
                              catalog.generation, OofsV2TreeKind::kObject,
                              &page) != OofsDiskStatus::kOk) {
      return false;
    }
    for (uint32_t index = 0; index < page.entry_count; ++index) {
      const uint8_t* record = page.entries + index * page.entry_stride;
      if (ooos::wire::Read64(record) == id) {
        return DecodeOofsV2ObjectValue(id, record + page.key_bytes, object) ==
               OofsDiskStatus::kOk;
      }
    }
    return false;
  };
  OofsV2ObjectView source_parent{};
  if (!read_object(source_parent_id, &source_parent))
    return OofsVolumeStatus::kMalformed;
  if (source_parent.kind != 1) return OofsVolumeStatus::kInvalidArgument;
  OofsV2ObjectView destination_parent{};
  if (!read_object(destination_parent_id, &destination_parent))
    return OofsVolumeStatus::kMalformed;
  if (destination_parent.kind != 1) return OofsVolumeStatus::kInvalidArgument;
  if (source_entry.kind == 1) {
    uint64_t ancestor = destination_parent_id;
    bool reached_root = false;
    for (uint32_t depth = 0; depth < kOofsV2MaximumTreeDepth; ++depth) {
      if (ancestor == object_id) return OofsVolumeStatus::kInvalidArgument;
      OofsV2ObjectView ancestor_object{};
      if (!read_object(ancestor, &ancestor_object))
        return OofsVolumeStatus::kMalformed;
      if (ancestor_object.parent_id == 0 ||
          ancestor_object.parent_id == ancestor) {
        reached_root = true;
        break;
      }
      ancestor = ancestor_object.parent_id;
    }
    if (!reached_root) return OofsVolumeStatus::kMalformed;
  }

  uint8_t object_key[sizeof(uint64_t)]{};
  ooos::wire::Write64(object_key, object_id);
  uint64_t object_leaf = 0;
  uint8_t* object_image = object_buffer.begin();
  if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, object_key,
                sizeof(object_key), &object_leaf, object_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV2BtreePageView object_page{};
  if (DecodeOofsV2BtreePage(object_image, object_leaf, volume_block_count_,
                            catalog.generation, OofsV2TreeKind::kObject,
                            &object_page) != OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  bool object_found = false;
  for (uint32_t index = 0; index < object_page.entry_count; ++index) {
    uint8_t* record = object_image + kOofsV2BtreePageHeaderBytes +
                      index * object_page.entry_stride;
    if (ooos::wire::Read64(record) != object_id) continue;
    OofsV2ObjectView object{};
    if (DecodeOofsV2ObjectValue(object_id, record + object_page.key_bytes,
                                &object) != OofsDiskStatus::kOk ||
        object.parent_id != source_parent_id ||
        object.revision != expected_revision) {
      return OofsVolumeStatus::kConflict;
    }
    ooos::wire::Write64(record + object_page.key_bytes + 8, next_revision);
    ooos::wire::Write64(record + object_page.key_bytes + 16,
                        destination_parent_id);
    ooos::wire::Write64(object_image + 16, generation);
    object_found = true;
    break;
  }
  if (!object_found) return OofsVolumeStatus::kNotFound;

  uint8_t source_key[kOofsV2DirectoryKeyBytes]{};
  ooos::wire::Write64(source_key, source_parent_id);
  source_key[8] = source_name_length;
  for (uint32_t index = 0; index < source_name_length; ++index)
    source_key[9 + index] = source_name[index];
  uint64_t source_leaf = 0;
  uint8_t* source_image = source_directory_buffer.begin();
  if (!FindLeaf(catalog.directory_root, OofsV2TreeKind::kDirectory,
                source_key, sizeof(source_key), &source_leaf, source_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  uint8_t destination_key[kOofsV2DirectoryKeyBytes]{};
  ooos::wire::Write64(destination_key, destination_parent_id);
  destination_key[8] = destination_name_length;
  for (uint32_t index = 0; index < destination_name_length; ++index)
    destination_key[9 + index] = destination_name[index];
  uint64_t destination_leaf = 0;
  uint8_t* destination_image = destination_directory_buffer.begin();
  if (!FindLeaf(catalog.directory_root, OofsV2TreeKind::kDirectory,
                destination_key, sizeof(destination_key), &destination_leaf,
                destination_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  if (!RemoveLeafEntry(source_image, source_leaf, volume_block_count_,
                       catalog.generation, generation,
                       OofsV2TreeKind::kDirectory, source_key,
                       sizeof(source_key), kOofsV2DirectoryValueBytes)) {
    return OofsVolumeStatus::kMalformed;
  }
  if (source_leaf == destination_leaf) {
    for (uint32_t byte = 0; byte < kOofsV2FilesystemBlockBytes; ++byte)
      destination_image[byte] = source_image[byte];
  }
  const uint64_t destination_old_generation =
      source_leaf == destination_leaf ? generation : catalog.generation;
  uint8_t object_value[sizeof(uint64_t)]{};
  ooos::wire::Write64(object_value, object_id);
  if (!InsertLeaf(destination_image, destination_leaf, volume_block_count_,
                  destination_old_generation, generation,
                  OofsV2TreeKind::kDirectory, destination_key,
                  sizeof(destination_key), object_value,
                  sizeof(object_value))) {
    return OofsVolumeStatus::kNoSpace;
  }
  ooos::wire::Write64(catalog_image + 8, generation);

  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(kOofsV2RootCatalogBlock, catalog_image) !=
          OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(object_leaf, object_image) !=
          OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(source_leaf,
                          source_leaf == destination_leaf ? destination_image
                                                          : source_image) !=
          OofsMetadataPlanStatus::kOk ||
      (destination_leaf != source_leaf &&
       plan.AddReplacement(destination_leaf, destination_image) !=
           OofsMetadataPlanStatus::kOk)) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  OofsVolumeStatus status = CommitMetadataPlan(plan);
  if (status != OofsVolumeStatus::kOk) return status;
  status = RefreshReader();
  if (status != OofsVolumeStatus::kOk) return OofsVolumeStatus::kOutcomeUnknown;
  *new_revision = next_revision;
  return OofsVolumeStatus::kOk;
}

OofsVolumeStatus OofsVolume::Remove(uint64_t parent_id, const uint8_t* name,
                                    uint8_t name_length, uint64_t object_id,
                                    uint64_t expected_revision) {
  if (!reader_.mounted() || parent_id == 0 || object_id == 0 ||
      expected_revision == 0 || !ValidName(name, name_length)) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  OofsReadOnlyEntry entry{};
  const OofsReadOnlyStatus lookup =
      reader_.Lookup(parent_id, name, name_length, &entry);
  if (lookup != OofsReadOnlyStatus::kOk) return MapReaderStatus(lookup);
  if (entry.object_id != object_id || entry.revision != expected_revision)
    return OofsVolumeStatus::kConflict;
  if (entry.kind == 1) {
    OofsReadOnlyEntry child{};
    uint16_t count = 0;
    uint64_t next_cursor = 0;
    const OofsReadOnlyStatus enumerated =
        reader_.Enumerate(object_id, 0, 1, &child, 1, &count, &next_cursor);
    if (enumerated == OofsReadOnlyStatus::kOk && count != 0)
      return OofsVolumeStatus::kDirectoryNotEmpty;
    if (enumerated != OofsReadOnlyStatus::kEnd &&
        enumerated != OofsReadOnlyStatus::kOk) {
      return MapReaderStatus(enumerated);
    }
  } else if (entry.kind != 2) {
    return OofsVolumeStatus::kUnsupported;
  }
  uint64_t removed_revision = 0;
  uint64_t removed_size = 0;
  return ReplaceFileData(object_id, 0, 0, nullptr, 0, expected_revision,
                         &removed_revision, &removed_size, true, parent_id,
                         name, name_length);
}

}  // namespace ooos::module
