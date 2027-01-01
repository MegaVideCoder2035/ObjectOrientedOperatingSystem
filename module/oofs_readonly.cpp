#include "ooos/oofs_readonly.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool IsValidComponent(const uint8_t* name, uint8_t length) {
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

OofsReadOnlyStatus MapDiskStatus(OofsDiskStatus status) {
  switch (status) {
    case OofsDiskStatus::kOk:
      return OofsReadOnlyStatus::kOk;
    case OofsDiskStatus::kUnsupported:
      return OofsReadOnlyStatus::kUnsupported;
    case OofsDiskStatus::kOutOfRange:
      return OofsReadOnlyStatus::kOutOfRange;
    case OofsDiskStatus::kNotFound:
      return OofsReadOnlyStatus::kNotFound;
    case OofsDiskStatus::kInvalidArgument:
      return OofsReadOnlyStatus::kInvalidArgument;
    case OofsDiskStatus::kMalformed:
      return OofsReadOnlyStatus::kMalformed;
  }
  return OofsReadOnlyStatus::kMalformed;
}

}  // namespace

OofsReadOnlyStatus OofsReadOnlyVolume::Mount(
    OofsReadDeviceBlocks read_blocks, void* context,
    uint64_t device_first_block, uint64_t device_block_count,
    uint32_t device_block_size, uint64_t partition_first_block,
    uint64_t partition_block_count) {
  mounted_ = false;
  if (read_blocks == nullptr || device_block_count == 0 ||
      (device_block_size != 512 && device_block_size != 1024 &&
       device_block_size != 2048 && device_block_size != 4096) ||
      device_first_block > UINT64_MAX - device_block_count ||
      kOofsV2FilesystemBlockBytes % device_block_size != 0) {
    return OofsReadOnlyStatus::kInvalidArgument;
  }
  const uint32_t blocks_per_volume_block =
      kOofsV2FilesystemBlockBytes / device_block_size;
  if (blocks_per_volume_block > 8 || partition_block_count == 0 ||
      partition_first_block > device_block_count ||
      partition_block_count > device_block_count - partition_first_block ||
      device_first_block > UINT64_MAX - partition_first_block) {
    return OofsReadOnlyStatus::kOutOfRange;
  }
  const uint64_t partition_start = device_first_block + partition_first_block;
  if (partition_start > UINT64_MAX - partition_block_count)
    return OofsReadOnlyStatus::kOutOfRange;
  if (partition_block_count % blocks_per_volume_block != 0)
    return OofsReadOnlyStatus::kInvalidArgument;

  read_blocks_ = read_blocks;
  context_ = context;
  device_first_block_ = device_first_block;
  device_block_count_ = device_block_count;
  partition_first_block_ = partition_first_block;
  partition_block_count_ = partition_block_count;
  device_block_size_ = device_block_size;
  device_blocks_per_oofs_block_ = blocks_per_volume_block;
  volume_block_count_ = partition_block_count / blocks_per_volume_block;
  if (volume_block_count_ <= kOofsV2FirstTreePageBlock)
    return OofsReadOnlyStatus::kOutOfRange;
  uint8_t* first = mount_scratch_ == nullptr
                       ? scratch_
                       : mount_scratch_->first_superblock;
  uint8_t* second = mount_scratch_ == nullptr
                        ? mount_scratch_fallback_
                        : mount_scratch_->second_superblock;
  OofsReadOnlyStatus status = ReadDeviceBlock(0, false, first);
  if (status != OofsReadOnlyStatus::kOk) return status;
  status = ReadDeviceBlock(1, false, second);
  if (status != OofsReadOnlyStatus::kOk) return status;
  OofsV2SuperblockView superblock{};
  status = MapDiskStatus(
      ValidateOofsV2SuperblockPair(first, second, &superblock));
  if (status != OofsReadOnlyStatus::kOk) return status;
  if (superblock.volume_block_count != volume_block_count_)
    return OofsReadOnlyStatus::kMalformed;

  status = ReadDeviceBlock(2, false, first);
  if (status != OofsReadOnlyStatus::kOk) return status;
  status = ReadDeviceBlock(17, false, second);
  if (status != OofsReadOnlyStatus::kOk) return status;
  status = MapDiskStatus(DecodeOofsV2Journal(
      first, second, volume_block_count_, &journal_));
  if (status != OofsReadOnlyStatus::kOk) return status;

  status = ReadDeviceBlock(kOofsV2RootCatalogBlock, true, scratch_);
  if (status != OofsReadOnlyStatus::kOk) return status;
  status = MapDiskStatus(DecodeOofsV2RootCatalog(
      scratch_, volume_block_count_, &catalog_));
  if (status != OofsReadOnlyStatus::kOk) return status;
  catalog_generation_ = catalog_.generation;
  if (catalog_.allocation_bitmap_root != 0) {
    OofsV2BtreePageView bitmap_root{};
    status = ReadPage(catalog_.allocation_bitmap_root,
                      OofsV2TreeKind::kBitmap, &bitmap_root);
    if (status != OofsReadOnlyStatus::kOk) return status;
  }
  if (catalog_.receipt_root != 0) {
    OofsV2BtreePageView receipt_root{};
    status = ReadPage(catalog_.receipt_root, OofsV2TreeKind::kReceipt,
                      &receipt_root);
    if (status != OofsReadOnlyStatus::kOk) return status;
  }

  OofsV2ObjectView root{};
  status = ReadObject(1, &root);
  if (status != OofsReadOnlyStatus::kOk || root.kind != 1 ||
      root.parent_id != 0) {
    return status == OofsReadOnlyStatus::kOk ? OofsReadOnlyStatus::kMalformed
                                             : status;
  }
  mounted_ = true;
  return OofsReadOnlyStatus::kOk;
}

OofsReadOnlyStatus OofsReadOnlyVolume::ReadDeviceBlock(
    uint64_t volume_block, bool apply_journal, uint8_t* output) {
  if (read_blocks_ == nullptr || output == nullptr ||
      volume_block >= volume_block_count_ ||
      volume_block > UINT64_MAX / device_blocks_per_oofs_block_) {
    return OofsReadOnlyStatus::kOutOfRange;
  }
  uint64_t source_block = volume_block;
  if (apply_journal && journal_.committed) {
    uint64_t image_block = 0;
    const OofsDiskStatus lookup =
        FindOofsV2JournalImage(journal_, volume_block, &image_block);
    if (lookup == OofsDiskStatus::kOk)
      source_block = image_block;
    else if (lookup != OofsDiskStatus::kNotFound)
      return MapDiskStatus(lookup);
  }
  if (source_block >= volume_block_count_ ||
      partition_first_block_ > UINT64_MAX - source_block *
                                                    device_blocks_per_oofs_block_) {
    return OofsReadOnlyStatus::kOutOfRange;
  }
  const uint64_t relative_device_block =
      partition_first_block_ + source_block * device_blocks_per_oofs_block_;
  if (relative_device_block > device_block_count_ ||
      device_blocks_per_oofs_block_ >
          device_block_count_ - relative_device_block) {
    return OofsReadOnlyStatus::kOutOfRange;
  }
  if (device_first_block_ > UINT64_MAX - relative_device_block)
    return OofsReadOnlyStatus::kOutOfRange;
  const uint64_t first = device_first_block_ + relative_device_block;
  if (!read_blocks_(context_, first, device_blocks_per_oofs_block_, output,
                    kOofsV2FilesystemBlockBytes)) {
    return OofsReadOnlyStatus::kIoError;
  }
  return OofsReadOnlyStatus::kOk;
}

OofsReadOnlyStatus OofsReadOnlyVolume::ReadPage(
    uint64_t page_block, OofsV2TreeKind kind, OofsV2BtreePageView* page) {
  OofsReadOnlyStatus status = ReadDeviceBlock(page_block, true, scratch_);
  if (status != OofsReadOnlyStatus::kOk) return status;
  return MapDiskStatus(DecodeOofsV2BtreePage(
      scratch_, page_block, volume_block_count_, catalog_generation_, kind,
      page));
}

int OofsReadOnlyVolume::CompareKey(OofsV2TreeKind kind, const uint8_t* left,
                                   const uint8_t* right) const {
  if (kind == OofsV2TreeKind::kReceipt) {
    for (uint32_t index = 0; index < kOofsV2ReceiptKeyBytes; ++index) {
      if (left[index] != right[index])
        return left[index] < right[index] ? -1 : 1;
    }
    return 0;
  }
  if (kind == OofsV2TreeKind::kObject) {
    const uint64_t left_id = ooos::wire::Read64(left);
    const uint64_t right_id = ooos::wire::Read64(right);
    return left_id < right_id ? -1 : left_id > right_id ? 1 : 0;
  }
  if (kind == OofsV2TreeKind::kExtent) {
    const uint64_t left_id = ooos::wire::Read64(left);
    const uint64_t right_id = ooos::wire::Read64(right);
    if (left_id != right_id) return left_id < right_id ? -1 : 1;
    const uint64_t left_offset = ooos::wire::Read64(left + 8);
    const uint64_t right_offset = ooos::wire::Read64(right + 8);
    return left_offset < right_offset ? -1 : left_offset > right_offset ? 1
                                                                        : 0;
  }
  const uint64_t left_parent = ooos::wire::Read64(left);
  const uint64_t right_parent = ooos::wire::Read64(right);
  if (left_parent != right_parent)
    return left_parent < right_parent ? -1 : 1;
  const uint8_t left_length = left[8];
  const uint8_t right_length = right[8];
  const uint32_t common =
      left_length < right_length ? left_length : right_length;
  for (uint32_t index = 0; index < common; ++index) {
    if (left[9 + index] != right[9 + index])
      return left[9 + index] < right[9 + index] ? -1 : 1;
  }
  return left_length < right_length ? -1 : left_length > right_length ? 1 : 0;
}

OofsReadOnlyStatus OofsReadOnlyVolume::FindLeaf(
    uint64_t root, OofsV2TreeKind kind, const uint8_t* key,
    uint16_t key_bytes, uint64_t* leaf_block, OofsV2BtreePageView* page) {
  if (root == 0 || key == nullptr || leaf_block == nullptr || page == nullptr)
    return OofsReadOnlyStatus::kInvalidArgument;
  uint64_t current = root;
  for (uint32_t depth = 0; depth <= 63; ++depth) {
    OofsReadOnlyStatus status = ReadPage(current, kind, page);
    if (status != OofsReadOnlyStatus::kOk) return status;
    if (page->key_bytes != key_bytes) return OofsReadOnlyStatus::kMalformed;
    if (page->level == 0) {
      *leaf_block = current;
      return OofsReadOnlyStatus::kOk;
    }
    uint64_t child = page->first_child;
    for (uint32_t index = 0; index < page->entry_count; ++index) {
      const uint8_t* entry = page->entries + index * page->entry_stride;
      if (CompareKey(kind, key, entry) < 0) break;
      child = ooos::wire::Read64(entry + page->key_bytes);
    }
    current = child;
  }
  return OofsReadOnlyStatus::kMalformed;
}

OofsReadOnlyStatus OofsReadOnlyVolume::ReadObject(
    uint64_t object_id, OofsV2ObjectView* object) {
  if (object_id == 0 || object == nullptr) return OofsReadOnlyStatus::kInvalidArgument;
  uint8_t key[8]{};
  ooos::wire::Write64(key, object_id);
  uint64_t leaf_block = 0;
  OofsV2BtreePageView page{};
  OofsReadOnlyStatus status = FindLeaf(
      catalog_.object_root, OofsV2TreeKind::kObject, key, sizeof(key),
      &leaf_block, &page);
  if (status != OofsReadOnlyStatus::kOk) return status;
  for (uint32_t index = 0; index < page.entry_count; ++index) {
    const uint8_t* entry = page.entries + index * page.entry_stride;
    const int order = CompareKey(OofsV2TreeKind::kObject, entry, key);
    if (order == 0)
      return MapDiskStatus(DecodeOofsV2ObjectValue(
          object_id, entry + page.key_bytes, object));
    if (order > 0) break;
  }
  return OofsReadOnlyStatus::kNotFound;
}

OofsReadOnlyStatus OofsReadOnlyVolume::Lookup(
    uint64_t parent_id, const uint8_t* name, uint8_t name_length,
    OofsReadOnlyEntry* entry) {
  if (!mounted_ || entry == nullptr || parent_id == 0 ||
      !IsValidComponent(name, name_length)) {
    return OofsReadOnlyStatus::kInvalidArgument;
  }
  uint8_t key[kOofsV2DirectoryKeyBytes]{};
  ooos::wire::Write64(key, parent_id);
  key[8] = name_length;
  for (uint32_t index = 0; index < name_length; ++index)
    key[9 + index] = name[index];
  uint64_t leaf_block = 0;
  OofsV2BtreePageView page{};
  OofsReadOnlyStatus status = FindLeaf(
      catalog_.directory_root, OofsV2TreeKind::kDirectory, key, sizeof(key),
      &leaf_block, &page);
  if (status != OofsReadOnlyStatus::kOk) return status;
  for (uint32_t index = 0; index < page.entry_count; ++index) {
    const uint8_t* record = page.entries + index * page.entry_stride;
    const int order = CompareKey(OofsV2TreeKind::kDirectory, record, key);
    if (order > 0) break;
    if (order != 0) continue;
    const uint64_t object_id = ooos::wire::Read64(record + page.key_bytes);
    OofsV2ObjectView object{};
    status = ReadObject(object_id, &object);
    if (status != OofsReadOnlyStatus::kOk) return status;
    if (object.parent_id != parent_id) return OofsReadOnlyStatus::kMalformed;
    entry->kind = object.kind;
    entry->object_id = object_id;
    entry->revision = object.revision;
    entry->logical_size = object.logical_size;
    entry->metadata_size = object.metadata_size;
    entry->name_length = name_length;
    for (uint32_t byte = 0; byte < name_length; ++byte)
      entry->name[byte] = name[byte];
    return OofsReadOnlyStatus::kOk;
  }
  return OofsReadOnlyStatus::kNotFound;
}

OofsReadOnlyStatus OofsReadOnlyVolume::Enumerate(
    uint64_t parent_id, uint64_t cursor, uint16_t maximum_entries,
    OofsReadOnlyEntry* entries, uint16_t entry_capacity,
    uint16_t* entry_count, uint64_t* next_cursor) {
  if (!mounted_ || parent_id == 0 || maximum_entries == 0 || entries == nullptr ||
      entry_count == nullptr || next_cursor == nullptr ||
      entry_capacity < maximum_entries) {
    return OofsReadOnlyStatus::kInvalidArgument;
  }
  uint8_t key[kOofsV2DirectoryKeyBytes]{};
  ooos::wire::Write64(key, parent_id);
  uint64_t leaf_block = 0;
  OofsV2BtreePageView page{};
  OofsReadOnlyStatus status = FindLeaf(
      catalog_.directory_root, OofsV2TreeKind::kDirectory, key, sizeof(key),
      &leaf_block, &page);
  if (status != OofsReadOnlyStatus::kOk) return status;
  uint32_t index = 0;
  while (index < page.entry_count &&
         ooos::wire::Read64(page.entries + index * page.entry_stride) <
             parent_id) {
    ++index;
  }
  uint64_t seen = 0;
  uint16_t produced = 0;
  uint64_t pages_seen = 0;
  for (;;) {
    while (index < page.entry_count) {
      const uint8_t* record = page.entries + index * page.entry_stride;
      const uint64_t record_parent = ooos::wire::Read64(record);
      if (record_parent > parent_id) goto finished;
      if (record_parent < parent_id) {
        ++index;
        continue;
      }
      uint8_t record_key[kOofsV2DirectoryKeyBytes]{};
      for (uint32_t byte = 0; byte < sizeof(record_key); ++byte)
        record_key[byte] = record[byte];
      const uint64_t object_id = ooos::wire::Read64(record + page.key_bytes);
      ++index;
      if (seen++ < cursor) continue;
      if (produced == maximum_entries) {
        goto finished;
      }
      OofsV2ObjectView object{};
      status = ReadObject(object_id, &object);
      if (status != OofsReadOnlyStatus::kOk) return status;
      if (object.parent_id != parent_id) return OofsReadOnlyStatus::kMalformed;
      OofsV2DirectoryKeyView decoded{};
      status = MapDiskStatus(DecodeOofsV2DirectoryKey(record_key, &decoded));
      if (status != OofsReadOnlyStatus::kOk)
        return status;
      OofsReadOnlyEntry& result = entries[produced++];
      result.kind = object.kind;
      result.object_id = object_id;
      result.revision = object.revision;
      result.logical_size = object.logical_size;
      result.metadata_size = object.metadata_size;
      result.name_length = decoded.name_length;
      for (uint32_t byte = 0; byte < decoded.name_length; ++byte)
        result.name[byte] = decoded.name[byte];
      // ReadObject replaced the scratch buffer, so the page view is no longer
      // valid. Re-read this leaf before continuing with the saved index.
      status = ReadPage(leaf_block, OofsV2TreeKind::kDirectory, &page);
      if (status != OofsReadOnlyStatus::kOk) return status;
    }
    if (page.right_sibling == 0) break;
    leaf_block = page.right_sibling;
    if (++pages_seen > volume_block_count_) return OofsReadOnlyStatus::kMalformed;
    status = ReadPage(leaf_block, OofsV2TreeKind::kDirectory, &page);
    if (status != OofsReadOnlyStatus::kOk) return status;
    index = 0;
  }

finished:
  if (cursor > UINT64_MAX - produced) return OofsReadOnlyStatus::kOutOfRange;
  *entry_count = produced;
  *next_cursor = cursor + produced;
  return produced == 0 ? OofsReadOnlyStatus::kEnd : OofsReadOnlyStatus::kOk;
}

OofsReadOnlyStatus OofsReadOnlyVolume::ReadRange(
    uint64_t object_id, uint64_t offset, uint8_t* output, uint32_t capacity,
    uint32_t* bytes_read) {
  if (!mounted_ || object_id == 0 || bytes_read == nullptr ||
      (capacity != 0 && output == nullptr)) {
    return OofsReadOnlyStatus::kInvalidArgument;
  }
  *bytes_read = 0;
  OofsV2ObjectView object{};
  OofsReadOnlyStatus status = ReadObject(object_id, &object);
  if (status != OofsReadOnlyStatus::kOk) return status;
  if (object.kind != 2) return OofsReadOnlyStatus::kInvalidArgument;
  return ReadExtentStream(object_id, object.logical_size, offset, output,
                          capacity, bytes_read);
}

OofsReadOnlyStatus OofsReadOnlyVolume::ReadMetadata(
    uint64_t object_id, uint8_t* output, uint32_t capacity,
    uint32_t* bytes_read) {
  if (!mounted_ || object_id == 0 || object_id >= (1ull << 63) ||
      bytes_read == nullptr || (capacity != 0 && output == nullptr)) {
    return OofsReadOnlyStatus::kInvalidArgument;
  }
  *bytes_read = 0;
  OofsV2ObjectView object{};
  OofsReadOnlyStatus status = ReadObject(object_id, &object);
  if (status != OofsReadOnlyStatus::kOk) return status;
  if (object.metadata_size > UINT32_MAX) return OofsReadOnlyStatus::kOutOfRange;
  if (object.metadata_size > capacity) return OofsReadOnlyStatus::kBufferTooSmall;
  if (object.metadata_size <= kOofsV2ObjectInlineMetadataBytes) {
    for (uint32_t index = 0; index < object.inline_metadata_length; ++index)
      output[index] = object.inline_metadata[index];
    *bytes_read = object.inline_metadata_length;
    return OofsReadOnlyStatus::kOk;
  }
  return ReadExtentStream(object_id | (1ull << 63), object.metadata_size, 0,
                          output, static_cast<uint32_t>(object.metadata_size),
                          bytes_read);
}

OofsReadOnlyStatus OofsReadOnlyVolume::MetadataInfo(
    uint64_t object_id, uint64_t* metadata_size, uint64_t* revision) {
  if (!mounted_ || object_id == 0 || object_id >= (1ull << 63) ||
      metadata_size == nullptr || revision == nullptr) {
    return OofsReadOnlyStatus::kInvalidArgument;
  }
  OofsV2ObjectView object{};
  const OofsReadOnlyStatus status = ReadObject(object_id, &object);
  if (status != OofsReadOnlyStatus::kOk) return status;
  *metadata_size = object.metadata_size;
  *revision = object.revision;
  return OofsReadOnlyStatus::kOk;
}

OofsReadOnlyStatus OofsReadOnlyVolume::ReadExtentStream(
    uint64_t stream_id, uint64_t stream_size, uint64_t offset,
    uint8_t* output, uint32_t capacity, uint32_t* bytes_read) {
  if (stream_id == 0 || bytes_read == nullptr ||
      (capacity != 0 && output == nullptr)) {
    return OofsReadOnlyStatus::kInvalidArgument;
  }
  if (offset > stream_size) return OofsReadOnlyStatus::kOutOfRange;
  uint64_t remaining = stream_size - offset;
  if (remaining > capacity) remaining = capacity;
  if (remaining == 0) return OofsReadOnlyStatus::kOk;

  uint8_t key[kOofsV2ExtentKeyBytes]{};
  ooos::wire::Write64(key, stream_id);
  ooos::wire::Write64(key + 8, offset);
  uint64_t leaf_block = 0;
  OofsV2BtreePageView page{};
  OofsReadOnlyStatus status =
      FindLeaf(catalog_.extent_root, OofsV2TreeKind::kExtent, key,
               sizeof(key), &leaf_block, &page);
  if (status != OofsReadOnlyStatus::kOk) return status;
  uint32_t index = 0;
  while (index < page.entry_count &&
         CompareKey(OofsV2TreeKind::kExtent,
                    page.entries + index * page.entry_stride, key) < 0) {
    ++index;
  }
  if (index != 0 &&
      (index == page.entry_count ||
       CompareKey(OofsV2TreeKind::kExtent,
                  page.entries + index * page.entry_stride, key) > 0)) {
    --index;
  }

  uint64_t logical_position = offset;
  uint64_t pages_seen = 0;
  uint8_t data_block[kOofsV2FilesystemBlockBytes]{};
  while (remaining != 0) {
    if (index >= page.entry_count) {
      if (page.right_sibling == 0 || ++pages_seen > volume_block_count_)
        return OofsReadOnlyStatus::kMalformed;
      leaf_block = page.right_sibling;
      status = ReadPage(leaf_block, OofsV2TreeKind::kExtent, &page);
      if (status != OofsReadOnlyStatus::kOk) return status;
      index = 0;
      continue;
    }
    uint8_t record[kOofsV2ExtentKeyBytes + kOofsV2ExtentValueBytes]{};
    const uint8_t* item = page.entries + index * page.entry_stride;
    for (uint32_t byte = 0; byte < sizeof(record); ++byte)
      record[byte] = item[byte];
    ++index;
    OofsV2ExtentView extent{};
    status = MapDiskStatus(DecodeOofsV2ExtentRecord(
        record, record + kOofsV2ExtentKeyBytes, volume_block_count_, &extent));
    if (status != OofsReadOnlyStatus::kOk) return status;
    if (extent.object_id != stream_id) return OofsReadOnlyStatus::kMalformed;
    if (extent.logical_offset > logical_position ||
        extent.logical_offset > UINT64_MAX - extent.logical_bytes ||
        logical_position >= extent.logical_offset + extent.logical_bytes) {
      return OofsReadOnlyStatus::kMalformed;
    }
    uint64_t within_extent = logical_position - extent.logical_offset;
    uint64_t extent_remaining = extent.logical_bytes - within_extent;
    while (extent_remaining != 0 && remaining != 0) {
      const uint64_t block_index =
          within_extent / kOofsV2FilesystemBlockBytes;
      const uint32_t block_offset = static_cast<uint32_t>(
          within_extent % kOofsV2FilesystemBlockBytes);
      const uint64_t physical_block = extent.physical_start_block + block_index;
      for (uint32_t journal_index = 0; journal_index < journal_.image_count;
           ++journal_index) {
        if (journal_.committed && journal_.home_blocks[journal_index] ==
                                      physical_block) {
          return OofsReadOnlyStatus::kMalformed;
        }
      }
      status = ReadDeviceBlock(physical_block, false, data_block);
      if (status != OofsReadOnlyStatus::kOk) return status;
      uint64_t chunk = kOofsV2FilesystemBlockBytes - block_offset;
      if (chunk > extent_remaining) chunk = extent_remaining;
      if (chunk > remaining) chunk = remaining;
      for (uint64_t byte = 0; byte < chunk; ++byte)
        output[*bytes_read + byte] = data_block[block_offset + byte];
      *bytes_read += static_cast<uint32_t>(chunk);
      logical_position += chunk;
      within_extent += chunk;
      extent_remaining -= chunk;
      remaining -= chunk;
    }
  }
  return OofsReadOnlyStatus::kOk;
}

}  // namespace ooos::module
