#include "ooos/oofs_volume.h"

#include "ooos/serialization.h"
#include "ooos/wire.h"

namespace ooos::module {
namespace {

struct StagedTreePage {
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

bool IsManagedFieldName(const uint8_t* field_name, uint16_t length) {
  return field_name != nullptr && length >= 3 && field_name[0] == 'o' &&
         field_name[1] == 'o' && field_name[2] == '.';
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
      read_blocks_, context_, device_first_block_, device_block_count_,
      device_block_size_, partition_first_block_, partition_block_count_);
  return MapReaderStatus(read_status);
}

bool OofsVolume::JournalReadBlock(void* context, uint64_t block,
                                  uint8_t* output) {
  return static_cast<OofsVolume*>(context)->ReadVolumeBlock(block, output);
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
  if (!reader_.mounted() || object_id == 0 || field_name == nullptr ||
      field_name_length == 0 || encoded_value == nullptr || value_length == 0 ||
      expected_revision == 0 || new_revision == nullptr ||
      IsManagedFieldName(field_name, field_name_length)) {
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
  if (!metadata_update && object.kind != 2)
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
  if ((!metadata_update && old_stream_size > kOofsV2MaximumMutableFileBytes) ||
      (metadata_update && old_stream_size > UINT32_MAX))
    return OofsVolumeStatus::kUnsupported;
  if (object.revision == UINT64_MAX) return OofsVolumeStatus::kNoSpace;
  if (workspace_->allocate == nullptr || workspace_->free == nullptr)
    return OofsVolumeStatus::kUnsupported;

  MutationBuffer<OofsV2ExtentView> old_extents(workspace_);
  uint32_t old_extent_count = 0;
  uint64_t old_logical_bytes = 0;
  uint64_t extent_leaf = 0;
  uint64_t extent_path_blocks[kOofsV2MaximumTreeDepth]{};
  uint16_t extent_path_children[kOofsV2MaximumTreeDepth]{};
  uint32_t extent_path_count = 0;
  MutationBuffer<uint8_t> extent_image_buffer(workspace_);
  if (!extent_image_buffer.Initialize(kOofsV2FilesystemBlockBytes))
    return OofsVolumeStatus::kNoSpace;
  uint8_t* extent_image = extent_image_buffer.begin();
  uint8_t extent_key[kOofsV2ExtentKeyBytes]{};
  ooos::wire::Write64(extent_key, stream_id);
  if (catalog.extent_root != 0) {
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
    for (uint32_t index = 0; index < extent_page.entry_count; ++index) {
      const uint8_t* item =
          extent_page.entries + index * extent_page.entry_stride;
      if (ooos::wire::Read64(item) == stream_id) ++old_extent_count;
    }
    if (!old_extents.Initialize(old_extent_count))
      return OofsVolumeStatus::kNoSpace;
    old_extent_count = 0;
    for (uint32_t index = 0; index < extent_page.entry_count; ++index) {
      const uint8_t* item = extent_page.entries + index * extent_page.entry_stride;
      if (ooos::wire::Read64(item) != stream_id) continue;
      OofsV2ExtentView extent{};
      if (DecodeOofsV2ExtentRecord(item,
                                   item + extent_page.key_bytes,
                                   volume_block_count_, &extent) !=
          OofsDiskStatus::kOk) {
        return OofsVolumeStatus::kMalformed;
      }
      if (extent.logical_offset != old_logical_bytes ||
          old_logical_bytes > old_extent_size ||
          extent.logical_bytes > old_extent_size - old_logical_bytes) {
        return OofsVolumeStatus::kMalformed;
      }
      old_extents[old_extent_count++] = extent;
      old_logical_bytes += extent.logical_bytes;
    }
    if (old_extent_count != 0 &&
        ooos::wire::Read64(extent_page.entries +
                          (extent_page.entry_count - 1) *
                              extent_page.entry_stride) == stream_id &&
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
      if (ooos::wire::Read64(sibling_page.entries) == stream_id)
        return OofsVolumeStatus::kUnsupported;
    }
  } else if (!old_extents.Initialize(0)) {
    return OofsVolumeStatus::kNoSpace;
  }
  if (old_logical_bytes != old_extent_size ||
      (old_extent_size == 0) != (old_extent_count == 0)) {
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
    if (state == nullptr) return OofsVolumeStatus::kMalformed;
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

  if (catalog.extent_root == 0 && new_size != 0) {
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
      if (ooos::wire::Read64(item) != stream_id) {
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
    ooos::wire::Write64(object_record + 8, object.revision + 1);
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
  if (has_extent_update &&
      plan.AddReplacement(updated_extent_leaf, updated_extent_image) !=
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
  const OofsVolumeStatus commit = MapJournalStatus(journal_.Commit(plan));
  if (commit != OofsVolumeStatus::kOk) return commit;
  const OofsVolumeStatus refreshed = RefreshReader();
  if (refreshed != OofsVolumeStatus::kOk)
    return OofsVolumeStatus::kOutcomeUnknown;
  *new_revision = remove_object ? object.revision : object.revision + 1;
  *committed_size = new_size;
  return OofsVolumeStatus::kOk;
}

OofsVolumeStatus OofsVolume::RefreshReader() {
  return MapReaderStatus(reader_.Mount(
      read_blocks_, context_, device_first_block_, device_block_count_,
      device_block_size_, partition_first_block_, partition_block_count_));
}

OofsVolumeStatus OofsVolume::CreateDirectory(
    uint64_t parent_id, const uint8_t* name, uint8_t name_length,
    uint64_t* object_id, uint64_t* revision) {
  return CreateObject(parent_id, name, name_length, 1, object_id, revision);
}

OofsVolumeStatus OofsVolume::CreateFile(uint64_t parent_id,
                                        const uint8_t* name,
                                        uint8_t name_length,
                                        uint64_t* object_id,
                                        uint64_t* revision) {
  return CreateObject(parent_id, name, name_length, 2, object_id, revision);
}

OofsVolumeStatus OofsVolume::CreateObject(
    uint64_t parent_id, const uint8_t* name, uint8_t name_length, uint8_t kind,
    uint64_t* object_id, uint64_t* revision) {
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

  uint8_t catalog_image[kOofsV2FilesystemBlockBytes]{};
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
  uint8_t parent_image[kOofsV2FilesystemBlockBytes]{};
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
  uint8_t object_image[kOofsV2FilesystemBlockBytes]{};
  if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, maximum_key,
                sizeof(maximum_key), &object_leaf, object_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV2BtreePageView object_page{};
  if (DecodeOofsV2BtreePage(object_image, object_leaf, volume_block_count_,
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
  uint64_t directory_leaf = 0;
  uint8_t directory_image[kOofsV2FilesystemBlockBytes]{};
  if (!FindLeaf(catalog.directory_root, OofsV2TreeKind::kDirectory,
                directory_key, sizeof(directory_key), &directory_leaf,
                directory_image)) {
    return OofsVolumeStatus::kMalformed;
  }

  uint8_t object_key[8]{};
  uint8_t object_value[kOofsV2ObjectValueBytes]{};
  ooos::wire::Write64(object_key, next_id);
  object_value[0] = kind;
  ooos::wire::Write64(object_value + 8, 1);
  ooos::wire::Write64(object_value + 16, parent_id);
  if (!InsertLeaf(object_image, object_leaf, volume_block_count_,
                  catalog.generation, new_generation,
                  OofsV2TreeKind::kObject, object_key, sizeof(object_key),
                  object_value, sizeof(object_value)) ||
      !InsertLeaf(directory_image, directory_leaf, volume_block_count_,
                  catalog.generation, new_generation,
                  OofsV2TreeKind::kDirectory, directory_key,
                  sizeof(directory_key), object_key, sizeof(object_key))) {
    return OofsVolumeStatus::kNoSpace;
  }
  ooos::wire::Write64(catalog_image + 8, new_generation);

  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(kOofsV2RootCatalogBlock, catalog_image) !=
          OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(object_leaf, object_image) !=
          OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(directory_leaf, directory_image) !=
          OofsMetadataPlanStatus::kOk) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  OofsVolumeStatus status = MapJournalStatus(journal_.Commit(plan));
  if (status != OofsVolumeStatus::kOk) return status;
  status = RefreshReader();
  if (status != OofsVolumeStatus::kOk) return OofsVolumeStatus::kOutcomeUnknown;
  *object_id = next_id;
  *revision = 1;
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
  if (source_entry.revision == UINT64_MAX) return OofsVolumeStatus::kNoSpace;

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
    ooos::wire::Write64(record + object_page.key_bytes + 8,
                        expected_revision + 1);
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
  OofsVolumeStatus status = MapJournalStatus(journal_.Commit(plan));
  if (status != OofsVolumeStatus::kOk) return status;
  status = RefreshReader();
  if (status != OofsVolumeStatus::kOk) return OofsVolumeStatus::kOutcomeUnknown;
  *new_revision = expected_revision + 1;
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
  if (entry.metadata_size > kOofsV2ObjectInlineMetadataBytes)
    return OofsVolumeStatus::kUnsupported;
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
  } else if (entry.kind == 2) {
    uint64_t removed_revision = 0;
    uint64_t removed_size = 0;
    return ReplaceFileData(object_id, 0, 0, nullptr, 0, expected_revision,
                           &removed_revision, &removed_size, true, parent_id,
                           name, name_length);
  } else {
    return OofsVolumeStatus::kUnsupported;
  }
  if (workspace_ == nullptr) return OofsVolumeStatus::kUnsupported;

  MutationBuffer<uint8_t> catalog_buffer(workspace_);
  MutationBuffer<uint8_t> object_buffer(workspace_);
  MutationBuffer<uint8_t> directory_buffer(workspace_);
  if (!catalog_buffer.Initialize(kOofsV2FilesystemBlockBytes) ||
      !object_buffer.Initialize(kOofsV2FilesystemBlockBytes) ||
      !directory_buffer.Initialize(kOofsV2FilesystemBlockBytes)) {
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
  uint8_t object_key[sizeof(uint64_t)]{};
  ooos::wire::Write64(object_key, object_id);
  uint64_t object_leaf = 0;
  uint8_t* object_image = object_buffer.begin();
  if (!FindLeaf(catalog.object_root, OofsV2TreeKind::kObject, object_key,
                sizeof(object_key), &object_leaf, object_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  uint8_t directory_key[kOofsV2DirectoryKeyBytes]{};
  ooos::wire::Write64(directory_key, parent_id);
  directory_key[8] = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    directory_key[9 + index] = name[index];
  uint64_t directory_leaf = 0;
  uint8_t* directory_image = directory_buffer.begin();
  if (!FindLeaf(catalog.directory_root, OofsV2TreeKind::kDirectory,
                directory_key, sizeof(directory_key), &directory_leaf,
                directory_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  if (!RemoveLeafEntry(object_image, object_leaf, volume_block_count_,
                       catalog.generation, generation,
                       OofsV2TreeKind::kObject, object_key,
                       sizeof(object_key), kOofsV2ObjectValueBytes) ||
      !RemoveLeafEntry(directory_image, directory_leaf, volume_block_count_,
                       catalog.generation, generation,
                       OofsV2TreeKind::kDirectory, directory_key,
                       sizeof(directory_key), kOofsV2DirectoryValueBytes)) {
    return OofsVolumeStatus::kMalformed;
  }
  ooos::wire::Write64(catalog_image + 8, generation);
  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(kOofsV2RootCatalogBlock, catalog_image) !=
          OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(object_leaf, object_image) !=
          OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(directory_leaf, directory_image) !=
          OofsMetadataPlanStatus::kOk) {
    return OofsVolumeStatus::kTransactionTooLarge;
  }
  const OofsVolumeStatus status = MapJournalStatus(journal_.Commit(plan));
  if (status != OofsVolumeStatus::kOk) return status;
  return RefreshReader() == OofsVolumeStatus::kOk
             ? OofsVolumeStatus::kOk
             : OofsVolumeStatus::kOutcomeUnknown;
}

}  // namespace ooos::module
