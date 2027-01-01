#include "ooos/oofs_disk_format.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool IsZero(const uint8_t* bytes, uint32_t length) {
  for (uint32_t index = 0; index < length; ++index)
    if (bytes[index] != 0) return false;
  return true;
}

bool ValidComponent(const uint8_t* name, uint32_t length) {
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

bool ValidBlockPointer(uint64_t block, uint64_t volume_block_count) {
  return block >= kOofsV2FirstTreePageBlock &&
         block < volume_block_count;
}

bool TreeShape(OofsV2TreeKind kind, uint16_t* key_bytes,
               uint16_t* value_bytes) {
  if (key_bytes == nullptr || value_bytes == nullptr) return false;
  switch (kind) {
    case OofsV2TreeKind::kObject:
      *key_bytes = 8;
      *value_bytes = kOofsV2ObjectValueBytes;
      return true;
    case OofsV2TreeKind::kDirectory:
      *key_bytes = kOofsV2DirectoryKeyBytes;
      *value_bytes = kOofsV2DirectoryValueBytes;
      return true;
    case OofsV2TreeKind::kExtent:
      *key_bytes = kOofsV2ExtentKeyBytes;
      *value_bytes = kOofsV2ExtentValueBytes;
      return true;
    case OofsV2TreeKind::kBitmap:
      *key_bytes = kOofsV2BitmapKeyBytes;
      *value_bytes = kOofsV2BitmapValueBytes;
      return true;
    case OofsV2TreeKind::kField:
      return false;
    case OofsV2TreeKind::kReceipt:
      *key_bytes = kOofsV2ReceiptKeyBytes;
      *value_bytes = kOofsV2ReceiptValueBytes;
      return true;
  }
  return false;
}

int CompareKeys(OofsV2TreeKind kind, const uint8_t* left,
                const uint8_t* right) {
  if (kind == OofsV2TreeKind::kReceipt) {
    for (uint32_t index = 0; index < kOofsV2ReceiptKeyBytes; ++index) {
      if (left[index] != right[index])
        return left[index] < right[index] ? -1 : 1;
    }
    return 0;
  }
  if (kind == OofsV2TreeKind::kObject ||
      kind == OofsV2TreeKind::kBitmap) {
    const uint64_t left_id = ooos::wire::Read64(left);
    const uint64_t right_id = ooos::wire::Read64(right);
    return left_id < right_id ? -1 : left_id > right_id ? 1 : 0;
  }
  if (kind == OofsV2TreeKind::kExtent) {
    const uint64_t left_object = ooos::wire::Read64(left);
    const uint64_t right_object = ooos::wire::Read64(right);
    if (left_object != right_object)
      return left_object < right_object ? -1 : 1;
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
  const uint32_t common = left_length < right_length ? left_length : right_length;
  for (uint32_t index = 0; index < common; ++index) {
    if (left[9 + index] != right[9 + index])
      return left[9 + index] < right[9 + index] ? -1 : 1;
  }
  return left_length < right_length ? -1 : left_length > right_length ? 1 : 0;
}

bool ValidKey(OofsV2TreeKind kind, const uint8_t* key) {
  if (kind == OofsV2TreeKind::kObject)
    return ooos::wire::Read64(key) != 0;
  if (kind == OofsV2TreeKind::kExtent)
    return ooos::wire::Read64(key) != 0;
  if (kind == OofsV2TreeKind::kBitmap) return true;
  if (kind == OofsV2TreeKind::kReceipt) return true;
  OofsV2DirectoryKeyView decoded{};
  return DecodeOofsV2DirectoryKey(key, &decoded) == OofsDiskStatus::kOk;
}

}  // namespace

OofsDiskStatus DecodeOofsV2Superblock(
    const uint8_t* block, OofsV2SuperblockView* superblock) {
  if (block == nullptr || superblock == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  const uint8_t magic[8] = {'O', 'O', 'F', 'S', 'v', '2', 0, 0};
  for (uint32_t index = 0; index < sizeof(magic); ++index)
    if (block[index] != magic[index]) return OofsDiskStatus::kMalformed;
  if (ooos::wire::Read32(block + 8) != kOofsV2FormatVersion ||
      ooos::wire::Read32(block + 12) != kOofsV2FilesystemBlockBytes ||
      ooos::wire::Read64(block + 16) <= kOofsV2FirstTreePageBlock ||
      ooos::wire::Read64(block + 40) != 1 ||
      ooos::wire::Read64(block + 48) != 0 ||
      ooos::wire::Read64(block + 56) != kOofsV2RootCatalogBlock ||
      ooos::wire::Read64(block + 64) != 1 ||
      !IsZero(block + 72, kOofsV2FilesystemBlockBytes - 72)) {
    return OofsDiskStatus::kMalformed;
  }
  superblock->volume_block_count = ooos::wire::Read64(block + 16);
  for (uint32_t index = 0; index < 16; ++index)
    superblock->volume_id[index] = block[24 + index];
  superblock->format_generation = ooos::wire::Read64(block + 40);
  superblock->feature_bits = ooos::wire::Read64(block + 48);
  return OofsDiskStatus::kOk;
}

OofsDiskStatus ValidateOofsV2SuperblockPair(
    const uint8_t* first, const uint8_t* second,
    OofsV2SuperblockView* superblock) {
  if (first == nullptr || second == nullptr || superblock == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  OofsV2SuperblockView first_view{};
  OofsV2SuperblockView second_view{};
  OofsDiskStatus status = DecodeOofsV2Superblock(first, &first_view);
  if (status != OofsDiskStatus::kOk) return status;
  status = DecodeOofsV2Superblock(second, &second_view);
  if (status != OofsDiskStatus::kOk) return status;
  if (first_view.volume_block_count != second_view.volume_block_count ||
      first_view.format_generation != second_view.format_generation ||
      first_view.feature_bits != second_view.feature_bits) {
    return OofsDiskStatus::kMalformed;
  }
  for (uint32_t index = 0; index < 16; ++index) {
    if (first_view.volume_id[index] != second_view.volume_id[index])
      return OofsDiskStatus::kMalformed;
  }
  *superblock = first_view;
  return OofsDiskStatus::kOk;
}

OofsDiskStatus DecodeOofsV2RootCatalog(
    const uint8_t* block, uint64_t volume_block_count,
    OofsV2RootCatalogView* catalog) {
  if (block == nullptr || catalog == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  if (volume_block_count <= kOofsV2FirstTreePageBlock ||
      block[0] != 'O' || block[1] != 'O' || block[2] != 'R' ||
      block[3] != 'C' ||
      ooos::wire::Read16(block + 4) != kOofsV2FormatVersion ||
      ooos::wire::Read16(block + 6) != kOofsV2RootCatalogHeaderBytes ||
      ooos::wire::Read64(block + 8) == 0 ||
      !IsZero(block + kOofsV2RootCatalogHeaderBytes,
              kOofsV2FilesystemBlockBytes - kOofsV2RootCatalogHeaderBytes)) {
    return OofsDiskStatus::kMalformed;
  }
  OofsV2RootCatalogView decoded{};
  decoded.generation = ooos::wire::Read64(block + 8);
  decoded.object_root = ooos::wire::Read64(block + 16);
  decoded.directory_root = ooos::wire::Read64(block + 24);
  decoded.extent_root = ooos::wire::Read64(block + 32);
  decoded.field_root = ooos::wire::Read64(block + 40);
  decoded.allocation_bitmap_root = ooos::wire::Read64(block + 48);
  decoded.receipt_root = ooos::wire::Read64(block + 56);
  if (!ValidBlockPointer(decoded.object_root, volume_block_count) ||
      !ValidBlockPointer(decoded.directory_root, volume_block_count)) {
    return OofsDiskStatus::kOutOfRange;
  }
  const uint64_t optional_roots[] = {
      decoded.extent_root, decoded.field_root,
      decoded.allocation_bitmap_root, decoded.receipt_root};
  for (uint32_t index = 0; index < 4; ++index) {
    if (optional_roots[index] != 0 &&
        !ValidBlockPointer(optional_roots[index], volume_block_count)) {
      return OofsDiskStatus::kOutOfRange;
    }
  }
  if (decoded.field_root != 0)
    return OofsDiskStatus::kUnsupported;
  *catalog = decoded;
  return OofsDiskStatus::kOk;
}

OofsDiskStatus DecodeOofsV2Journal(
    const uint8_t* header_block, const uint8_t* marker_block,
    uint64_t volume_block_count, OofsV2JournalView* journal) {
  if (header_block == nullptr || marker_block == nullptr || journal == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  *journal = OofsV2JournalView{};
  if (IsZero(marker_block, kOofsV2FilesystemBlockBytes))
    return OofsDiskStatus::kOk;
  if (marker_block[0] != 'O' || marker_block[1] != 'O' ||
      marker_block[2] != 'O' || marker_block[3] != 'C' ||
      ooos::wire::Read16(marker_block + 4) != kOofsV2FormatVersion ||
      !IsZero(marker_block + 6, 2) ||
      !IsZero(marker_block + 16,
              kOofsV2FilesystemBlockBytes - 16)) {
    return OofsDiskStatus::kMalformed;
  }
  const uint64_t marker_sequence = ooos::wire::Read64(marker_block + 8);
  if (marker_sequence == 0 || header_block[0] != 'O' ||
      header_block[1] != 'O' || header_block[2] != 'J' ||
      header_block[3] != 'H' ||
      ooos::wire::Read16(header_block + 4) != kOofsV2FormatVersion) {
    return OofsDiskStatus::kMalformed;
  }
  const uint16_t image_count = ooos::wire::Read16(header_block + 6);
  const uint64_t header_sequence = ooos::wire::Read64(header_block + 8);
  if (image_count == 0 || image_count > kOofsV2JournalMaximumImages ||
      header_sequence != marker_sequence ||
      !IsZero(header_block + 16 + image_count * 8,
              kOofsV2FilesystemBlockBytes - 16 - image_count * 8)) {
    return OofsDiskStatus::kMalformed;
  }
  for (uint32_t index = 0; index < image_count; ++index) {
    const uint64_t home_block =
        ooos::wire::Read64(header_block + 16 + index * 8);
    if (home_block < kOofsV2RootCatalogBlock ||
        home_block >= volume_block_count) {
      return OofsDiskStatus::kOutOfRange;
    }
    for (uint32_t prior = 0; prior < index; ++prior) {
      if (journal->home_blocks[prior] == home_block)
        return OofsDiskStatus::kMalformed;
    }
    journal->home_blocks[index] = home_block;
  }
  journal->committed = true;
  journal->sequence = marker_sequence;
  journal->image_count = image_count;
  return OofsDiskStatus::kOk;
}

OofsDiskStatus FindOofsV2JournalImage(
    const OofsV2JournalView& journal, uint64_t home_block,
    uint64_t* journal_image_block) {
  if (!journal.committed || journal.sequence == 0 || journal.image_count == 0 ||
      journal.image_count > kOofsV2JournalMaximumImages ||
      journal_image_block == nullptr) {
    return OofsDiskStatus::kInvalidArgument;
  }
  for (uint32_t index = 0; index < journal.image_count; ++index) {
    if (journal.home_blocks[index] == home_block) {
      *journal_image_block = 3 + index;
      return OofsDiskStatus::kOk;
    }
  }
  return OofsDiskStatus::kNotFound;
}

OofsDiskStatus DecodeOofsV2BtreePage(
    const uint8_t* block, uint64_t page_block, uint64_t volume_block_count,
    uint64_t catalog_generation, OofsV2TreeKind expected_kind,
    OofsV2BtreePageView* page) {
  if (block == nullptr || page == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  if (block[0] != 'O' || block[1] != 'O' || block[2] != 'B' ||
      block[3] != 'T' ||
      ooos::wire::Read16(block + 4) != kOofsV2FormatVersion ||
      block[6] != static_cast<uint8_t>(expected_kind) ||
      !IsZero(block + 14, 2)) {
    return OofsDiskStatus::kMalformed;
  }
  uint16_t expected_key_bytes = 0;
  uint16_t expected_value_bytes = 0;
  if (!TreeShape(expected_kind, &expected_key_bytes, &expected_value_bytes))
    return OofsDiskStatus::kUnsupported;
  const uint8_t level = block[7];
  const uint16_t count = ooos::wire::Read16(block + 8);
  const uint16_t key_bytes = ooos::wire::Read16(block + 10);
  const uint16_t value_bytes = ooos::wire::Read16(block + 12);
  const uint64_t generation = ooos::wire::Read64(block + 16);
  const uint64_t right_sibling = ooos::wire::Read64(block + 24);
  const uint64_t first_child = ooos::wire::Read64(block + 32);
  const uint32_t per_entry_value_bytes = level == 0 ? value_bytes : 8;
  if (!ValidBlockPointer(page_block, volume_block_count) || level > 63 ||
      key_bytes != expected_key_bytes || generation == 0 ||
      generation > catalog_generation) {
    return OofsDiskStatus::kMalformed;
  }
  if (level == 0) {
    if (value_bytes != expected_value_bytes || first_child != 0 ||
        (count == 0 && right_sibling != 0) ||
        (right_sibling != 0 &&
         (!ValidBlockPointer(right_sibling, volume_block_count) ||
          right_sibling == page_block))) {
      return OofsDiskStatus::kMalformed;
    }
  } else if (value_bytes != 0 || right_sibling != 0 ||
             !ValidBlockPointer(first_child, volume_block_count)) {
    return OofsDiskStatus::kMalformed;
  }
  const uint32_t entry_stride = key_bytes + per_entry_value_bytes;
  if (entry_stride == 0 || count >
          (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) /
              entry_stride) {
    return OofsDiskStatus::kMalformed;
  }
  const uint32_t entries_bytes = static_cast<uint32_t>(count) * entry_stride;
  if (!IsZero(block + kOofsV2BtreePageHeaderBytes + entries_bytes,
              kOofsV2FilesystemBlockBytes -
                  kOofsV2BtreePageHeaderBytes - entries_bytes)) {
    return OofsDiskStatus::kMalformed;
  }
  const uint8_t* entries = block + kOofsV2BtreePageHeaderBytes;
  for (uint32_t index = 0; index < count; ++index) {
    const uint8_t* item = entries + index * entry_stride;
    if (!ValidKey(expected_kind, item) ||
        (index != 0 &&
         CompareKeys(expected_kind, item - entry_stride, item) >= 0)) {
      return OofsDiskStatus::kMalformed;
    }
    if (level == 0 && expected_kind == OofsV2TreeKind::kObject) {
      OofsV2ObjectView object{};
      if (DecodeOofsV2ObjectValue(ooos::wire::Read64(item),
                                  item + key_bytes, &object) !=
          OofsDiskStatus::kOk) {
        return OofsDiskStatus::kMalformed;
      }
    } else if (level == 0 &&
               expected_kind == OofsV2TreeKind::kDirectory) {
      if (ooos::wire::Read64(item + key_bytes) == 0)
        return OofsDiskStatus::kMalformed;
    } else if (level == 0 && expected_kind == OofsV2TreeKind::kExtent) {
      OofsV2ExtentView extent{};
      if (DecodeOofsV2ExtentRecord(item, item + key_bytes,
                                   volume_block_count, &extent) !=
          OofsDiskStatus::kOk) {
        return OofsDiskStatus::kMalformed;
      }
    } else if (level == 0 && expected_kind == OofsV2TreeKind::kBitmap) {
      const uint64_t bitmap_block = ooos::wire::Read64(item + key_bytes);
      if (!ValidBlockPointer(bitmap_block, volume_block_count) ||
          bitmap_block == page_block) {
        return OofsDiskStatus::kOutOfRange;
      }
    } else if (level == 0 && expected_kind == OofsV2TreeKind::kReceipt) {
      const uint8_t* value = item + key_bytes;
      const uint8_t outcome = value[kOofsV2ReceiptFingerprintBytes];
      const uint64_t sequence =
          ooos::wire::Read64(value + kOofsV2ReceiptFingerprintBytes + 1);
      if ((outcome != 1 && outcome != 2) || sequence == 0)
        return OofsDiskStatus::kMalformed;
    }
    if (level != 0) {
      const uint64_t child = ooos::wire::Read64(item + key_bytes);
      if (!ValidBlockPointer(child, volume_block_count) ||
          child == page_block || child == first_child) {
        return OofsDiskStatus::kOutOfRange;
      }
      for (uint32_t prior = 0; prior < index; ++prior) {
        if (ooos::wire::Read64(entries + prior * entry_stride + key_bytes) ==
            child) {
          return OofsDiskStatus::kMalformed;
        }
      }
    }
  }
  page->kind = expected_kind;
  page->level = level;
  page->entry_count = count;
  page->key_bytes = key_bytes;
  page->value_bytes = value_bytes;
  page->generation = generation;
  page->right_sibling = right_sibling;
  page->first_child = first_child;
  page->entries = entries;
  page->entry_stride = entry_stride;
  return OofsDiskStatus::kOk;
}

OofsDiskStatus DecodeOofsV2ObjectValue(
    uint64_t object_id, const uint8_t* value, OofsV2ObjectView* object) {
  if (value == nullptr || object == nullptr || object_id == 0)
    return OofsDiskStatus::kInvalidArgument;
  const uint8_t kind = value[0];
  const uint64_t revision = ooos::wire::Read64(value + 8);
  const uint64_t parent_id = ooos::wire::Read64(value + 16);
  const uint64_t logical_size = ooos::wire::Read64(value + 24);
  const uint64_t metadata_size = ooos::wire::Read64(value + 32);
  const uint8_t inline_metadata_length = value[40];
  const bool metadata_is_inline = metadata_size <=
                                  kOofsV2ObjectInlineMetadataBytes;
  if ((kind != 1 && kind != 2) || value[1] != 0 ||
      !IsZero(value + 2, 6) || revision == 0 ||
      object_id >= (1ull << 63) || metadata_size > UINT32_MAX + 5ull ||
      (metadata_is_inline && inline_metadata_length != metadata_size) ||
      (!metadata_is_inline && inline_metadata_length != 0) ||
      !IsZero(value + 41 + inline_metadata_length,
              kOofsV2ObjectInlineMetadataBytes - inline_metadata_length) ||
      !IsZero(value + 73, 7) ||
      (kind == 1 && logical_size != 0) ||
      (object_id == 1 && (kind != 1 || parent_id != 0 || logical_size != 0)) ||
      (object_id != 1 && parent_id == 0)) {
    return OofsDiskStatus::kMalformed;
  }
  object->kind = kind;
  object->revision = revision;
  object->parent_id = parent_id;
  object->logical_size = logical_size;
  object->metadata_size = metadata_size;
  object->inline_metadata_length = inline_metadata_length;
  object->inline_metadata = value + 41;
  return OofsDiskStatus::kOk;
}

OofsDiskStatus DecodeOofsV2DirectoryKey(
    const uint8_t* key, OofsV2DirectoryKeyView* directory_key) {
  if (key == nullptr || directory_key == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  const uint8_t name_length = key[8];
  if (ooos::wire::Read64(key) == 0 || !ValidComponent(key + 9, name_length) ||
      !IsZero(key + 9 + name_length, 31 - name_length)) {
    return OofsDiskStatus::kMalformed;
  }
  directory_key->parent_id = ooos::wire::Read64(key);
  directory_key->name = key + 9;
  directory_key->name_length = name_length;
  return OofsDiskStatus::kOk;
}

OofsDiskStatus DecodeOofsV2ExtentValue(
    const uint8_t* value, uint64_t volume_block_count,
    OofsV2ExtentView* extent) {
  if (value == nullptr || extent == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  const uint64_t physical_start = ooos::wire::Read64(value);
  const uint32_t block_count = ooos::wire::Read32(value + 8);
  const uint32_t valid_bytes = ooos::wire::Read32(value + 12);
  if (block_count == 0 || valid_bytes == 0 || valid_bytes > 4096 ||
      physical_start < kOofsV2FirstTreePageBlock ||
      physical_start >= volume_block_count ||
      block_count > volume_block_count - physical_start) {
    return OofsDiskStatus::kOutOfRange;
  }
  extent->physical_start_block = physical_start;
  extent->block_count = block_count;
  extent->valid_bytes_in_final_block = valid_bytes;
  return OofsDiskStatus::kOk;
}

OofsDiskStatus DecodeOofsV2ExtentRecord(
    const uint8_t* key, const uint8_t* value, uint64_t volume_block_count,
    OofsV2ExtentView* extent) {
  if (key == nullptr || value == nullptr || extent == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  const uint64_t object_id = ooos::wire::Read64(key);
  const uint64_t logical_offset = ooos::wire::Read64(key + 8);
  if (object_id == 0) return OofsDiskStatus::kMalformed;
  OofsV2ExtentView decoded{};
  const OofsDiskStatus status =
      DecodeOofsV2ExtentValue(value, volume_block_count, &decoded);
  if (status != OofsDiskStatus::kOk) return status;
  decoded.object_id = object_id;
  decoded.logical_offset = logical_offset;
  decoded.logical_bytes =
      static_cast<uint64_t>(decoded.block_count - 1) *
          kOofsV2FilesystemBlockBytes +
      decoded.valid_bytes_in_final_block;
  if (logical_offset > UINT64_MAX - decoded.logical_bytes)
    return OofsDiskStatus::kOutOfRange;
  *extent = decoded;
  return OofsDiskStatus::kOk;
}

OofsDiskStatus DecodeOofsV2BitmapBlock(const uint8_t* block,
                                       uint64_t expected_group_index,
                                       OofsV2BitmapView* bitmap) {
  if (block == nullptr || bitmap == nullptr)
    return OofsDiskStatus::kInvalidArgument;
  if (block[0] != 'O' || block[1] != 'O' || block[2] != 'B' ||
      block[3] != 'M' ||
      ooos::wire::Read16(block + 4) != kOofsV2FormatVersion ||
      ooos::wire::Read16(block + 6) != kOofsV2BitmapHeaderBytes ||
      ooos::wire::Read64(block + 8) != expected_group_index) {
    return OofsDiskStatus::kMalformed;
  }
  bitmap->group_index = expected_group_index;
  bitmap->bits = block + kOofsV2BitmapHeaderBytes;
  return OofsDiskStatus::kOk;
}

}  // namespace ooos::module
