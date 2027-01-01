#include <array>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "ooos/oofs_disk_format.h"
#include "ooos/serialization.h"
#include "ooos/wire.h"

namespace {

constexpr uint32_t kBlockBytes = ooos::module::kOofsV2FilesystemBlockBytes;
using Block = std::array<uint8_t, kBlockBytes>;

void Write16(uint8_t* output, uint16_t value) {
  ooos::wire::Write16(output, value);
}

void Write32(uint8_t* output, uint32_t value) {
  ooos::wire::Write32(output, value);
}

void Write64(uint8_t* output, uint64_t value) {
  ooos::wire::Write64(output, value);
}

int HexDigit(char value) {
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'a' && value <= 'f') return value - 'a' + 10;
  if (value >= 'A' && value <= 'F') return value - 'A' + 10;
  return -1;
}

bool ParseUuid(const std::string& text, uint8_t* output) {
  if (text.size() != 32 || output == nullptr) return false;
  bool any_nonzero = false;
  for (uint32_t index = 0; index < 16; ++index) {
    const int high = HexDigit(text[index * 2]);
    const int low = HexDigit(text[index * 2 + 1]);
    if (high < 0 || low < 0) return false;
    output[index] = static_cast<uint8_t>((high << 4) | low);
    any_nonzero = any_nonzero || output[index] != 0;
  }
  return any_nonzero;
}

bool ParseBlockCount(const std::string& text, uint64_t* count) {
  if (text.empty() || count == nullptr) return false;
  uint64_t value = 0;
  for (char digit : text) {
    if (digit < '0' || digit > '9') return false;
    const uint32_t numeric = static_cast<uint32_t>(digit - '0');
    if (value > (std::numeric_limits<uint64_t>::max() - numeric) / 10)
      return false;
    value = value * 10 + numeric;
  }
  if (value < ooos::module::kOofsV2MinimumBlockCount ||
      value > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) /
                  kBlockBytes) {
    return false;
  }
  *count = value;
  return true;
}

bool ParseBlockOffset(const std::string& text, uint64_t* offset) {
  if (text.empty() || offset == nullptr) return false;
  uint64_t value = 0;
  for (char digit : text) {
    if (digit < '0' || digit > '9') return false;
    const uint32_t numeric = static_cast<uint32_t>(digit - '0');
    if (value > (std::numeric_limits<uint64_t>::max() - numeric) / 10)
      return false;
    value = value * 10 + numeric;
  }
  *offset = value;
  return true;
}

bool WriteBlock(std::fstream& output, uint64_t index, const Block& block) {
  if (index > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) /
                  kBlockBytes) {
    return false;
  }
  output.seekp(static_cast<std::streamoff>(index * kBlockBytes));
  output.write(reinterpret_cast<const char*>(block.data()), block.size());
  return output.good();
}

bool ReadBlock(std::ifstream& input, uint64_t index, Block* block) {
  if (block == nullptr ||
      index > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) /
                  kBlockBytes) {
    return false;
  }
  input.seekg(static_cast<std::streamoff>(index * kBlockBytes));
  input.read(reinterpret_cast<char*>(block->data()), block->size());
  return input.gcount() == static_cast<std::streamsize>(block->size());
}

bool ReadVolumeBlock(std::ifstream& input,
                     const ooos::module::OofsV2JournalView& journal,
                     uint64_t home_block, Block* block) {
  if (journal.committed) {
    uint64_t image_block = 0;
    const ooos::module::OofsDiskStatus status =
        ooos::module::FindOofsV2JournalImage(journal, home_block,
                                             &image_block);
    if (status == ooos::module::OofsDiskStatus::kOk)
      return ReadBlock(input, image_block, block);
    if (status != ooos::module::OofsDiskStatus::kNotFound) return false;
  }
  return ReadBlock(input, home_block, block);
}

int CompareKey(ooos::module::OofsV2TreeKind kind, const uint8_t* left,
               const uint8_t* right) {
  if (kind == ooos::module::OofsV2TreeKind::kReceipt) {
    for (uint32_t index = 0; index < ooos::module::kOofsV2ReceiptKeyBytes;
         ++index) {
      if (left[index] != right[index])
        return left[index] < right[index] ? -1 : 1;
    }
    return 0;
  }
  if (kind == ooos::module::OofsV2TreeKind::kObject ||
      kind == ooos::module::OofsV2TreeKind::kBitmap) {
    const uint64_t left_id = ooos::wire::Read64(left);
    const uint64_t right_id = ooos::wire::Read64(right);
    return left_id < right_id ? -1 : left_id > right_id ? 1 : 0;
  }
  if (kind == ooos::module::OofsV2TreeKind::kExtent) {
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
  const uint32_t common = left_length < right_length ? left_length : right_length;
  for (uint32_t index = 0; index < common; ++index) {
    if (left[9 + index] != right[9 + index])
      return left[9 + index] < right[9 + index] ? -1 : 1;
  }
  return left_length < right_length ? -1 : left_length > right_length ? 1 : 0;
}

struct ObjectRecord {
  uint8_t kind;
  uint64_t parent_id;
  uint64_t logical_size;
  uint64_t metadata_size;
  uint8_t inline_metadata_length;
  std::array<uint8_t,
             ooos::module::kOofsV2ObjectInlineMetadataBytes> inline_metadata;
};

struct DirectoryRecord {
  uint64_t parent_id;
  uint64_t object_id;
  std::string name;
};

struct ExtentRecord {
  ooos::module::OofsV2ExtentView extent;
};

void* AllocateValue(void*, uint64_t size, uint64_t) {
  return std::malloc(static_cast<size_t>(size));
}

void ReleaseValue(void*, void* memory, uint64_t, uint64_t) {
  std::free(memory);
}

bool ValidateObjectMetadata(
    std::ifstream* input, const ooos::module::OofsV2JournalView& journal,
    uint64_t object_id, const ObjectRecord& object,
    const std::vector<ExtentRecord>& extents) {
  if (object.metadata_size == 0) return true;
  if (object.metadata_size > std::numeric_limits<uint32_t>::max() +
                                 static_cast<uint64_t>(
                                     ooos::kValueHeaderBytes)) {
    return false;
  }
  std::vector<uint8_t> encoded(static_cast<size_t>(object.metadata_size));
  if (object.metadata_size <=
      ooos::module::kOofsV2ObjectInlineMetadataBytes) {
    if (object.inline_metadata_length != object.metadata_size) return false;
    std::copy_n(object.inline_metadata.begin(), object.inline_metadata_length,
                encoded.begin());
  } else {
    const uint64_t stream_id = object_id | (1ull << 63);
    uint64_t copied = 0;
    for (const ExtentRecord& record : extents) {
      const auto& extent = record.extent;
      if (extent.object_id != stream_id) continue;
      uint64_t remaining = extent.logical_bytes;
      uint64_t block_index = 0;
      while (remaining != 0) {
        Block block{};
        if (!ReadVolumeBlock(*input, journal,
                             extent.physical_start_block + block_index,
                             &block)) {
          return false;
        }
        const uint32_t bytes = static_cast<uint32_t>(
            std::min<uint64_t>(remaining, kBlockBytes));
        const uint64_t output_offset =
            extent.logical_offset + extent.logical_bytes - remaining;
        if (output_offset + bytes > encoded.size()) return false;
        std::copy_n(block.begin(), bytes,
                    encoded.begin() + static_cast<size_t>(output_offset));
        remaining -= bytes;
        copied += bytes;
        ++block_index;
      }
    }
    if (copied != object.metadata_size) return false;
  }
  const ooos::ValueAllocator allocator{nullptr, AllocateValue, ReleaseValue};
  ooos::ValueDocument document{};
  const auto status = ooos::DeserializeValue(encoded.data(), encoded.size(),
                                              allocator, &document);
  if (status != ooos::SerializationStatus::kOk) return false;
  const bool valid_map = document.root.type == ooos::ValueType::kMap;
  ooos::ReleaseValueDocument(allocator, &document);
  return valid_map;
}

struct LeafLink {
  uint64_t block;
  uint64_t right_sibling;
};

struct TreeWalkState {
  std::ifstream* input;
  const ooos::module::OofsV2JournalView* journal;
  uint64_t volume_block_count;
  uint64_t catalog_generation;
  ooos::module::OofsV2TreeKind kind;
  std::set<uint64_t>* metadata_blocks;
  std::vector<LeafLink> leaves;
  std::map<uint64_t, ObjectRecord>* objects;
  std::vector<DirectoryRecord>* directories;
  std::vector<ExtentRecord>* extents;
  std::map<uint64_t, uint64_t>* bitmap_blocks;
};

struct PageSummary {
  bool has_keys = false;
  uint8_t level = 0;
  uint16_t key_bytes = 0;
  std::array<uint8_t, ooos::module::kOofsV2DirectoryKeyBytes> minimum{};
  std::array<uint8_t, ooos::module::kOofsV2DirectoryKeyBytes> maximum{};
};

bool WalkPage(TreeWalkState* state, uint64_t page_block, uint32_t depth,
              bool is_root, PageSummary* summary) {
  if (state == nullptr || state->input == nullptr || state->journal == nullptr ||
      state->metadata_blocks == nullptr || summary == nullptr || depth > 63 ||
      !state->metadata_blocks->insert(page_block).second) {
    return false;
  }
  Block block{};
  if (!ReadVolumeBlock(*state->input, *state->journal, page_block, &block))
    return false;
  ooos::module::OofsV2BtreePageView page{};
  if (ooos::module::DecodeOofsV2BtreePage(
          block.data(), page_block, state->volume_block_count,
          state->catalog_generation, state->kind, &page) !=
          ooos::module::OofsDiskStatus::kOk) {
    return false;
  }
  summary->level = page.level;
  summary->key_bytes = page.key_bytes;
  if (page.level == 0) {
    if (page.entry_count == 0 && !is_root) return false;
    state->leaves.push_back(LeafLink{page_block, page.right_sibling});
    for (uint32_t index = 0; index < page.entry_count; ++index) {
      const uint8_t* entry = page.entries + index * page.entry_stride;
      if (index == 0) {
        for (uint32_t byte = 0; byte < page.key_bytes; ++byte)
          summary->minimum[byte] = entry[byte];
      }
      for (uint32_t byte = 0; byte < page.key_bytes; ++byte)
        summary->maximum[byte] = entry[byte];
      summary->has_keys = true;
      if (state->kind == ooos::module::OofsV2TreeKind::kObject) {
        ooos::module::OofsV2ObjectView object{};
        const uint64_t object_id = ooos::wire::Read64(entry);
        if (ooos::module::DecodeOofsV2ObjectValue(
                object_id, entry + page.key_bytes, &object) !=
            ooos::module::OofsDiskStatus::kOk) {
          return false;
        }
        ObjectRecord record{object.kind, object.parent_id,
                            object.logical_size, object.metadata_size,
                            object.inline_metadata_length, {}};
        std::copy_n(object.inline_metadata,
                    object.inline_metadata_length,
                    record.inline_metadata.begin());
        if (!state->objects->emplace(object_id, record).second) return false;
      } else if (state->kind ==
                 ooos::module::OofsV2TreeKind::kDirectory) {
        ooos::module::OofsV2DirectoryKeyView key{};
        if (ooos::module::DecodeOofsV2DirectoryKey(entry, &key) !=
            ooos::module::OofsDiskStatus::kOk) {
          return false;
        }
        std::string name(reinterpret_cast<const char*>(key.name),
                         key.name_length);
        state->directories->push_back(DirectoryRecord{
            key.parent_id, ooos::wire::Read64(entry + page.key_bytes),
            std::move(name)});
      } else if (state->kind == ooos::module::OofsV2TreeKind::kExtent) {
        ooos::module::OofsV2ExtentView extent{};
        if (ooos::module::DecodeOofsV2ExtentRecord(
                entry, entry + page.key_bytes, state->volume_block_count,
                &extent) != ooos::module::OofsDiskStatus::kOk) {
          return false;
        }
        state->extents->push_back(ExtentRecord{extent});
      } else if (state->kind ==
                 ooos::module::OofsV2TreeKind::kBitmap) {
        const uint64_t group = ooos::wire::Read64(entry);
        const uint64_t bitmap_block =
            ooos::wire::Read64(entry + page.key_bytes);
        const uint64_t group_count =
            state->volume_block_count /
                ooos::module::kOofsV2BitmapGroupBlocks +
            (state->volume_block_count %
                     ooos::module::kOofsV2BitmapGroupBlocks !=
                 0);
        if (state->bitmap_blocks == nullptr || group >= group_count ||
            !state->bitmap_blocks->emplace(group, bitmap_block).second) {
          return false;
        }
      }
    }
    return true;
  }

  for (uint32_t child_index = 0; child_index <= page.entry_count;
       ++child_index) {
    const uint8_t* separator = nullptr;
    uint64_t child_block = page.first_child;
    if (child_index != 0) {
      const uint8_t* internal_entry =
          page.entries + (child_index - 1) * page.entry_stride;
      separator = internal_entry;
      child_block = ooos::wire::Read64(internal_entry + page.key_bytes);
    }
    PageSummary child{};
    if (!WalkPage(state, child_block, depth + 1, false, &child) ||
        child.level + 1 != page.level || !child.has_keys) {
      return false;
    }
    if (child_index == 0) {
      summary->minimum = child.minimum;
      summary->has_keys = true;
    } else if (CompareKey(state->kind, separator, child.minimum.data()) != 0 ||
               CompareKey(state->kind, summary->maximum.data(),
                          child.minimum.data()) >= 0) {
      return false;
    }
    summary->maximum = child.maximum;
    summary->level = page.level;
    summary->key_bytes = page.key_bytes;
  }
  return summary->has_keys;
}

bool WalkTree(TreeWalkState* state, uint64_t root) {
  if (state == nullptr || root == 0) return true;
  PageSummary summary{};
  if (!WalkPage(state, root, 0, true, &summary)) return false;
  for (uint32_t index = 0; index < state->leaves.size(); ++index) {
    const uint64_t expected = index + 1 < state->leaves.size()
                                  ? state->leaves[index + 1].block
                                  : 0;
    if (state->leaves[index].right_sibling != expected) return false;
  }
  return true;
}

void BuildSuperblock(uint64_t block_count, const uint8_t* uuid, Block* block) {
  const uint8_t magic[8] = {'O', 'O', 'F', 'S', 'v', '2', 0, 0};
  for (uint32_t index = 0; index < sizeof(magic); ++index)
    (*block)[index] = magic[index];
  Write32(block->data() + 8, ooos::module::kOofsV2FormatVersion);
  Write32(block->data() + 12, kBlockBytes);
  Write64(block->data() + 16, block_count);
  for (uint32_t index = 0; index < 16; ++index)
    (*block)[24 + index] = uuid[index];
  Write64(block->data() + 40, 1);
  Write64(block->data() + 48, 0);
  Write64(block->data() + 56, ooos::module::kOofsV2RootCatalogBlock);
  Write64(block->data() + 64, 1);
}

void BuildRootCatalog(Block* block, uint64_t bitmap_root) {
  (*block)[0] = 'O';
  (*block)[1] = 'O';
  (*block)[2] = 'R';
  (*block)[3] = 'C';
  Write16(block->data() + 4, ooos::module::kOofsV2FormatVersion);
  Write16(block->data() + 6,
          ooos::module::kOofsV2RootCatalogHeaderBytes);
  Write64(block->data() + 8, 1);
  Write64(block->data() + 16, 19);
  Write64(block->data() + 24, 20);
  Write64(block->data() + 48, bitmap_root);
  Write64(block->data() + 56, ooos::module::kOofsV2ReceiptLeafBlock);
}

void BuildObjectRootPage(Block* block) {
  (*block)[0] = 'O';
  (*block)[1] = 'O';
  (*block)[2] = 'B';
  (*block)[3] = 'T';
  Write16(block->data() + 4, ooos::module::kOofsV2FormatVersion);
  (*block)[6] = static_cast<uint8_t>(ooos::module::OofsV2TreeKind::kObject);
  (*block)[7] = 0;
  Write16(block->data() + 8, 1);
  Write16(block->data() + 10, 8);
  Write16(block->data() + 12, ooos::module::kOofsV2ObjectValueBytes);
  Write64(block->data() + 16, 1);
  Write64(block->data() + 24, 0);
  Write64(block->data() + 32, 0);
  Write64(block->data() + 40, 1);
  (*block)[48] = 1;
  Write64(block->data() + 56, 1);
}

void BuildEmptyDirectoryPage(Block* block) {
  (*block)[0] = 'O';
  (*block)[1] = 'O';
  (*block)[2] = 'B';
  (*block)[3] = 'T';
  Write16(block->data() + 4, ooos::module::kOofsV2FormatVersion);
  (*block)[6] =
      static_cast<uint8_t>(ooos::module::OofsV2TreeKind::kDirectory);
  (*block)[7] = 0;
  Write16(block->data() + 8, 0);
  Write16(block->data() + 10, ooos::module::kOofsV2DirectoryKeyBytes);
  Write16(block->data() + 12,
          ooos::module::kOofsV2DirectoryValueBytes);
  Write64(block->data() + 16, 1);
}

void BuildEmptyReceiptPage(Block* block, uint64_t generation) {
  block->fill(0);
  (*block)[0] = 'O';
  (*block)[1] = 'O';
  (*block)[2] = 'B';
  (*block)[3] = 'T';
  Write16(block->data() + 4, ooos::module::kOofsV2FormatVersion);
  (*block)[6] =
      static_cast<uint8_t>(ooos::module::OofsV2TreeKind::kReceipt);
  Write16(block->data() + 10, ooos::module::kOofsV2ReceiptKeyBytes);
  Write16(block->data() + 12, ooos::module::kOofsV2ReceiptValueBytes);
  Write64(block->data() + 16, generation);
}

struct InitialTreePage {
  uint64_t block;
  uint64_t first_key;
  Block image;
};

void InitializeInitialTreePage(Block* block, uint8_t level,
                               uint16_t entry_count, uint64_t first_child) {
  block->fill(0);
  (*block)[0] = 'O'; (*block)[1] = 'O'; (*block)[2] = 'B'; (*block)[3] = 'T';
  Write16(block->data() + 4, ooos::module::kOofsV2FormatVersion);
  (*block)[6] = static_cast<uint8_t>(ooos::module::OofsV2TreeKind::kBitmap);
  (*block)[7] = level;
  Write16(block->data() + 8, entry_count);
  Write16(block->data() + 10, ooos::module::kOofsV2BitmapKeyBytes);
  Write16(block->data() + 12,
          level == 0 ? ooos::module::kOofsV2BitmapValueBytes : 0);
  Write64(block->data() + 16, 1);
  if (level != 0) Write64(block->data() + 32, first_child);
}

bool BuildInitialBitmapTree(
    uint64_t group_count, uint64_t first_page_block, uint64_t* root_block,
    std::vector<InitialTreePage>* pages) {
  if (group_count == 0 || root_block == nullptr || pages == nullptr) return false;
  constexpr uint64_t kCapacity =
      ooos::module::kOofsV2BitmapIndexCapacity;
  uint64_t leaf_count = 1 + (group_count - 1) / kCapacity;
  if (leaf_count > std::numeric_limits<size_t>::max()) return false;
  std::vector<InitialTreePage> level;
  level.reserve(static_cast<size_t>(leaf_count));
  uint64_t next_page = first_page_block;
  for (uint64_t leaf_index = 0; leaf_index < leaf_count; ++leaf_index) {
    const uint64_t first_group = leaf_index * kCapacity;
    const uint64_t count =
        group_count - first_group < kCapacity ? group_count - first_group
                                               : kCapacity;
    InitialTreePage page{};
    page.block = next_page++;
    page.first_key = first_group;
    InitializeInitialTreePage(&page.image, 0, static_cast<uint16_t>(count), 0);
    Write64(page.image.data() + 24,
            leaf_index + 1 < leaf_count ? page.block + 1 : 0);
    for (uint64_t index = 0; index < count; ++index) {
      const uint64_t group = first_group + index;
      const uint64_t entry =
          ooos::module::kOofsV2BtreePageHeaderBytes +
          index * (ooos::module::kOofsV2BitmapKeyBytes +
                   ooos::module::kOofsV2BitmapValueBytes);
      Write64(page.image.data() + entry, group);
      Write64(page.image.data() + entry +
                  ooos::module::kOofsV2BitmapKeyBytes,
              ooos::module::kOofsV2FirstDynamicBlock + group);
    }
    pages->push_back(page);
    level.push_back(page);
  }

  uint8_t tree_level = 0;
  while (level.size() > 1) {
    if (tree_level >= ooos::module::kOofsV2MaximumTreeLevel) return false;
    std::vector<InitialTreePage> parents;
    const size_t max_children = static_cast<size_t>(kCapacity + 1);
    const size_t parent_count = 1 + (level.size() - 1) / max_children;
    const size_t base_child_count = level.size() / parent_count;
    const size_t extra_children = level.size() % parent_count;
    parents.reserve(parent_count);
    size_t child_start = 0;
    for (size_t parent_index = 0; parent_index < parent_count; ++parent_index) {
      const size_t child_count =
          base_child_count + (parent_index < extra_children ? 1 : 0);
      InitialTreePage parent{};
      parent.block = next_page++;
      parent.first_key = level[child_start].first_key;
      InitializeInitialTreePage(
          &parent.image, tree_level + 1,
          static_cast<uint16_t>(child_count - 1), level[child_start].block);
      for (size_t index = 1; index < child_count; ++index) {
        const uint64_t entry =
            ooos::module::kOofsV2BtreePageHeaderBytes +
            (index - 1) *
                (ooos::module::kOofsV2BitmapKeyBytes + sizeof(uint64_t));
        Write64(parent.image.data() + entry, level[child_start + index].first_key);
        Write64(parent.image.data() + entry +
                    ooos::module::kOofsV2BitmapKeyBytes,
                level[child_start + index].block);
      }
      pages->push_back(parent);
      parents.push_back(parent);
      child_start += child_count;
    }
    level = std::move(parents);
    ++tree_level;
  }
  *root_block = level[0].block;
  return true;
}

void BuildInitialBitmapBlock(Block* block, uint64_t group,
                             uint64_t group_count,
                             const std::vector<InitialTreePage>& index_pages) {
  block->fill(0);
  (*block)[0] = 'O'; (*block)[1] = 'O'; (*block)[2] = 'B'; (*block)[3] = 'M';
  Write16(block->data() + 4, ooos::module::kOofsV2FormatVersion);
  Write16(block->data() + 6, ooos::module::kOofsV2BitmapHeaderBytes);
  Write64(block->data() + 8, group);
  const uint64_t group_start =
      group * ooos::module::kOofsV2BitmapGroupBlocks;
  const uint64_t group_end = group_start +
      ooos::module::kOofsV2BitmapGroupBlocks;
  auto mark = [block, group_start, group_end](uint64_t volume_block) {
    if (volume_block < group_start || volume_block >= group_end) return;
    const uint64_t bit = volume_block - group_start;
    (*block)[ooos::module::kOofsV2BitmapHeaderBytes + bit / 8] |=
        static_cast<uint8_t>(1u << (bit % 8));
  };
  for (uint64_t reserved = 0;
       reserved < ooos::module::kOofsV2FirstDynamicBlock; ++reserved) {
    mark(reserved);
  }
  for (const InitialTreePage& page : index_pages) mark(page.block);
  for (uint64_t bitmap_group = 0; bitmap_group < group_count; ++bitmap_group)
    mark(ooos::module::kOofsV2FirstDynamicBlock + bitmap_group);
}

bool Format(const std::string& path, uint64_t block_count, const uint8_t* uuid,
            bool initialize_all_bitmap_groups = false) {
  {
    std::ofstream create(path, std::ios::binary | std::ios::trunc);
    if (!create) {
      std::cerr << "oofs: cannot create " << path << '\n';
      return false;
    }
  }
  std::fstream output(path, std::ios::binary | std::ios::in | std::ios::out);
  if (!output) {
    std::cerr << "oofs: cannot open " << path << " for writing\n";
    return false;
  }
  output.seekp(static_cast<std::streamoff>(block_count * kBlockBytes - 1));
  output.put('\0');
  if (!output.good()) {
    std::cerr << "oofs: cannot size volume image\n";
    return false;
  }

  Block superblock{};
  BuildSuperblock(block_count, uuid, &superblock);
  if (block_count < ooos::module::kOofsV2MinimumBlockCount ||
      block_count > static_cast<uint64_t>(
                        std::numeric_limits<std::streamoff>::max()) /
                        kBlockBytes) {
    std::cerr << "oofs: volume block count is out of formatter range\n";
    return false;
  }
  const uint64_t volume_group_count =
      1 + (block_count - 1) / ooos::module::kOofsV2BitmapGroupBlocks;
  const uint64_t indexed_group_count =
      initialize_all_bitmap_groups || volume_group_count == 1
          ? volume_group_count
          : 1;
  const uint64_t first_index_page =
      ooos::module::kOofsV2FirstDynamicBlock + indexed_group_count;
  uint64_t bitmap_index_root = 0;
  std::vector<InitialTreePage> bitmap_index_pages;
  if (!BuildInitialBitmapTree(indexed_group_count, first_index_page,
                              &bitmap_index_root, &bitmap_index_pages) ||
      bitmap_index_pages.empty() ||
      bitmap_index_pages.back().block >= block_count) {
    std::cerr << "oofs: bitmap index exceeds formatter v1 limits\n";
    return false;
  }
  Block catalog{};
  BuildRootCatalog(&catalog, bitmap_index_root);
  Block object_root{};
  BuildObjectRootPage(&object_root);
  Block directory_root{};
  BuildEmptyDirectoryPage(&directory_root);
  Block receipt_leaf{};
  BuildEmptyReceiptPage(&receipt_leaf, 1);
  if (!WriteBlock(output, 0, superblock) ||
      !WriteBlock(output, 1, superblock) ||
      !WriteBlock(output, ooos::module::kOofsV2RootCatalogBlock, catalog) ||
      !WriteBlock(output, 19, object_root) ||
      !WriteBlock(output, 20, directory_root) ||
      !WriteBlock(output, ooos::module::kOofsV2ReceiptLeafBlock,
                  receipt_leaf) ||
      !WriteBlock(output, ooos::module::kOofsV2ReceiptRightLeafBlock,
                  receipt_leaf) ||
      !WriteBlock(output, ooos::module::kOofsV2ReceiptRootBlock,
                  receipt_leaf)) {
    std::cerr << "oofs: failed while writing format metadata\n";
    return false;
  }
  for (uint64_t group = 0; group < indexed_group_count; ++group) {
    Block bitmap{};
    BuildInitialBitmapBlock(&bitmap, group, indexed_group_count,
                            bitmap_index_pages);
    if (!WriteBlock(output,
                    ooos::module::kOofsV2FirstDynamicBlock + group, bitmap)) {
      std::cerr << "oofs: failed while writing allocation bitmap\n";
      return false;
    }
  }
  for (const InitialTreePage& page : bitmap_index_pages) {
    if (!WriteBlock(output, page.block, page.image)) {
      std::cerr << "oofs: failed while writing bitmap index\n";
      return false;
    }
  }
  output.flush();
  if (!output.good()) {
    std::cerr << "oofs: failed to flush formatted image\n";
    return false;
  }
  std::cout << "formatted " << block_count << " OOFS blocks ("
            << block_count * kBlockBytes << " bytes)\n";
  return true;
}

bool FormatRange(const std::string& path, uint64_t first_block,
                 uint64_t block_count, const uint8_t* uuid) {
  if (first_block > std::numeric_limits<uint64_t>::max() - block_count ||
      first_block + block_count >
          static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) /
              kBlockBytes) {
    std::cerr << "oofs: volume range is out of formatter range\n";
    return false;
  }
  const std::string temporary_path = path + ".oofs-format.tmp";
  std::ifstream existing(path, std::ios::binary | std::ios::ate);
  if (!existing || existing.tellg() < 0 ||
      static_cast<uint64_t>(existing.tellg()) <
          (first_block + block_count) * kBlockBytes) {
    std::cerr << "oofs: image is too small for requested volume range\n";
    return false;
  }
  existing.close();
  std::remove(temporary_path.c_str());
  if (!Format(temporary_path, block_count, uuid)) {
    std::remove(temporary_path.c_str());
    return false;
  }
  std::ifstream source(temporary_path, std::ios::binary);
  std::fstream destination(path, std::ios::binary | std::ios::in |
                                    std::ios::out);
  if (!source || !destination) {
    std::remove(temporary_path.c_str());
    std::cerr << "oofs: cannot open image for range formatting\n";
    return false;
  }
  destination.seekp(static_cast<std::streamoff>(first_block * kBlockBytes));
  std::array<char, 64 * 1024> buffer{};
  while (source && destination) {
    source.read(buffer.data(), buffer.size());
    const std::streamsize count = source.gcount();
    if (count > 0) destination.write(buffer.data(), count);
  }
  const bool copied = source.eof() && destination.good();
  destination.flush();
  const bool flushed = destination.good();
  source.close();
  destination.close();
  std::remove(temporary_path.c_str());
  if (!copied || !flushed) {
    std::cerr << "oofs: failed while writing formatted volume range\n";
    return false;
  }
  std::cout << "formatted OOFS range at block " << first_block << " ("
            << block_count << " blocks)\n";
  return true;
}

bool Check(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    std::cerr << "oofs: cannot read " << path << '\n';
    return false;
  }
  input.seekg(0, std::ios::end);
  const std::streamoff length = input.tellg();
  if (length < 0 || length % kBlockBytes != 0) {
    std::cerr << "oofs: image size is not a whole number of 4 KiB blocks\n";
    return false;
  }
  const uint64_t physical_block_count =
      static_cast<uint64_t>(length) / kBlockBytes;
  Block first{};
  Block second{};
  Block catalog_block{};
  Block header_block{};
  Block marker_block{};
  if (!ReadBlock(input, 0, &first) || !ReadBlock(input, 1, &second) ||
      !ReadBlock(input, 18, &catalog_block) ||
      !ReadBlock(input, 2, &header_block) ||
      !ReadBlock(input, 17, &marker_block)) {
    std::cerr << "oofs: truncated metadata blocks\n";
    return false;
  }
  ooos::module::OofsV2SuperblockView superblock{};
  if (ooos::module::ValidateOofsV2SuperblockPair(
          first.data(), second.data(), &superblock) !=
          ooos::module::OofsDiskStatus::kOk ||
      superblock.volume_block_count != physical_block_count) {
    std::cerr << "oofs: invalid superblock pair or volume size\n";
    return false;
  }
  ooos::module::OofsV2JournalView journal{};
  if (ooos::module::DecodeOofsV2Journal(
          header_block.data(), marker_block.data(), physical_block_count,
          &journal) != ooos::module::OofsDiskStatus::kOk) {
    std::cerr << "oofs: invalid journal\n";
    return false;
  }
  if (!ReadVolumeBlock(input, journal, 18, &catalog_block)) {
    std::cerr << "oofs: cannot read effective root catalog\n";
    return false;
  }
  ooos::module::OofsV2RootCatalogView catalog{};
  if (ooos::module::DecodeOofsV2RootCatalog(
          catalog_block.data(), physical_block_count, &catalog) !=
      ooos::module::OofsDiskStatus::kOk) {
    std::cerr << "oofs: invalid root catalog\n";
    return false;
  }
  std::set<uint64_t> metadata_blocks;
  metadata_blocks.insert(ooos::module::kOofsV2RootCatalogBlock);
  std::map<uint64_t, ObjectRecord> objects;
  std::vector<DirectoryRecord> directories;
  std::vector<ExtentRecord> extents;
  std::map<uint64_t, uint64_t> bitmap_blocks;
  TreeWalkState object_tree{};
  object_tree.input = &input;
  object_tree.journal = &journal;
  object_tree.volume_block_count = physical_block_count;
  object_tree.catalog_generation = catalog.generation;
  object_tree.kind = ooos::module::OofsV2TreeKind::kObject;
  object_tree.metadata_blocks = &metadata_blocks;
  object_tree.objects = &objects;
  object_tree.directories = &directories;
  object_tree.extents = &extents;
  TreeWalkState directory_tree = object_tree;
  directory_tree.kind = ooos::module::OofsV2TreeKind::kDirectory;
  TreeWalkState extent_tree = object_tree;
  extent_tree.kind = ooos::module::OofsV2TreeKind::kExtent;
  TreeWalkState bitmap_tree = object_tree;
  bitmap_tree.kind = ooos::module::OofsV2TreeKind::kBitmap;
  bitmap_tree.bitmap_blocks = &bitmap_blocks;
  TreeWalkState receipt_tree = object_tree;
  receipt_tree.kind = ooos::module::OofsV2TreeKind::kReceipt;
  if (!WalkTree(&object_tree, catalog.object_root) ||
      !WalkTree(&directory_tree, catalog.directory_root) ||
      !WalkTree(&extent_tree, catalog.extent_root) ||
      (catalog.allocation_bitmap_root != 0 &&
       !WalkTree(&bitmap_tree, catalog.allocation_bitmap_root)) ||
      (catalog.receipt_root != 0 &&
       !WalkTree(&receipt_tree, catalog.receipt_root))) {
    std::cerr << "oofs: invalid B+ tree structure or leaf chain\n";
    return false;
  }
  const auto root = objects.find(1);
  if (root == objects.end() || root->second.kind != 1 ||
      root->second.parent_id != 0 || root->second.logical_size != 0) {
    std::cerr << "oofs: root object is missing or malformed\n";
    return false;
  }

  std::map<uint64_t, uint32_t> directory_reference_count;
  for (const DirectoryRecord& directory : directories) {
    const auto parent = objects.find(directory.parent_id);
    const auto child = objects.find(directory.object_id);
    if (parent == objects.end() || parent->second.kind != 1 ||
        child == objects.end() || directory.object_id == 1 ||
        child->second.parent_id != directory.parent_id) {
      std::cerr << "oofs: directory entry has an invalid parent or child\n";
      return false;
    }
    ++directory_reference_count[directory.object_id];
  }
  for (const auto& [object_id, object] : objects) {
    if (object_id != 1 &&
        (object.parent_id == 0 || directory_reference_count[object_id] != 1)) {
      std::cerr << "oofs: object is orphaned or multiply linked\n";
      return false;
    }
  }
  std::map<uint64_t, uint8_t> parent_state;
  parent_state[1] = 2;
  for (const auto& [object_id, object] : objects) {
    if (parent_state[object_id] == 2) continue;
    std::vector<uint64_t> path_ids;
    uint64_t current = object_id;
    while (current != 1 && parent_state[current] == 0) {
      const auto record = objects.find(current);
      if (record == objects.end()) {
        std::cerr << "oofs: parent chain references a missing object\n";
        return false;
      }
      parent_state[current] = 1;
      path_ids.push_back(current);
      current = record->second.parent_id;
    }
    if (current != 1 && parent_state[current] == 1) {
      std::cerr << "oofs: object parent cycle detected\n";
      return false;
    }
    for (uint64_t visited : path_ids) parent_state[visited] = 2;
  }

  std::map<uint64_t, uint64_t> next_logical_offset;
  std::vector<std::pair<uint64_t, uint64_t>> physical_ranges;
  for (uint32_t index = 0; index < extents.size(); ++index) {
    const auto& extent = extents[index].extent;
    const bool metadata_stream = (extent.object_id >> 63) != 0;
    const uint64_t object_id = extent.object_id & ~(1ull << 63);
    const auto object = objects.find(object_id);
    if (object == objects.end() ||
        (!metadata_stream && object->second.kind != 2) ||
        (metadata_stream && object->second.metadata_size <=
                                ooos::module::kOofsV2ObjectInlineMetadataBytes) ||
        extent.logical_offset != next_logical_offset[extent.object_id] ||
        extent.logical_offset > (metadata_stream
                                     ? object->second.metadata_size
                                     : object->second.logical_size) ||
        extent.logical_bytes > (metadata_stream
                                    ? object->second.metadata_size
                                    : object->second.logical_size) -
                                   extent.logical_offset) {
      std::cerr << "oofs: object extents are missing, overlapping, or oversized\n";
      return false;
    }
    if (extent.valid_bytes_in_final_block != kBlockBytes &&
        index + 1 < extents.size() &&
        extents[index + 1].extent.object_id == extent.object_id) {
      std::cerr << "oofs: a partial physical block is not the final extent\n";
      return false;
    }
    next_logical_offset[extent.object_id] += extent.logical_bytes;
    physical_ranges.emplace_back(extent.physical_start_block,
                                 extent.physical_start_block +
                                     extent.block_count);
  }
  for (const auto& [object_id, object] : objects) {
    if (object.kind == 2 &&
        next_logical_offset[object_id] != object.logical_size) {
      std::cerr << "oofs: file extent coverage does not match logical size\n";
      return false;
    }
    const uint64_t metadata_stream_id = object_id | (1ull << 63);
    const uint64_t metadata_coverage =
        next_logical_offset[metadata_stream_id];
    if (object.metadata_size >
            ooos::module::kOofsV2ObjectInlineMetadataBytes &&
        metadata_coverage != object.metadata_size) {
      std::cerr << "oofs: metadata extent coverage does not match object size\n";
      return false;
    }
    if (object.metadata_size <=
            ooos::module::kOofsV2ObjectInlineMetadataBytes &&
        metadata_coverage != 0) {
      std::cerr << "oofs: inline metadata has external extent records\n";
      return false;
    }
    if (!ValidateObjectMetadata(&input, journal, object_id, object, extents)) {
      std::cerr << "oofs: object metadata is not a serialized map\n";
      return false;
    }
  }
  std::sort(physical_ranges.begin(), physical_ranges.end());
  uint64_t previous_end = 0;
  for (const auto& [first_block, end_block] : physical_ranges) {
    if (first_block < previous_end) {
      std::cerr << "oofs: physical file extents overlap\n";
      return false;
    }
    auto metadata = metadata_blocks.lower_bound(first_block);
    if (metadata != metadata_blocks.end() && *metadata < end_block) {
      std::cerr << "oofs: file extent overlaps a metadata page\n";
      return false;
    }
    previous_end = end_block;
  }

  std::map<uint64_t, Block> bitmap_images;
  for (const auto& [group, bitmap_block] : bitmap_blocks) {
    Block block{};
    ooos::module::OofsV2BitmapView bitmap{};
    if (!ReadVolumeBlock(input, journal, bitmap_block, &block) ||
        ooos::module::DecodeOofsV2BitmapBlock(block.data(), group, &bitmap) !=
            ooos::module::OofsDiskStatus::kOk ||
        !metadata_blocks.insert(bitmap_block).second) {
      std::cerr << "oofs: malformed or reused allocation bitmap block\n";
      return false;
    }
    bitmap_images.emplace(group, block);
  }
  auto allocation_bit_set = [&bitmap_images](uint64_t block) {
    const uint64_t group =
        block / ooos::module::kOofsV2BitmapGroupBlocks;
    const uint64_t bit =
        block % ooos::module::kOofsV2BitmapGroupBlocks;
    const auto found = bitmap_images.find(group);
    if (found == bitmap_images.end()) return false;
    const uint8_t value = found->second[
        ooos::module::kOofsV2BitmapHeaderBytes + bit / 8];
    return ((value >> (bit % 8)) & 1u) != 0;
  };
  if (!bitmap_blocks.empty()) {
    for (uint64_t block = 0; block <= 18; ++block) {
      if (!allocation_bit_set(block)) {
        std::cerr << "oofs: reserved blocks are not allocated\n";
        return false;
      }
    }
    for (uint64_t block : metadata_blocks) {
      if (!allocation_bit_set(block)) {
        std::cerr << "oofs: metadata block is marked free\n";
        return false;
      }
    }
    for (const auto& [first_block, end_block] : physical_ranges) {
      for (uint64_t block = first_block; block < end_block; ++block) {
        if (!allocation_bit_set(block)) {
          std::cerr << "oofs: extent block is marked free\n";
          return false;
        }
      }
    }
  }
  std::cout << "valid OOFS v2 image: " << physical_block_count
            << " blocks, " << objects.size() << " objects, "
            << directories.size() << " directory entries\n";
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 5 && std::string(argv[1]) == "format") {
    uint64_t block_count = 0;
    uint8_t uuid[16]{};
    if (!ParseBlockCount(argv[3], &block_count) ||
        !ParseUuid(argv[4], uuid)) {
      std::cerr << "usage: oofs format <image> <4KiB-block-count> <32-hex-uuid>\n";
      return 2;
    }
    return Format(argv[2], block_count, uuid, false) ? 0 : 1;
  }
  if (argc == 5 && std::string(argv[1]) == "format-eager") {
    uint64_t block_count = 0;
    uint8_t uuid[16]{};
    if (!ParseBlockCount(argv[3], &block_count) ||
        !ParseUuid(argv[4], uuid)) {
      std::cerr << "usage: oofs format-eager <image> <4KiB-block-count> "
                   "<32-hex-uuid>\n";
      return 2;
    }
    return Format(argv[2], block_count, uuid, true) ? 0 : 1;
  }
  if (argc == 6 && std::string(argv[1]) == "format-range") {
    uint64_t first_block = 0;
    uint64_t block_count = 0;
    uint8_t uuid[16]{};
    if (!ParseBlockOffset(argv[3], &first_block) ||
        !ParseBlockCount(argv[4], &block_count) ||
        !ParseUuid(argv[5], uuid)) {
      std::cerr << "usage: oofs format-range <image> <first-4KiB-block> "
                   "<4KiB-block-count> <32-hex-uuid>\n";
      return 2;
    }
    return FormatRange(argv[2], first_block, block_count, uuid) ? 0 : 1;
  }
  if (argc == 3 && std::string(argv[1]) == "check")
    return Check(argv[2]) ? 0 : 1;
  std::cerr << "usage:\n"
            << "  oofs format <image> <4KiB-block-count> <32-hex-uuid>\n"
            << "  oofs format-eager <image> <4KiB-block-count> "
               "<32-hex-uuid>\n"
            << "  oofs format-range <image> <first-4KiB-block> "
               "<4KiB-block-count> <32-hex-uuid>\n"
            << "  oofs check <image>\n";
  return 2;
}
