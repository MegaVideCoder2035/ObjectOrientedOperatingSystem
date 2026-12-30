#include "ooos/oofs_volume.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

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

int CompareKey(OofsV1TreeKind kind, const uint8_t* left,
               const uint8_t* right) {
  if (kind == OofsV1TreeKind::kObject || kind == OofsV1TreeKind::kBitmap) {
    const uint64_t a = ooos::wire::Read64(left);
    const uint64_t b = ooos::wire::Read64(right);
    return a < b ? -1 : a > b ? 1 : 0;
  }
  if (kind == OofsV1TreeKind::kExtent) {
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
                uint64_t new_generation, OofsV1TreeKind kind,
                const uint8_t* key, uint16_t key_bytes,
                const uint8_t* value, uint16_t value_bytes) {
  OofsV1BtreePageView page{};
  if (DecodeOofsV1BtreePage(block, block_number, volume_block_count,
                            old_generation, kind, &page) !=
          OofsDiskStatus::kOk ||
      page.level != 0 || page.key_bytes != key_bytes ||
      page.value_bytes != value_bytes || key == nullptr || value == nullptr) {
    return false;
  }
  const uint32_t stride = key_bytes + value_bytes;
  const uint32_t capacity =
      (kOofsV1FilesystemBlockBytes - kOofsV1BtreePageHeaderBytes) / stride;
  if (page.entry_count >= capacity) return false;
  uint32_t insertion = 0;
  while (insertion < page.entry_count) {
    const uint8_t* entry = page.entries + insertion * stride;
    const int order = CompareKey(kind, entry, key);
    if (order == 0) return false;
    if (order > 0) break;
    ++insertion;
  }
  uint8_t* entries = block + kOofsV1BtreePageHeaderBytes;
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
      kOofsV1FilesystemBlockBytes % device_block_size != 0 ||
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
      kOofsV1FilesystemBlockBytes / device_block_size;
  volume_block_count_ = partition_block_count / device_blocks_per_oofs_block_;
  if (workspace_ != nullptr)
    reader_.SetMountScratch(&workspace_->readonly_mount);
  if (partition_block_count % device_blocks_per_oofs_block_ != 0 ||
      volume_block_count_ <= kOofsV1FirstTreePageBlock) {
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
                      kOofsV1FilesystemBlockBytes);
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
                       kOofsV1FilesystemBlockBytes);
}

bool OofsVolume::FindLeaf(uint64_t root, OofsV1TreeKind kind,
                          const uint8_t* key, uint16_t key_bytes,
                          uint64_t* leaf_block, uint8_t* leaf_image) {
  if (root < kOofsV1FirstTreePageBlock || key == nullptr ||
      leaf_block == nullptr || leaf_image == nullptr) {
    return false;
  }
  uint64_t current = root;
  for (uint32_t depth = 0; depth <= 63; ++depth) {
    if (!ReadVolumeBlock(current, scratch_)) return false;
    OofsV1BtreePageView page{};
    if (DecodeOofsV1BtreePage(scratch_, current, volume_block_count_,
                              UINT64_MAX, kind, &page) !=
            OofsDiskStatus::kOk ||
        page.key_bytes != key_bytes) {
      return false;
    }
    if (page.level == 0) {
      *leaf_block = current;
      for (uint32_t byte = 0; byte < kOofsV1FilesystemBlockBytes; ++byte)
        leaf_image[byte] = scratch_[byte];
      return true;
    }
    uint64_t child = page.first_child;
    for (uint32_t index = 0; index < page.entry_count; ++index) {
      const uint8_t* entry = page.entries + index * page.entry_stride;
      if (CompareKey(kind, key, entry) < 0) break;
      child = ooos::wire::Read64(entry + page.key_bytes);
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
  if (offset + length > kOofsV1MaximumMutableFileBytes)
    return OofsVolumeStatus::kTransactionTooLarge;

  // Resolve the current size here; ReplaceFileData checks the revision again
  // immediately before it plans and commits the COW replacement.
  uint8_t object_key[8]{};
  ooos::wire::Write64(object_key, object_id);
  uint8_t catalog_image[kOofsV1FilesystemBlockBytes]{};
  if (!ReadVolumeBlock(kOofsV1RootCatalogBlock, catalog_image))
    return OofsVolumeStatus::kIoError;
  OofsV1RootCatalogView catalog{};
  if (DecodeOofsV1RootCatalog(catalog_image, volume_block_count_, &catalog) !=
      OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  uint64_t object_leaf = 0;
  uint8_t object_image[kOofsV1FilesystemBlockBytes]{};
  if (!FindLeaf(catalog.object_root, OofsV1TreeKind::kObject, object_key,
                sizeof(object_key), &object_leaf, object_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV1BtreePageView object_page{};
  if (DecodeOofsV1BtreePage(object_image, object_leaf, volume_block_count_,
                            catalog.generation, OofsV1TreeKind::kObject,
                            &object_page) != OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  uint8_t object_value[kOofsV1ObjectValueBytes]{};
  bool found_object = false;
  for (uint32_t index = 0; index < object_page.entry_count; ++index) {
    const uint8_t* record = object_page.entries + index * object_page.entry_stride;
    if (ooos::wire::Read64(record) != object_id) continue;
    OofsV1ObjectView object{};
    if (DecodeOofsV1ObjectValue(object_id, record + object_page.key_bytes,
                                &object) != OofsDiskStatus::kOk) {
      return OofsVolumeStatus::kMalformed;
    }
    if (object.kind != 2) return OofsVolumeStatus::kInvalidArgument;
    if (object.revision != expected_revision) return OofsVolumeStatus::kConflict;
    if (object.logical_size > kOofsV1MaximumMutableFileBytes)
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
      new_size > kOofsV1MaximumMutableFileBytes) {
    return new_size > kOofsV1MaximumMutableFileBytes
               ? OofsVolumeStatus::kTransactionTooLarge
               : OofsVolumeStatus::kInvalidArgument;
  }
  if (workspace_ == nullptr) return OofsVolumeStatus::kUnsupported;
  return ReplaceFileData(object_id, new_size, 0, nullptr, 0,
                         expected_revision, new_revision, committed_size);
}

OofsVolumeStatus OofsVolume::ReplaceFileData(
    uint64_t object_id, uint64_t new_size, uint64_t write_offset,
    const uint8_t* write_data, uint32_t write_length,
    uint64_t expected_revision, uint64_t* new_revision,
    uint64_t* committed_size) {
  if (!reader_.mounted() || object_id == 0 ||
      new_size > kOofsV1MaximumMutableFileBytes ||
      (write_length != 0 && write_data == nullptr) ||
      write_offset > new_size || write_length > new_size - write_offset ||
      expected_revision == 0 ||
      new_revision == nullptr || committed_size == nullptr) {
    return OofsVolumeStatus::kInvalidArgument;
  }
  uint8_t catalog_image[kOofsV1FilesystemBlockBytes]{};
  if (!ReadVolumeBlock(kOofsV1RootCatalogBlock, catalog_image))
    return OofsVolumeStatus::kIoError;
  OofsV1RootCatalogView catalog{};
  if (DecodeOofsV1RootCatalog(catalog_image, volume_block_count_, &catalog) !=
      OofsDiskStatus::kOk || catalog.generation == UINT64_MAX) {
    return OofsVolumeStatus::kMalformed;
  }
  const uint64_t generation = catalog.generation + 1;

  uint8_t object_key[8]{};
  ooos::wire::Write64(object_key, object_id);
  uint64_t object_leaf = 0;
  uint8_t object_image[kOofsV1FilesystemBlockBytes]{};
  if (!FindLeaf(catalog.object_root, OofsV1TreeKind::kObject, object_key,
                sizeof(object_key), &object_leaf, object_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV1BtreePageView object_page{};
  if (DecodeOofsV1BtreePage(object_image, object_leaf, volume_block_count_,
                            catalog.generation, OofsV1TreeKind::kObject,
                            &object_page) != OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  uint32_t object_index = object_page.entry_count;
  OofsV1ObjectView object{};
  for (uint32_t index = 0; index < object_page.entry_count; ++index) {
    const uint8_t* record = object_page.entries + index * object_page.entry_stride;
    if (ooos::wire::Read64(record) == object_id) {
      object_index = index;
      if (DecodeOofsV1ObjectValue(object_id,
                                  record + object_page.key_bytes, &object) !=
          OofsDiskStatus::kOk) {
        return OofsVolumeStatus::kMalformed;
      }
      break;
    }
  }
  if (object_index == object_page.entry_count) return OofsVolumeStatus::kNotFound;
  if (object.kind != 2) return OofsVolumeStatus::kInvalidArgument;
  if (object.revision != expected_revision) return OofsVolumeStatus::kConflict;
  if (object.logical_size > kOofsV1MaximumMutableFileBytes)
    return OofsVolumeStatus::kUnsupported;
  if (object.revision == UINT64_MAX) return OofsVolumeStatus::kNoSpace;
  if (workspace_->allocate == nullptr || workspace_->free == nullptr)
    return OofsVolumeStatus::kUnsupported;

  MutationBuffer<OofsV1ExtentView> old_extents(workspace_);
  uint32_t old_extent_count = 0;
  uint64_t old_logical_bytes = 0;
  uint64_t extent_leaf = 0;
  uint8_t extent_image[kOofsV1FilesystemBlockBytes]{};
  uint8_t extent_key[kOofsV1ExtentKeyBytes]{};
  ooos::wire::Write64(extent_key, object_id);
  if (catalog.extent_root != 0) {
    if (!FindLeaf(catalog.extent_root, OofsV1TreeKind::kExtent, extent_key,
                  sizeof(extent_key), &extent_leaf, extent_image)) {
      return OofsVolumeStatus::kMalformed;
    }
    OofsV1BtreePageView extent_page{};
    if (DecodeOofsV1BtreePage(extent_image, extent_leaf, volume_block_count_,
                              catalog.generation, OofsV1TreeKind::kExtent,
                              &extent_page) != OofsDiskStatus::kOk) {
      return OofsVolumeStatus::kMalformed;
    }
    for (uint32_t index = 0; index < extent_page.entry_count; ++index) {
      const uint8_t* item =
          extent_page.entries + index * extent_page.entry_stride;
      if (ooos::wire::Read64(item) == object_id) ++old_extent_count;
    }
    if (!old_extents.Initialize(old_extent_count))
      return OofsVolumeStatus::kNoSpace;
    old_extent_count = 0;
    for (uint32_t index = 0; index < extent_page.entry_count; ++index) {
      const uint8_t* item = extent_page.entries + index * extent_page.entry_stride;
      if (ooos::wire::Read64(item) != object_id) continue;
      OofsV1ExtentView extent{};
      if (DecodeOofsV1ExtentRecord(item,
                                   item + extent_page.key_bytes,
                                   volume_block_count_, &extent) !=
          OofsDiskStatus::kOk) {
        return OofsVolumeStatus::kMalformed;
      }
      if (extent.logical_offset != old_logical_bytes ||
          old_logical_bytes > object.logical_size ||
          extent.logical_bytes > object.logical_size - old_logical_bytes) {
        return OofsVolumeStatus::kMalformed;
      }
      old_extents[old_extent_count++] = extent;
      old_logical_bytes += extent.logical_bytes;
    }
    if (old_extent_count != 0 &&
        ooos::wire::Read64(extent_page.entries +
                          (extent_page.entry_count - 1) *
                              extent_page.entry_stride) == object_id &&
        extent_page.right_sibling != 0) {
      return OofsVolumeStatus::kUnsupported;
    }
  } else if (!old_extents.Initialize(0)) {
    return OofsVolumeStatus::kNoSpace;
  }
  if (old_logical_bytes != object.logical_size ||
      (object.logical_size == 0) != (old_extent_count == 0))
    return OofsVolumeStatus::kMalformed;

  if (catalog.allocation_bitmap_root == 0)
    return OofsVolumeStatus::kUnsupported;
  const uint64_t bitmap_group_count =
      1 + (volume_block_count_ - 1) / kOofsV1BitmapGroupBlocks;
  const uint32_t bitmap_state_capacity = static_cast<uint32_t>(
      bitmap_group_count < kOofsV1MutationMaximumBitmapStates
          ? bitmap_group_count
          : kOofsV1MutationMaximumBitmapStates);
  MutationBuffer<OofsMutationWorkspace::BitmapState> bitmap_states(workspace_);
  if (!bitmap_states.Initialize(bitmap_state_capacity))
    return OofsVolumeStatus::kNoSpace;
  for (OofsMutationWorkspace::BitmapState& state : bitmap_states) {
    state.occupied = false;
    state.dirty = false;
  }
  OofsVolumeStatus bitmap_status = OofsVolumeStatus::kOk;
  auto load_bitmap = [&](uint64_t group,
                         OofsMutationWorkspace::BitmapState** output) {
    *output = nullptr;
    for (OofsMutationWorkspace::BitmapState& state : bitmap_states) {
      if (state.occupied && state.group == group) {
        *output = &state;
        return true;
      }
    }
    uint8_t key[kOofsV1BitmapKeyBytes]{};
    ooos::wire::Write64(key, group);
    uint64_t index_leaf = 0;
    uint8_t index_image[kOofsV1FilesystemBlockBytes]{};
    if (!FindLeaf(catalog.allocation_bitmap_root, OofsV1TreeKind::kBitmap,
                  key, sizeof(key), &index_leaf, index_image)) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    OofsV1BtreePageView index_page{};
    if (DecodeOofsV1BtreePage(index_image, index_leaf, volume_block_count_,
                              catalog.generation, OofsV1TreeKind::kBitmap,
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
      if (!state.occupied || !state.dirty) {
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
    OofsV1BitmapView bitmap{};
    if (DecodeOofsV1BitmapBlock(free_state->image, group, &bitmap) !=
        OofsDiskStatus::kOk) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    free_state->occupied = true;
    free_state->dirty = false;
    free_state->group = group;
    free_state->block = bitmap_block;
    *output = free_state;
    return true;
  };
  auto set_bit = [&](uint64_t block, bool allocated) {
    OofsMutationWorkspace::BitmapState* state = nullptr;
    if (!load_bitmap(block / kOofsV1BitmapGroupBlocks, &state)) return false;
    if (state == nullptr) {
      bitmap_status = OofsVolumeStatus::kMalformed;
      return false;
    }
    const uint64_t bit = block % kOofsV1BitmapGroupBlocks;
    uint8_t& byte = state->image[kOofsV1BitmapHeaderBytes + bit / 8];
    const uint8_t mask = static_cast<uint8_t>(1u << (bit % 8));
    if (allocated) byte |= mask;
    else byte &= static_cast<uint8_t>(~mask);
    state->dirty = true;
    return true;
  };
  auto allocate_run = [&](uint32_t block_count, uint64_t* allocated_block) {
    if (allocated_block == nullptr || block_count == 0 ||
        block_count > kOofsV1BitmapGroupBlocks) {
      bitmap_status = OofsVolumeStatus::kInvalidArgument;
      return false;
    }
    const uint64_t group_count =
        1 + (volume_block_count_ - 1) / kOofsV1BitmapGroupBlocks;
    for (uint64_t group = 0; group < group_count; ++group) {
      OofsMutationWorkspace::BitmapState* state = nullptr;
      if (!load_bitmap(group, &state)) return false;
      if (state == nullptr) continue;
      const uint64_t group_start = group * kOofsV1BitmapGroupBlocks;
      const uint64_t first = group_start < kOofsV1FirstTreePageBlock
                                 ? kOofsV1FirstTreePageBlock
                                 : group_start;
      const uint64_t group_end =
          volume_block_count_ - group_start < kOofsV1BitmapGroupBlocks
              ? volume_block_count_
              : group_start + kOofsV1BitmapGroupBlocks;
      uint32_t free_run = 0;
      uint64_t free_run_start = 0;
      for (uint64_t block = first; block < group_end; ++block) {
        const uint64_t bit = block - group_start;
        const bool occupied =
            ((state->image[kOofsV1BitmapHeaderBytes + bit / 8] >>
              (bit % 8)) & 1u) != 0;
        if (occupied) {
          free_run = 0;
          continue;
        }
        if (free_run == 0) free_run_start = block;
        ++free_run;
        if (free_run != block_count) continue;
        for (uint32_t index = 0; index < block_count; ++index) {
          if (!set_bit(free_run_start + index, true)) return false;
        }
        *allocated_block = free_run_start;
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
  const uint64_t rounded_new_blocks =
      new_size / kOofsV1FilesystemBlockBytes +
      (new_size % kOofsV1FilesystemBlockBytes != 0 ? 1 : 0);
  const uint32_t new_data_blocks = static_cast<uint32_t>(rounded_new_blocks);
  const uint32_t new_extent_capacity =
      new_data_blocks == 0
          ? 0
          : static_cast<uint32_t>(
                1 + (static_cast<uint64_t>(new_data_blocks) - 1) /
                        kOofsV1BitmapGroupBlocks);
  if (new_extent_capacity > kOofsV1ExtentLeafCapacity)
    return OofsVolumeStatus::kTransactionTooLarge;
  MutationBuffer<NewDataExtent> new_extents(workspace_);
  if (!new_extents.Initialize(new_extent_capacity))
    return OofsVolumeStatus::kNoSpace;
  uint32_t blocks_left = new_data_blocks;
  uint64_t logical_block = 0;
  while (blocks_left != 0) {
    const uint32_t run_blocks =
        blocks_left > kOofsV1BitmapGroupBlocks
            ? static_cast<uint32_t>(kOofsV1BitmapGroupBlocks)
            : blocks_left;
    uint64_t physical_start = 0;
    if (!allocate_run(run_blocks, &physical_start)) return bitmap_status;
    if (physical_start == 0) return OofsVolumeStatus::kNoSpace;
    NewDataExtent& extent = new_extents[new_extent_count++];
    extent.logical_offset = logical_block * kOofsV1FilesystemBlockBytes;
    extent.physical_start_block = physical_start;
    extent.block_count = run_blocks;
    const uint64_t extent_capacity =
        static_cast<uint64_t>(run_blocks) * kOofsV1FilesystemBlockBytes;
    extent.logical_bytes = new_size - extent.logical_offset < extent_capacity
                               ? new_size - extent.logical_offset
                               : extent_capacity;
    logical_block += run_blocks;
    blocks_left -= run_blocks;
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

  if (new_size != 0) {
    uint8_t* data_block = workspace_->data;
    for (uint32_t index = 0; index < new_data_blocks; ++index) {
      const uint64_t logical_offset =
          static_cast<uint64_t>(index) * kOofsV1FilesystemBlockBytes;
      for (uint32_t byte = 0; byte < kOofsV1FilesystemBlockBytes; ++byte)
        data_block[byte] = 0;
      if (logical_offset < object.logical_size) {
        const uint32_t old_bytes = static_cast<uint32_t>(
            object.logical_size - logical_offset < kOofsV1FilesystemBlockBytes
                ? object.logical_size - logical_offset
                : kOofsV1FilesystemBlockBytes);
        uint32_t bytes_read = 0;
        const OofsVolumeStatus read_status = ReadRange(
            object_id, logical_offset, data_block, old_bytes, &bytes_read);
        if (read_status != OofsVolumeStatus::kOk || bytes_read != old_bytes)
          return read_status == OofsVolumeStatus::kOk
                     ? OofsVolumeStatus::kMalformed
                     : read_status;
      }
      const uint64_t block_end = logical_offset + kOofsV1FilesystemBlockBytes;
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
            extent.logical_offset / kOofsV1FilesystemBlockBytes;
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

  uint8_t updated_extent_image[kOofsV1FilesystemBlockBytes]{};
  uint64_t updated_extent_leaf = extent_leaf;
  bool has_extent_update = false;
  if (catalog.extent_root == 0 && new_size != 0) {
    if (!allocate_run(1, &updated_extent_leaf)) return bitmap_status;
    if (updated_extent_leaf == 0) return OofsVolumeStatus::kNoSpace;
    updated_extent_image[0] = 'O';
    updated_extent_image[1] = 'O';
    updated_extent_image[2] = 'B';
    updated_extent_image[3] = 'T';
    ooos::wire::Write16(updated_extent_image + 4, 1);
    updated_extent_image[6] = static_cast<uint8_t>(OofsV1TreeKind::kExtent);
    ooos::wire::Write16(updated_extent_image + 10, kOofsV1ExtentKeyBytes);
    ooos::wire::Write16(updated_extent_image + 12, kOofsV1ExtentValueBytes);
    ooos::wire::Write64(updated_extent_image + 16, catalog.generation);
    catalog.extent_root = updated_extent_leaf;
  } else if (catalog.extent_root != 0) {
    for (uint32_t index = 0; index < kOofsV1FilesystemBlockBytes; ++index)
      updated_extent_image[index] = extent_image[index];
    OofsV1BtreePageView extent_page{};
    if (DecodeOofsV1BtreePage(updated_extent_image, updated_extent_leaf,
                              volume_block_count_, catalog.generation,
                              OofsV1TreeKind::kExtent, &extent_page) !=
        OofsDiskStatus::kOk) {
      return OofsVolumeStatus::kMalformed;
    }
    const uint32_t stride = extent_page.entry_stride;
    uint8_t* entries = updated_extent_image + kOofsV1BtreePageHeaderBytes;
    uint32_t index = 0;
    uint32_t entry_count = extent_page.entry_count;
    bool removed_extent = false;
    while (index < entry_count) {
      uint8_t* item = entries + index * stride;
      if (ooos::wire::Read64(item) != object_id) {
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
    if (removed_extent) {
      ooos::wire::Write16(updated_extent_image + 8,
                          static_cast<uint16_t>(entry_count));
      ooos::wire::Write64(updated_extent_image + 16, catalog.generation);
      has_extent_update = true;
    }
  }
  if (new_size != 0) {
    uint64_t page_generation = catalog.generation;
    for (uint32_t index = 0; index < new_extent_count; ++index) {
      const NewDataExtent& extent = new_extents[index];
      uint8_t key[kOofsV1ExtentKeyBytes]{};
      uint8_t value[kOofsV1ExtentValueBytes]{};
      ooos::wire::Write64(key, object_id);
      ooos::wire::Write64(key + 8, extent.logical_offset);
      ooos::wire::Write64(value, extent.physical_start_block);
      ooos::wire::Write32(value + 8, extent.block_count);
      ooos::wire::Write32(
          value + 12,
          static_cast<uint32_t>(extent.logical_bytes -
                                static_cast<uint64_t>(extent.block_count - 1) *
                                    kOofsV1FilesystemBlockBytes));
      if (!InsertLeaf(updated_extent_image, updated_extent_leaf,
                      volume_block_count_, page_generation, generation,
                      OofsV1TreeKind::kExtent, key, sizeof(key), value,
                      sizeof(value))) {
        return OofsVolumeStatus::kNoSpace;
      }
      page_generation = generation;
    }
    has_extent_update = true;
  }
  uint8_t* object_record = object_image + kOofsV1BtreePageHeaderBytes +
                           object_index * object_page.entry_stride +
                           object_page.key_bytes;
  ooos::wire::Write64(object_record + 8, object.revision + 1);
  ooos::wire::Write64(object_record + 24, new_size);
  ooos::wire::Write64(object_image + 16, generation);
  ooos::wire::Write64(catalog_image + 8, generation);
  ooos::wire::Write64(catalog_image + 32, catalog.extent_root);

  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(kOofsV1RootCatalogBlock, catalog_image) !=
          OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(object_leaf, object_image) !=
          OofsMetadataPlanStatus::kOk ||
      (has_extent_update &&
       plan.AddReplacement(updated_extent_leaf, updated_extent_image) !=
           OofsMetadataPlanStatus::kOk)) {
    return OofsVolumeStatus::kTransactionTooLarge;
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
  *new_revision = object.revision + 1;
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

  uint8_t catalog_image[kOofsV1FilesystemBlockBytes]{};
  if (!ReadVolumeBlock(kOofsV1RootCatalogBlock, catalog_image))
    return OofsVolumeStatus::kIoError;
  OofsV1RootCatalogView catalog{};
  if (DecodeOofsV1RootCatalog(catalog_image, volume_block_count_, &catalog) !=
      OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  if (catalog.generation == UINT64_MAX) return OofsVolumeStatus::kNoSpace;
  const uint64_t new_generation = catalog.generation + 1;

  uint8_t key[8]{};
  ooos::wire::Write64(key, parent_id);
  uint64_t parent_leaf = 0;
  uint8_t parent_image[kOofsV1FilesystemBlockBytes]{};
  if (!FindLeaf(catalog.object_root, OofsV1TreeKind::kObject, key, sizeof(key),
                &parent_leaf, parent_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV1BtreePageView parent_page{};
  if (DecodeOofsV1BtreePage(parent_image, parent_leaf, volume_block_count_,
                            catalog.generation, OofsV1TreeKind::kObject,
                            &parent_page) != OofsDiskStatus::kOk) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV1ObjectView parent{};
  bool parent_found = false;
  for (uint32_t index = 0; index < parent_page.entry_count; ++index) {
    const uint8_t* record = parent_page.entries + index * parent_page.entry_stride;
    if (ooos::wire::Read64(record) == parent_id) {
      parent_found = DecodeOofsV1ObjectValue(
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
  uint8_t object_image[kOofsV1FilesystemBlockBytes]{};
  if (!FindLeaf(catalog.object_root, OofsV1TreeKind::kObject, maximum_key,
                sizeof(maximum_key), &object_leaf, object_image)) {
    return OofsVolumeStatus::kMalformed;
  }
  OofsV1BtreePageView object_page{};
  if (DecodeOofsV1BtreePage(object_image, object_leaf, volume_block_count_,
                            catalog.generation, OofsV1TreeKind::kObject,
                            &object_page) != OofsDiskStatus::kOk ||
      object_page.level != 0 || object_page.entry_count == 0) {
    return OofsVolumeStatus::kNoSpace;
  }
  const uint64_t last_id = ooos::wire::Read64(
      object_page.entries + (object_page.entry_count - 1) *
                                 object_page.entry_stride);
  if (last_id == UINT64_MAX) return OofsVolumeStatus::kNoSpace;
  const uint64_t next_id = last_id + 1;

  uint8_t directory_key[kOofsV1DirectoryKeyBytes]{};
  ooos::wire::Write64(directory_key, parent_id);
  directory_key[8] = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    directory_key[9 + index] = name[index];
  uint64_t directory_leaf = 0;
  uint8_t directory_image[kOofsV1FilesystemBlockBytes]{};
  if (!FindLeaf(catalog.directory_root, OofsV1TreeKind::kDirectory,
                directory_key, sizeof(directory_key), &directory_leaf,
                directory_image)) {
    return OofsVolumeStatus::kMalformed;
  }

  uint8_t object_key[8]{};
  uint8_t object_value[kOofsV1ObjectValueBytes]{};
  ooos::wire::Write64(object_key, next_id);
  object_value[0] = kind;
  ooos::wire::Write64(object_value + 8, 1);
  ooos::wire::Write64(object_value + 16, parent_id);
  if (!InsertLeaf(object_image, object_leaf, volume_block_count_,
                  catalog.generation, new_generation,
                  OofsV1TreeKind::kObject, object_key, sizeof(object_key),
                  object_value, sizeof(object_value)) ||
      !InsertLeaf(directory_image, directory_leaf, volume_block_count_,
                  catalog.generation, new_generation,
                  OofsV1TreeKind::kDirectory, directory_key,
                  sizeof(directory_key), object_key, sizeof(object_key))) {
    return OofsVolumeStatus::kNoSpace;
  }
  ooos::wire::Write64(catalog_image + 8, new_generation);

  OofsMetadataPlan plan;
  if (plan.Initialize(volume_block_count_) != OofsMetadataPlanStatus::kOk ||
      plan.AddReplacement(kOofsV1RootCatalogBlock, catalog_image) !=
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

}  // namespace ooos::module
