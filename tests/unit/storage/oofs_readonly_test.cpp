#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "ooos/oofs_readonly.h"
#include "ooos/oofs_volume.h"
#include "ooos/serialization.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

using namespace ooos::module;

constexpr uint32_t kBlockBytes = kOofsV2FilesystemBlockBytes;
constexpr uint64_t kBlockCount = 32;
uint8_t g_image[kBlockCount][kBlockBytes]{};
void* AllocateMutationMemory(void*, uint64_t size) {
  return std::malloc(static_cast<size_t>(size));
}
void FreeMutationMemory(void*, void* memory, uint64_t) {
  std::free(memory);
}
OofsMutationWorkspace g_mutation_workspace{};
OofsMutationWorkspace* MutationWorkspace() {
  g_mutation_workspace.allocate = AllocateMutationMemory;
  g_mutation_workspace.free = FreeMutationMemory;
  return &g_mutation_workspace;
}
uint64_t g_active_block_count = kBlockCount;
std::map<uint64_t, std::array<uint8_t, kBlockBytes>> g_extra_blocks;
uint8_t* ExtraImageBlock(uint64_t block);
uint32_t g_flush_count = 0;
uint32_t g_fail_flush_at = 0;

bool ReadImage(void*, uint64_t first_block, uint32_t block_count,
               uint8_t* output, uint32_t capacity) {
  if (output == nullptr || block_count == 0 ||
      first_block > g_active_block_count ||
      block_count > g_active_block_count - first_block ||
      block_count > capacity / kBlockBytes) {
    return false;
  }
  for (uint32_t block = 0; block < block_count; ++block) {
    const uint64_t number = first_block + block;
    if (number < kBlockCount) {
      for (uint32_t byte = 0; byte < kBlockBytes; ++byte)
        output[block * kBlockBytes + byte] = g_image[number][byte];
    } else {
      const auto found = g_extra_blocks.find(number);
      for (uint32_t byte = 0; byte < kBlockBytes; ++byte) {
        output[block * kBlockBytes + byte] =
            found == g_extra_blocks.end() ? 0 : (*found).second[byte];
      }
    }
  }
  return true;
}

bool WriteImage(void*, uint64_t first_block, uint32_t block_count,
                const uint8_t* input, uint32_t input_length) {
  if (input == nullptr || block_count == 0 ||
      first_block > g_active_block_count ||
      block_count > g_active_block_count - first_block ||
      block_count > input_length / kBlockBytes) {
    return false;
  }
  for (uint32_t block = 0; block < block_count; ++block) {
    const uint64_t number = first_block + block;
    if (number < kBlockCount) {
      for (uint32_t byte = 0; byte < kBlockBytes; ++byte)
        g_image[number][byte] = input[block * kBlockBytes + byte];
    } else {
      auto& target = g_extra_blocks[number];
      for (uint32_t byte = 0; byte < kBlockBytes; ++byte)
        target[byte] = input[block * kBlockBytes + byte];
    }
  }
  return true;
}

bool FlushImage(void*) {
  ++g_flush_count;
  return g_fail_flush_at == 0 || g_flush_count != g_fail_flush_at;
}

void BuildPageHeader(uint8_t* block, OofsV2TreeKind kind, uint16_t count,
                     uint16_t key_bytes, uint16_t value_bytes) {
  block[0] = 'O'; block[1] = 'O'; block[2] = 'B'; block[3] = 'T';
  ooos::wire::Write16(block + 4, kOofsV2FormatVersion);
  block[6] = static_cast<uint8_t>(kind);
  block[7] = 0;
  ooos::wire::Write16(block + 8, count);
  ooos::wire::Write16(block + 10, key_bytes);
  ooos::wire::Write16(block + 12, value_bytes);
  ooos::wire::Write64(block + 16, 1);
}

void BuildImage(uint64_t block_count = kBlockCount) {
  g_active_block_count = block_count;
  g_extra_blocks.clear();
  g_flush_count = 0;
  g_fail_flush_at = 0;
  for (uint64_t block = 0; block < kBlockCount; ++block)
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte)
      g_image[block][byte] = 0;
  uint8_t* superblock = g_image[0];
  const uint8_t magic[8] = {'O', 'O', 'F', 'S', 'v', '2', 0, 0};
  for (uint32_t i = 0; i < sizeof(magic); ++i) superblock[i] = magic[i];
  ooos::wire::Write32(superblock + 8, kOofsV2FormatVersion);
  ooos::wire::Write32(superblock + 12, kBlockBytes);
  ooos::wire::Write64(superblock + 16, block_count);
  superblock[24] = 0x42;
  ooos::wire::Write64(superblock + 40, 1);
  ooos::wire::Write64(superblock + 56, kOofsV2RootCatalogBlock);
  ooos::wire::Write64(superblock + 64, 1);
  for (uint32_t i = 0; i < kBlockBytes; ++i) g_image[1][i] = superblock[i];

  uint8_t* catalog = g_image[kOofsV2RootCatalogBlock];
  catalog[0] = 'O'; catalog[1] = 'O'; catalog[2] = 'R'; catalog[3] = 'C';
  ooos::wire::Write16(catalog + 4, kOofsV2FormatVersion);
  ooos::wire::Write16(catalog + 6, kOofsV2RootCatalogHeaderBytes);
  ooos::wire::Write64(catalog + 8, 1);
  ooos::wire::Write64(catalog + 16, 19);
  ooos::wire::Write64(catalog + 24, 20);
  ooos::wire::Write64(catalog + 32, 21);
  ooos::wire::Write64(catalog + 48, 22);

  uint8_t* objects = g_image[19];
  BuildPageHeader(objects, OofsV2TreeKind::kObject, 2, 8,
                  kOofsV2ObjectValueBytes);
  uint8_t* root = objects + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(root, 1);
  root[8] = 1;
  ooos::wire::Write64(root + 16, 1);
  constexpr uint32_t kSecondObjectOffset =
      sizeof(uint64_t) + kOofsV2ObjectValueBytes;
  ooos::wire::Write64(root + kSecondObjectOffset, 2);
  root[kSecondObjectOffset + sizeof(uint64_t)] = 2;
  ooos::wire::Write64(root + kSecondObjectOffset + 16, 1);
  ooos::wire::Write64(root + kSecondObjectOffset + 24, 1);
  ooos::wire::Write64(root + kSecondObjectOffset + 32, 10);

  uint8_t* directory = g_image[20];
  BuildPageHeader(directory, OofsV2TreeKind::kDirectory, 1,
                  kOofsV2DirectoryKeyBytes, kOofsV2DirectoryValueBytes);
  uint8_t* directory_entry = directory + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(directory_entry, 1);
  directory_entry[8] = 4;
  directory_entry[9] = 'n'; directory_entry[10] = 'o';
  directory_entry[11] = 't'; directory_entry[12] = 'e';
  ooos::wire::Write64(directory_entry + kOofsV2DirectoryKeyBytes, 2);

  uint8_t* extents = g_image[21];
  BuildPageHeader(extents, OofsV2TreeKind::kExtent, 1,
                  kOofsV2ExtentKeyBytes, kOofsV2ExtentValueBytes);
  uint8_t* extent = extents + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(extent, 2);
  ooos::wire::Write64(extent + 8, 0);
  const uint64_t data_block =
      block_count > kOofsV2BitmapGroupBlocks ? 25 : 24;
  ooos::wire::Write64(extent + kOofsV2ExtentKeyBytes, data_block);
  ooos::wire::Write32(extent + kOofsV2ExtentKeyBytes + 8, 1);
  ooos::wire::Write32(extent + kOofsV2ExtentKeyBytes + 12, 10);
  const uint8_t contents[] = "hello OOOS";
  for (uint32_t i = 0; i < sizeof(contents) - 1; ++i)
    if (data_block < kBlockCount)
      g_image[data_block][i] = contents[i];
    else
      g_extra_blocks[data_block][i] = contents[i];

  uint8_t* bitmap_index = g_image[22];
  BuildPageHeader(bitmap_index, OofsV2TreeKind::kBitmap, 1,
                  kOofsV2BitmapKeyBytes, kOofsV2BitmapValueBytes);
  const bool multiple_groups = block_count > kOofsV2BitmapGroupBlocks;
  const uint16_t groups = multiple_groups ? 2 : 1;
  ooos::wire::Write16(bitmap_index + 8, groups);
  ooos::wire::Write64(bitmap_index + kOofsV2BtreePageHeaderBytes, 0);
  ooos::wire::Write64(bitmap_index + kOofsV2BtreePageHeaderBytes + 8, 23);
  if (multiple_groups) {
    ooos::wire::Write64(bitmap_index + kOofsV2BtreePageHeaderBytes + 16, 1);
    ooos::wire::Write64(bitmap_index + kOofsV2BtreePageHeaderBytes + 24, 24);
  }
  uint8_t* bitmap = g_image[23];
  bitmap[0] = 'O'; bitmap[1] = 'O'; bitmap[2] = 'B'; bitmap[3] = 'M';
  ooos::wire::Write16(bitmap + 4, kOofsV2FormatVersion);
  ooos::wire::Write16(bitmap + 6, kOofsV2BitmapHeaderBytes);
  ooos::wire::Write64(bitmap + 8, 0);
  const uint64_t group_zero_end =
      multiple_groups ? kOofsV2BitmapGroupBlocks : 25;
  for (uint64_t block = 0; block < group_zero_end; ++block)
    bitmap[kOofsV2BitmapHeaderBytes + block / 8] |=
        static_cast<uint8_t>(1u << (block % 8));
  if (multiple_groups) {
    uint8_t* second_bitmap = g_image[24];
    second_bitmap[0] = 'O'; second_bitmap[1] = 'O';
    second_bitmap[2] = 'B'; second_bitmap[3] = 'M';
    ooos::wire::Write16(second_bitmap + 4, kOofsV2FormatVersion);
    ooos::wire::Write16(second_bitmap + 6,
                        kOofsV2BitmapHeaderBytes);
    ooos::wire::Write64(second_bitmap + 8, 1);
  }
}

void BuildReceiptImage() {
  for (uint64_t block = 0; block < kBlockCount; ++block)
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte)
      g_image[block][byte] = 0;
  g_active_block_count = kBlockCount;
  g_extra_blocks.clear();
  g_flush_count = 0;
  g_fail_flush_at = 0;

  uint8_t* superblock = g_image[0];
  const uint8_t magic[8] = {'O', 'O', 'F', 'S', 'v', '2', 0, 0};
  for (uint32_t index = 0; index < sizeof(magic); ++index)
    superblock[index] = magic[index];
  ooos::wire::Write32(superblock + 8, kOofsV2FormatVersion);
  ooos::wire::Write32(superblock + 12, kBlockBytes);
  ooos::wire::Write64(superblock + 16, kBlockCount);
  superblock[24] = 0x51;
  ooos::wire::Write64(superblock + 40, 1);
  ooos::wire::Write64(superblock + 56, kOofsV2RootCatalogBlock);
  ooos::wire::Write64(superblock + 64, 1);
  for (uint32_t index = 0; index < kBlockBytes; ++index)
    g_image[1][index] = superblock[index];

  uint8_t* catalog = g_image[kOofsV2RootCatalogBlock];
  catalog[0] = 'O'; catalog[1] = 'O'; catalog[2] = 'R'; catalog[3] = 'C';
  ooos::wire::Write16(catalog + 4, kOofsV2FormatVersion);
  ooos::wire::Write16(catalog + 6, kOofsV2RootCatalogHeaderBytes);
  ooos::wire::Write64(catalog + 8, 1);
  ooos::wire::Write64(catalog + 16, 19);
  ooos::wire::Write64(catalog + 24, 20);
  ooos::wire::Write64(catalog + 48, 25);
  ooos::wire::Write64(catalog + 56, kOofsV2ReceiptLeafBlock);

  uint8_t* objects = g_image[19];
  BuildPageHeader(objects, OofsV2TreeKind::kObject, 1, 8,
                  kOofsV2ObjectValueBytes);
  uint8_t* root_entry = objects + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(root_entry, 1);
  root_entry[8] = 1;
  ooos::wire::Write64(root_entry + 16, 1);

  BuildPageHeader(g_image[20], OofsV2TreeKind::kDirectory, 0,
                  kOofsV2DirectoryKeyBytes, kOofsV2DirectoryValueBytes);
  BuildPageHeader(g_image[kOofsV2ReceiptLeafBlock], OofsV2TreeKind::kReceipt,
                  0, kOofsV2ReceiptKeyBytes, kOofsV2ReceiptValueBytes);

  uint8_t* bitmap_index = g_image[25];
  BuildPageHeader(bitmap_index, OofsV2TreeKind::kBitmap, 1,
                  kOofsV2BitmapKeyBytes, kOofsV2BitmapValueBytes);
  ooos::wire::Write64(bitmap_index + kOofsV2BtreePageHeaderBytes, 0);
  ooos::wire::Write64(bitmap_index + kOofsV2BtreePageHeaderBytes + 8, 24);
  uint8_t* bitmap = g_image[24];
  bitmap[0] = 'O'; bitmap[1] = 'O'; bitmap[2] = 'B'; bitmap[3] = 'M';
  ooos::wire::Write16(bitmap + 4, kOofsV2FormatVersion);
  ooos::wire::Write16(bitmap + 6, kOofsV2BitmapHeaderBytes);
  ooos::wire::Write64(bitmap + 8, 0);
  for (uint64_t block = 0; block < 26; ++block)
    bitmap[kOofsV2BitmapHeaderBytes + block / 8] |=
        static_cast<uint8_t>(1u << (block % 8));
}

void RemoveSecondBitmapIndexEntry() {
  uint8_t* index = g_image[22];
  ooos::wire::Write16(index + 8, 1);
  for (uint32_t byte = kOofsV2BtreePageHeaderBytes +
                       kOofsV2BitmapKeyBytes + kOofsV2BitmapValueBytes;
       byte < kBlockBytes; ++byte) {
    index[byte] = 0;
  }
}

uint64_t BuildFullBitmapIndexWithMissingNextGroup() {
  const uint64_t indexed_group_count = kOofsV2BitmapIndexCapacity;
  const uint64_t block_count =
      (indexed_group_count + 1) * kOofsV2BitmapGroupBlocks + 10;
  BuildImage(block_count);
  uint8_t* index = g_image[22];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) index[byte] = 0;
  BuildPageHeader(index, OofsV2TreeKind::kBitmap,
                  kOofsV2BitmapIndexCapacity, kOofsV2BitmapKeyBytes,
                  kOofsV2BitmapValueBytes);
  for (uint64_t group = 0; group < indexed_group_count; ++group) {
    const uint64_t bitmap_block =
        group == 0 ? 23 : group * kOofsV2BitmapGroupBlocks;
    uint8_t* bitmap =
        group == 0 ? g_image[23] : ExtraImageBlock(bitmap_block);
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) bitmap[byte] = 0;
    bitmap[0] = 'O'; bitmap[1] = 'O'; bitmap[2] = 'B'; bitmap[3] = 'M';
    ooos::wire::Write16(bitmap + 4, kOofsV2FormatVersion);
    ooos::wire::Write16(bitmap + 6, kOofsV2BitmapHeaderBytes);
    ooos::wire::Write64(bitmap + 8, group);
    for (uint32_t byte = kOofsV2BitmapHeaderBytes; byte < kBlockBytes; ++byte)
      bitmap[byte] = 0xFF;
    uint8_t* entry = index + kOofsV2BtreePageHeaderBytes +
                     group * (kOofsV2BitmapKeyBytes +
                              kOofsV2BitmapValueBytes);
    ooos::wire::Write64(entry, group);
    ooos::wire::Write64(entry + kOofsV2BitmapKeyBytes, bitmap_block);
  }
  return block_count;
}

uint64_t BuildFullBitmapIndexUnderFullInternalRoot() {
  const uint64_t indexed_group_count = kOofsV2BitmapIndexCapacity;
  const uint64_t block_count =
      (indexed_group_count + 1) * kOofsV2BitmapGroupBlocks + 10;
  BuildImage(block_count);
  uint8_t* root = g_image[22];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV2TreeKind::kBitmap,
                  kOofsV2BitmapIndexCapacity, kOofsV2BitmapKeyBytes, 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, 30);
  for (uint32_t index = 0; index < kOofsV2BitmapIndexCapacity; ++index) {
    uint8_t* separator =
        root + kOofsV2BtreePageHeaderBytes +
        index * (kOofsV2BitmapKeyBytes + sizeof(uint64_t));
    ooos::wire::Write64(separator, 1000 + index);
    ooos::wire::Write64(separator + kOofsV2BitmapKeyBytes, 31 + index);
  }
  uint8_t* leaf = g_image[30];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) leaf[byte] = 0;
  BuildPageHeader(leaf, OofsV2TreeKind::kBitmap,
                  kOofsV2BitmapIndexCapacity, kOofsV2BitmapKeyBytes,
                  kOofsV2BitmapValueBytes);
  for (uint64_t group = 0; group < indexed_group_count; ++group) {
    const uint64_t bitmap_block =
        group == 0 ? 23 : group * kOofsV2BitmapGroupBlocks;
    uint8_t* bitmap =
        group == 0 ? g_image[23] : ExtraImageBlock(bitmap_block);
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) bitmap[byte] = 0;
    bitmap[0] = 'O'; bitmap[1] = 'O'; bitmap[2] = 'B'; bitmap[3] = 'M';
    ooos::wire::Write16(bitmap + 4, kOofsV2FormatVersion);
    ooos::wire::Write16(bitmap + 6, kOofsV2BitmapHeaderBytes);
    ooos::wire::Write64(bitmap + 8, group);
    for (uint32_t byte = kOofsV2BitmapHeaderBytes; byte < kBlockBytes; ++byte)
      bitmap[byte] = 0xFF;
    uint8_t* entry = leaf + kOofsV2BtreePageHeaderBytes +
                     group * (kOofsV2BitmapKeyBytes +
                              kOofsV2BitmapValueBytes);
    ooos::wire::Write64(entry, group);
    ooos::wire::Write64(entry + kOofsV2BitmapKeyBytes, bitmap_block);
  }
  return block_count;
}

void BuildTwoLevelObjectTree() {
  uint8_t root_object[kOofsV2ObjectValueBytes + sizeof(uint64_t)]{};
  uint8_t file_object[kOofsV2ObjectValueBytes + sizeof(uint64_t)]{};
  const uint8_t* existing_entries =
      g_image[19] + kOofsV2BtreePageHeaderBytes;
  for (uint32_t byte = 0; byte < sizeof(root_object); ++byte) {
    root_object[byte] = existing_entries[byte];
    file_object[byte] = existing_entries[sizeof(root_object) + byte];
  }

  uint8_t* root = g_image[19];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV2TreeKind::kObject, 1, sizeof(uint64_t), 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, 25);
  uint8_t* separator = root + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(separator, 2);
  ooos::wire::Write64(separator + sizeof(uint64_t), 26);

  uint8_t* left = g_image[25];
  BuildPageHeader(left, OofsV2TreeKind::kObject, 1, sizeof(uint64_t),
                  kOofsV2ObjectValueBytes);
  ooos::wire::Write64(left + 24, 26);
  uint8_t* left_entry = left + kOofsV2BtreePageHeaderBytes;
  for (uint32_t byte = 0; byte < sizeof(root_object); ++byte)
    left_entry[byte] = root_object[byte];

  uint8_t* right = g_image[26];
  BuildPageHeader(right, OofsV2TreeKind::kObject, 1, sizeof(uint64_t),
                  kOofsV2ObjectValueBytes);
  uint8_t* right_entry = right + kOofsV2BtreePageHeaderBytes;
  for (uint32_t byte = 0; byte < sizeof(file_object); ++byte)
    right_entry[byte] = file_object[byte];
}

void FillExtentRootLeaf() {
  uint8_t* file_record =
      g_image[19] + kOofsV2BtreePageHeaderBytes +
      (sizeof(uint64_t) + kOofsV2ObjectValueBytes) + sizeof(uint64_t);
  ooos::wire::Write64(file_record + 24, 0);
  uint8_t* page = g_image[21];
  BuildPageHeader(page, OofsV2TreeKind::kExtent,
                  kOofsV2ExtentLeafCapacity, kOofsV2ExtentKeyBytes,
                  kOofsV2ExtentValueBytes);
  uint8_t* entry = page + kOofsV2BtreePageHeaderBytes;
  for (uint32_t index = 0; index < kOofsV2ExtentLeafCapacity; ++index) {
    uint8_t* key = entry + index *
        (kOofsV2ExtentKeyBytes + kOofsV2ExtentValueBytes);
    ooos::wire::Write64(key, 10 + index);
    ooos::wire::Write64(key + 8, 0);
    ooos::wire::Write64(key + kOofsV2ExtentKeyBytes, 30);
    ooos::wire::Write32(key + kOofsV2ExtentKeyBytes + 8, 1);
    ooos::wire::Write32(key + kOofsV2ExtentKeyBytes + 12, 1);
  }
}

uint8_t* ExtraImageBlock(uint64_t block) {
  return g_extra_blocks[block].data();
}

uint8_t* ImageBlock(uint64_t block) {
  return block < kBlockCount ? g_image[block] : ExtraImageBlock(block);
}

void BuildFullExtentLeafUnderInternalRoot(bool fill_parent) {
  BuildImage(512);
  const uint16_t parent_count =
      fill_parent
          ? static_cast<uint16_t>(
                (kOofsV2FilesystemBlockBytes -
                 kOofsV2BtreePageHeaderBytes) /
                (kOofsV2ExtentKeyBytes + sizeof(uint64_t)))
          : 1;
  uint8_t* root = g_image[21];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV2TreeKind::kExtent, parent_count,
                  kOofsV2ExtentKeyBytes, 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, 40);
  for (uint32_t index = 0; index < parent_count; ++index) {
    uint8_t* separator = root + kOofsV2BtreePageHeaderBytes +
                         index * (kOofsV2ExtentKeyBytes + sizeof(uint64_t));
    ooos::wire::Write64(separator, 1000 + index);
    ooos::wire::Write64(separator + 8, 0);
    ooos::wire::Write64(separator + kOofsV2ExtentKeyBytes, 41 + index);
  }
  uint8_t* leaf = ExtraImageBlock(40);
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) leaf[byte] = 0;
  uint8_t* file_record =
      g_image[19] + kOofsV2BtreePageHeaderBytes +
      (sizeof(uint64_t) + kOofsV2ObjectValueBytes) + sizeof(uint64_t);
  ooos::wire::Write64(file_record + 24, 0);
  BuildPageHeader(leaf, OofsV2TreeKind::kExtent,
                  kOofsV2ExtentLeafCapacity, kOofsV2ExtentKeyBytes,
                  kOofsV2ExtentValueBytes);
  for (uint32_t index = 0; index < kOofsV2ExtentLeafCapacity; ++index) {
    uint8_t* entry = leaf + kOofsV2BtreePageHeaderBytes +
                     index * (kOofsV2ExtentKeyBytes +
                              kOofsV2ExtentValueBytes);
    ooos::wire::Write64(entry, 10 + index);
    ooos::wire::Write64(entry + 8, 0);
    ooos::wire::Write64(entry + kOofsV2ExtentKeyBytes, 400);
    ooos::wire::Write32(entry + kOofsV2ExtentKeyBytes + 8, 1);
    ooos::wire::Write32(entry + kOofsV2ExtentKeyBytes + 12, 1);
  }
  for (uint32_t index = 0; index <= parent_count; ++index) {
    const uint64_t child_block = 40 + index;
    g_image[23][kOofsV2BitmapHeaderBytes + child_block / 8] |=
        static_cast<uint8_t>(1u << (child_block % 8));
  }
}

int ReadFileFromFormattedImage() {
  BuildImage();
  OofsReadOnlyVolume volume;
  volume.SetMountScratch(&g_mutation_workspace.readonly_mount);
  OOOS_CHECK(volume.Mount(ReadImage, nullptr, 0, kBlockCount, kBlockBytes, 0,
                          kBlockCount) == OofsReadOnlyStatus::kOk);
  const uint8_t name[] = {'n', 'o', 't', 'e'};
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(volume.Lookup(1, name, sizeof(name), &entry) ==
             OofsReadOnlyStatus::kOk);
  OOOS_CHECK(entry.object_id == 2 && entry.kind == 2 &&
             entry.logical_size == 10);
  uint8_t data[5]{};
  uint32_t bytes_read = 0;
  const OofsReadOnlyStatus read_status =
      volume.ReadRange(2, 1, data, sizeof(data), &bytes_read);
  OOOS_CHECK(read_status == OofsReadOnlyStatus::kOk);
  const uint8_t expected[] = {'e', 'l', 'l', 'o', ' '};
  OOOS_CHECK(bytes_read == sizeof(expected));
  for (uint32_t i = 0; i < sizeof(expected); ++i)
    OOOS_CHECK(data[i] == expected[i]);
  OofsReadOnlyEntry entries[1]{};
  uint16_t count = 0;
  uint64_t cursor = 0;
  OOOS_CHECK(volume.Enumerate(1, 0, 1, entries, 1, &count, &cursor) ==
             OofsReadOnlyStatus::kOk);
  OOOS_CHECK(count == 1 && cursor == 1 && entries[0].object_id == 2);
  OOOS_CHECK(volume.Enumerate(1, cursor, 1, entries, 1, &count, &cursor) ==
             OofsReadOnlyStatus::kEnd);
  return 0;
}

int ReadFileThroughInternalObjectIndex() {
  BuildImage();
  BuildTwoLevelObjectTree();
  OofsReadOnlyVolume volume;
  volume.SetMountScratch(&g_mutation_workspace.readonly_mount);
  OOOS_CHECK(volume.Mount(ReadImage, nullptr, 0, kBlockCount, kBlockBytes, 0,
                          kBlockCount) == OofsReadOnlyStatus::kOk);
  const uint8_t name[] = {'n', 'o', 't', 'e'};
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(volume.Lookup(1, name, sizeof(name), &entry) ==
             OofsReadOnlyStatus::kOk);
  OOOS_CHECK(entry.object_id == 2 && entry.logical_size == 10);
  uint8_t contents[10]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(volume.ReadRange(entry.object_id, 0, contents, sizeof(contents),
                              &bytes_read) == OofsReadOnlyStatus::kOk);
  OOOS_CHECK(bytes_read == sizeof(contents));
  OOOS_CHECK(contents[0] == 'h' && contents[9] == 'S');
  return 0;
}

int ReadObjectMetadataInlineAndFromExtent() {
  BuildImage();
  uint8_t* object_value =
      g_image[19] + kOofsV2BtreePageHeaderBytes +
      sizeof(uint64_t) + kOofsV2ObjectValueBytes + sizeof(uint64_t);
  const uint8_t inline_value[] = {0x41, 0x42, 0x43, 0x44};
  ooos::wire::Write64(object_value + 32, sizeof(inline_value));
  object_value[40] = sizeof(inline_value);
  for (uint32_t index = 0; index < sizeof(inline_value); ++index)
    object_value[41 + index] = inline_value[index];

  OofsReadOnlyVolume volume;
  volume.SetMountScratch(&g_mutation_workspace.readonly_mount);
  OOOS_CHECK(volume.Mount(ReadImage, nullptr, 0, kBlockCount, kBlockBytes, 0,
                          kBlockCount) == OofsReadOnlyStatus::kOk);
  uint8_t output[40]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(volume.ReadMetadata(2, output, sizeof(output), &bytes_read) ==
             OofsReadOnlyStatus::kOk);
  OOOS_CHECK(bytes_read == sizeof(inline_value));
  for (uint32_t index = 0; index < bytes_read; ++index)
    OOOS_CHECK(output[index] == inline_value[index]);

  BuildImage();
  object_value = g_image[19] + kOofsV2BtreePageHeaderBytes +
                 sizeof(uint64_t) + kOofsV2ObjectValueBytes +
                 sizeof(uint64_t);
  constexpr uint32_t kExternalMetadataBytes = 33;
  ooos::wire::Write64(object_value + 32, kExternalMetadataBytes);
  uint8_t* extents = g_image[21];
  ooos::wire::Write16(extents + 8, 2);
  uint8_t* metadata_extent = extents + kOofsV2BtreePageHeaderBytes +
                             kOofsV2ExtentKeyBytes + kOofsV2ExtentValueBytes;
  ooos::wire::Write64(metadata_extent, 2 | (1ull << 63));
  ooos::wire::Write64(metadata_extent + 8, 0);
  ooos::wire::Write64(metadata_extent + kOofsV2ExtentKeyBytes, 25);
  ooos::wire::Write32(metadata_extent + kOofsV2ExtentKeyBytes + 8, 1);
  ooos::wire::Write32(metadata_extent + kOofsV2ExtentKeyBytes + 12,
                      kExternalMetadataBytes);
  for (uint32_t index = 0; index < kExternalMetadataBytes; ++index)
    g_image[25][index] = static_cast<uint8_t>(index + 10);
  OofsReadOnlyVolume external_volume;
  external_volume.SetMountScratch(&g_mutation_workspace.readonly_mount);
  OOOS_CHECK(external_volume.Mount(ReadImage, nullptr, 0, kBlockCount,
                                   kBlockBytes, 0, kBlockCount) ==
             OofsReadOnlyStatus::kOk);
  bytes_read = 0;
  OOOS_CHECK(external_volume.ReadMetadata(2, output, sizeof(output),
                                          &bytes_read) ==
             OofsReadOnlyStatus::kOk);
  OOOS_CHECK(bytes_read == kExternalMetadataBytes);
  for (uint32_t index = 0; index < bytes_read; ++index)
    OOOS_CHECK(output[index] == static_cast<uint8_t>(index + 10));
  return 0;
}

int SetObjectMetadataInlineExternalInlineAndRestart() {
  BuildImage();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t empty_map[] = {6, 0, 0, 0, 0};
  uint64_t revision = 0;
  OOOS_CHECK(volume.SetMetadata(2, empty_map, sizeof(empty_map), 1,
                                &revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2);
  uint8_t metadata[64]{};
  uint32_t metadata_bytes = 0;
  OOOS_CHECK(volume.ReadMetadata(2, metadata, sizeof(metadata),
                                 &metadata_bytes) == OofsVolumeStatus::kOk);
  OOOS_CHECK(metadata_bytes == sizeof(empty_map));
  for (uint32_t index = 0; index < metadata_bytes; ++index)
    OOOS_CHECK(metadata[index] == empty_map[index]);

  uint8_t large_map[47]{};
  large_map[0] = 6;
  large_map[1] = 42;
  large_map[2] = 0;
  large_map[3] = 0;
  large_map[4] = 0;
  large_map[5] = 1;
  large_map[9] = 'x';
  large_map[10] = 4;
  large_map[11] = 32;
  for (uint32_t index = 0; index < 32; ++index)
    large_map[15 + index] = static_cast<uint8_t>(index + 1);
  OOOS_CHECK(volume.SetMetadata(2, large_map, sizeof(large_map), revision,
                                &revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 3);
  uint64_t stale_revision = 0;
  OOOS_CHECK(volume.SetMetadata(2, empty_map, sizeof(empty_map), 2,
                                &stale_revision) ==
             OofsVolumeStatus::kConflict);
  metadata_bytes = 0;
  OOOS_CHECK(volume.ReadMetadata(2, metadata, 8, &metadata_bytes) ==
             OofsVolumeStatus::kNoSpace);
  OOOS_CHECK(volume.ReadMetadata(2, metadata, sizeof(metadata),
                                 &metadata_bytes) == OofsVolumeStatus::kOk);
  OOOS_CHECK(metadata_bytes == sizeof(large_map));
  for (uint32_t index = 0; index < metadata_bytes; ++index)
    OOOS_CHECK(metadata[index] == large_map[index]);
  OOOS_CHECK(volume.SetMetadata(2, empty_map, sizeof(empty_map), revision,
                                &revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 4);
  OofsVolume restarted;
  restarted.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  metadata_bytes = 0;
  OOOS_CHECK(restarted.ReadMetadata(2, metadata, sizeof(metadata),
                                    &metadata_bytes) == OofsVolumeStatus::kOk);
  OOOS_CHECK(metadata_bytes == sizeof(empty_map));
  for (uint32_t index = 0; index < metadata_bytes; ++index)
    OOOS_CHECK(metadata[index] == empty_map[index]);
  return 0;
}

int GetSetObjectMetadataFields() {
  BuildImage();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t field_name[] = {'x'};
  const uint8_t encoded_value[] = {1, 1, 0, 0, 0, 1};
  uint8_t value[16]{};
  uint32_t value_length = 0;
  uint64_t observed_revision = 0;
  OOOS_CHECK(volume.GetMetadataField(2, field_name, sizeof(field_name), value,
                                     sizeof(value), &value_length,
                                     &observed_revision) ==
             OofsVolumeStatus::kNotFound);
  const uint8_t malformed_value[] = {1, 2, 0, 0, 0, 1};
  uint64_t new_revision = 0;
  OOOS_CHECK(volume.SetMetadataField(2, field_name, sizeof(field_name),
                                     malformed_value,
                                     sizeof(malformed_value), 1,
                                     &new_revision) ==
             OofsVolumeStatus::kMalformed);
  uint64_t revision = 0;
  OOOS_CHECK(volume.SetMetadataField(2, field_name, sizeof(field_name),
                                     encoded_value, sizeof(encoded_value), 1,
                                     &revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2);
  OOOS_CHECK(volume.GetMetadataField(2, field_name, sizeof(field_name), value,
                                     sizeof(value), &value_length,
                                     &observed_revision) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(value_length == sizeof(encoded_value));
  OOOS_CHECK(observed_revision == revision);
  for (uint32_t index = 0; index < value_length; ++index)
    OOOS_CHECK(value[index] == encoded_value[index]);
  uint64_t stale_revision = 0;
  OOOS_CHECK(volume.SetMetadataField(2, field_name, sizeof(field_name),
                                     encoded_value, sizeof(encoded_value), 1,
                                     &stale_revision) ==
             OofsVolumeStatus::kConflict);
  const uint8_t managed_name[] = {'o', 'o', '.', 'p', 'e', 'r', 'm', 'i',
                                  's', 's', 'i', 'o', 'n', 's'};
  OOOS_CHECK(volume.SetMetadataField(2, managed_name, sizeof(managed_name),
                                     encoded_value, sizeof(encoded_value), 2,
                                     &stale_revision) ==
             OofsVolumeStatus::kInvalidArgument);
  return 0;
}

int OofsTransactionsStageCommitAndAbortAtomically() {
  BuildImage();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t save_id[kOofsV2TransactionSaveIdBytes] = {
      1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  const uint8_t directory_name[] = {'t', 'a', 'r', 'g', 'e', 't'};
  uint64_t directory_id = 0;
  uint64_t directory_revision = 0;
  OOOS_CHECK(volume.CreateDirectory(1, directory_name,
                                    sizeof(directory_name), &directory_id,
                                    &directory_revision) ==
             OofsVolumeStatus::kOk);
  const uint8_t new_name[] = {'n', 'e', 'w'};
  uint64_t new_object = 0;
  uint64_t new_revision = 0;
  OOOS_CHECK(volume.CreateFile(1, new_name, sizeof(new_name), &new_object,
                               &new_revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(new_object != 0 && new_revision == 1);
  const uint8_t original_contents[] = {'s', 'a', 'v', 'e', 'd'};
  uint64_t staged_revision = 0;
  uint64_t staged_size = 0;
  OOOS_CHECK(volume.WriteRange(new_object, 0, original_contents,
                               sizeof(original_contents), 1, &staged_revision,
                               &staged_size) == OofsVolumeStatus::kOk);
  OOOS_CHECK(staged_revision == 2 && staged_size == sizeof(original_contents));
  new_revision = staged_revision;
  const uint8_t staged_contents[] = {'a', 'b', 'o', 'r', 't'};
  OOOS_CHECK(volume.BeginTransaction(16, save_id) == OofsVolumeStatus::kOk);
  OOOS_CHECK(volume.WriteRange(new_object, 0, staged_contents,
                               sizeof(staged_contents), 2, &staged_revision,
                               &staged_size) == OofsVolumeStatus::kOk);
  OOOS_CHECK(staged_revision == 3 && staged_size == sizeof(staged_contents));
  uint8_t during_transaction[sizeof(staged_contents)]{};
  uint32_t during_transaction_length = 0;
  OOOS_CHECK(volume.ReadRange(new_object, 0, during_transaction,
                              sizeof(during_transaction),
                              &during_transaction_length) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(during_transaction_length == sizeof(staged_contents));
  for (uint32_t index = 0; index < sizeof(staged_contents); ++index)
    OOOS_CHECK(during_transaction[index] == staged_contents[index]);
  OOOS_CHECK(volume.AbortTransaction(16) == OofsVolumeStatus::kOk);
  uint8_t after_abort[sizeof(original_contents)]{};
  uint32_t after_abort_length = 0;
  OOOS_CHECK(volume.ReadRange(new_object, 0, after_abort,
                              sizeof(after_abort), &after_abort_length) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(after_abort_length == sizeof(original_contents));
  for (uint32_t index = 0; index < sizeof(original_contents); ++index)
    OOOS_CHECK(after_abort[index] == original_contents[index]);
  const uint8_t field_name[] = {'x'};
  const uint8_t first_value[] = {1, 1, 0, 0, 0, 1};
  uint64_t revision = 0;
  OOOS_CHECK(volume.BeginTransaction(17, save_id) == OofsVolumeStatus::kOk);
  OOOS_CHECK(volume.SetMetadataField(2, field_name, sizeof(field_name),
                                     first_value, sizeof(first_value), 1,
                                     &revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(volume.AbortTransaction(17) == OofsVolumeStatus::kOk);
  uint8_t value[16]{};
  uint32_t value_length = 0;
  uint64_t observed_revision = 0;
  OOOS_CHECK(volume.GetMetadataField(
                 2, field_name, sizeof(field_name), value, sizeof(value),
                 &value_length, &observed_revision) ==
             OofsVolumeStatus::kNotFound);

  OOOS_CHECK(volume.BeginTransaction(18, save_id) == OofsVolumeStatus::kOk);
  OOOS_CHECK(volume.ExpectTransactionObject(18, 2, 1) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(volume.ExpectTransactionObject(18, 2, 2) ==
             OofsVolumeStatus::kConflict);
  const uint8_t missing_name[] = {'m', 'i', 's', 's', 'i', 'n', 'g'};
  OOOS_CHECK(volume.ExpectTransactionName(18, 1, missing_name,
                                          sizeof(missing_name), 1) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(volume.ExpectTransactionName(18, 1, new_name, sizeof(new_name),
                                          1) == OofsVolumeStatus::kConflict);
  OOOS_CHECK(volume.SetMetadataField(2, field_name, sizeof(field_name),
                                     first_value, sizeof(first_value), 1,
                                     &revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2);
  OOOS_CHECK(volume.Move(1, new_name, sizeof(new_name), directory_id,
                        new_name, sizeof(new_name), new_object, new_revision,
                        &new_revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(new_revision == 3);

  OofsVolume before_commit;
  before_commit.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(before_commit.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                                 kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(before_commit.Lookup(1, new_name, sizeof(new_name), &entry) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(before_commit.Lookup(directory_id, new_name, sizeof(new_name),
                                  &entry) == OofsVolumeStatus::kNotFound);
  OOOS_CHECK(volume.CommitTransaction(18) == OofsVolumeStatus::kOk);
  OOOS_CHECK(!volume.transaction_active());

  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(reopened.Lookup(1, new_name, sizeof(new_name), &entry) ==
             OofsVolumeStatus::kNotFound);
  OOOS_CHECK(reopened.Lookup(directory_id, new_name, sizeof(new_name), &entry) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == new_object && entry.revision == 3);
  OOOS_CHECK(reopened.GetMetadataField(
                 2, field_name, sizeof(field_name), value, sizeof(value),
                 &value_length, &observed_revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(observed_revision == 2 && value_length == sizeof(first_value));
  for (uint32_t index = 0; index < value_length; ++index)
    OOOS_CHECK(value[index] == first_value[index]);

  const uint8_t transaction_file_name[] = {'t', 'x', 'n'};
  const uint8_t initial_transaction_bytes[] = {'a', 'b', 'c'};
  const uint8_t appended_transaction_bytes[] = {'d'};
  const uint8_t second_save_id[kOofsV2TransactionSaveIdBytes] = {
      16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1};
  OOOS_CHECK(volume.BeginTransaction(19, second_save_id) ==
             OofsVolumeStatus::kOk);
  uint64_t transaction_file = 0;
  uint64_t transaction_revision = 0;
  OOOS_CHECK(volume.CreateFile(1, transaction_file_name,
                               sizeof(transaction_file_name),
                               &transaction_file, &transaction_revision) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(transaction_revision == 1);
  uint64_t transaction_size = 0;
  OOOS_CHECK(volume.WriteRange(
                 transaction_file, 0, initial_transaction_bytes,
                 sizeof(initial_transaction_bytes), transaction_revision,
                 &transaction_revision, &transaction_size) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(transaction_revision == 1 &&
             transaction_size == sizeof(initial_transaction_bytes));
  OOOS_CHECK(volume.WriteRange(
                 transaction_file, transaction_size, appended_transaction_bytes,
                 sizeof(appended_transaction_bytes), transaction_revision,
                 &transaction_revision, &transaction_size) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(transaction_revision == 1 && transaction_size == 4);
  OOOS_CHECK(volume.CommitTransaction(19) == OofsVolumeStatus::kOk);
  OOOS_CHECK(volume.Lookup(1, transaction_file_name,
                           sizeof(transaction_file_name), &entry) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == transaction_file && entry.revision == 1 &&
             entry.logical_size == 4);
  uint8_t committed_transaction_bytes[4]{};
  uint32_t committed_transaction_length = 0;
  OOOS_CHECK(volume.ReadRange(transaction_file, 0,
                              committed_transaction_bytes,
                              sizeof(committed_transaction_bytes),
                              &committed_transaction_length) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(committed_transaction_length == 4 &&
             committed_transaction_bytes[0] == 'a' &&
             committed_transaction_bytes[1] == 'b' &&
             committed_transaction_bytes[2] == 'c' &&
             committed_transaction_bytes[3] == 'd');
  return 0;
}

int OofsSaveReceiptsRetainLatestOutcomes() {
  BuildReceiptImage();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  uint8_t first_save_id[kOofsV2TransactionSaveIdBytes]{};
  uint8_t first_fingerprint[kOofsV2SaveFingerprintBytes]{};
  for (uint32_t index = 0; index < sizeof(first_save_id); ++index) {
    first_save_id[index] = static_cast<uint8_t>(index + 1);
    first_fingerprint[index] = static_cast<uint8_t>(0xA0 + index);
  }
  OOOS_CHECK(volume.BeginTransaction(1, first_save_id) == OofsVolumeStatus::kOk);
  const OofsVolumeStatus aborted =
      volume.AbortTransaction(1, first_fingerprint);
  OOOS_CHECK(aborted == OofsVolumeStatus::kOk);
  uint8_t observed_fingerprint[kOofsV2SaveFingerprintBytes]{};
  OofsSaveOutcome observed_outcome{};
  OOOS_CHECK(volume.QuerySave(first_save_id, observed_fingerprint,
                              &observed_outcome) == OofsVolumeStatus::kOk);
  OOOS_CHECK(observed_outcome == OofsSaveOutcome::kAborted);
  for (uint32_t index = 0; index < sizeof(first_fingerprint); ++index)
    OOOS_CHECK(observed_fingerprint[index] == first_fingerprint[index]);
  OOOS_CHECK(volume.BeginTransaction(2, first_save_id) ==
             OofsVolumeStatus::kConflict);

  uint8_t save_id[kOofsV2TransactionSaveIdBytes]{};
  uint8_t fingerprint[kOofsV2SaveFingerprintBytes]{};
  for (uint32_t receipt = 0; receipt < kOofsV2MaximumSaveReceipts + 1;
       ++receipt) {
    for (uint32_t index = 0; index < sizeof(save_id); ++index)
      save_id[index] = static_cast<uint8_t>(receipt + index + 50);
    for (uint32_t index = 0; index < sizeof(fingerprint); ++index)
      fingerprint[index] = static_cast<uint8_t>(receipt * 3 + index);
    OOOS_CHECK(volume.BeginTransaction(receipt + 10, save_id) ==
               OofsVolumeStatus::kOk);
    OOOS_CHECK(volume.CommitTransaction(receipt + 10, fingerprint) ==
               OofsVolumeStatus::kOk);
  }
  for (uint32_t index = 0; index < sizeof(save_id); ++index)
    save_id[index] = static_cast<uint8_t>(index + 50);
  OOOS_CHECK(volume.QuerySave(save_id, observed_fingerprint, &observed_outcome) ==
             OofsVolumeStatus::kOutcomeUnknown);
  for (uint32_t index = 0; index < sizeof(save_id); ++index)
    save_id[index] = static_cast<uint8_t>(index + 51);
  OOOS_CHECK(volume.QuerySave(save_id, observed_fingerprint, &observed_outcome) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(observed_outcome == OofsSaveOutcome::kCommitted);
  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(reopened.QuerySave(save_id, observed_fingerprint,
                                &observed_outcome) == OofsVolumeStatus::kOk);
  OOOS_CHECK(observed_outcome == OofsSaveOutcome::kCommitted);
  return 0;
}

int OofsSaveReceiptsRecoverWithTheDataCommit() {
  const uint8_t save_id[kOofsV2TransactionSaveIdBytes] = {
      1, 3, 5, 7, 9, 11, 13, 15, 2, 4, 6, 8, 10, 12, 14, 16};
  const uint8_t fingerprint[kOofsV2SaveFingerprintBytes] = {
      16, 14, 12, 10, 8, 6, 4, 2, 15, 13, 11, 9, 7, 5, 3, 1};
  for (uint32_t failed_flush = 1; failed_flush <= 5; ++failed_flush) {
    BuildReceiptImage();
    OofsVolume volume;
    volume.SetMutationWorkspace(MutationWorkspace());
    OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            kBlockCount, kBlockBytes, 0, kBlockCount) ==
               OofsVolumeStatus::kOk);
    const uint8_t file_name[] = {'d', 'a', 't', 'a'};
    uint64_t object_id = 0;
    uint64_t object_revision = 0;
    OOOS_CHECK(volume.CreateFile(1, file_name, sizeof(file_name), &object_id,
                                 &object_revision) == OofsVolumeStatus::kOk);
    OOOS_CHECK(volume.BeginTransaction(failed_flush, save_id) ==
               OofsVolumeStatus::kOk);
    const uint8_t contents[] = {'o', 'k'};
    uint64_t staged_revision = 0;
    uint64_t staged_size = 0;
    OOOS_CHECK(volume.WriteRange(object_id, 0, contents, sizeof(contents),
                                 object_revision, &staged_revision,
                                 &staged_size) == OofsVolumeStatus::kOk);
    g_flush_count = 0;
    g_fail_flush_at = failed_flush;
    const OofsVolumeStatus status =
        volume.CommitTransaction(failed_flush, fingerprint);
    OOOS_CHECK(status != OofsVolumeStatus::kOk);
    g_flush_count = 0;
    g_fail_flush_at = 0;

    OofsVolume reopened;
    reopened.SetMutationWorkspace(MutationWorkspace());
    const OofsVolumeStatus mount_status = reopened.Mount(
        ReadImage, WriteImage, FlushImage, nullptr, 0, kBlockCount, kBlockBytes,
        0, kBlockCount);
    OOOS_CHECK(mount_status == OofsVolumeStatus::kOk);
    uint8_t observed[kOofsV2SaveFingerprintBytes]{};
    OofsSaveOutcome outcome{};
    const OofsVolumeStatus query =
        reopened.QuerySave(save_id, observed, &outcome);
    const bool committed = failed_flush >= 3;
    OOOS_CHECK(query == (committed ? OofsVolumeStatus::kOk
                                   : OofsVolumeStatus::kOutcomeUnknown));
    if (committed) {
      OOOS_CHECK(outcome == OofsSaveOutcome::kCommitted);
      for (uint32_t index = 0; index < sizeof(fingerprint); ++index)
        OOOS_CHECK(observed[index] == fingerprint[index]);
      uint8_t restored[sizeof(contents)]{};
      uint32_t restored_length = 0;
      OOOS_CHECK(reopened.ReadRange(object_id, 0, restored, sizeof(restored),
                                    &restored_length) ==
                 OofsVolumeStatus::kOk);
      OOOS_CHECK(restored_length == sizeof(contents) &&
                 restored[0] == contents[0] && restored[1] == contents[1]);
    } else {
      uint8_t restored[sizeof(contents)]{};
      uint32_t restored_length = 0;
      OOOS_CHECK(reopened.ReadRange(object_id, 0, restored, sizeof(restored),
                                    &restored_length) ==
                 OofsVolumeStatus::kOk);
      OOOS_CHECK(restored_length == 0);
    }
  }
  return 0;
}

int OofsTransactionCommitRecoversAtJournalFlushBoundaries() {
  const uint8_t field_name[] = {'x'};
  const uint8_t value[] = {1, 1, 0, 0, 0, 1};
  const uint8_t save_id[kOofsV2TransactionSaveIdBytes] = {
      9, 8, 7, 6, 5, 4, 3, 2, 1, 2, 3, 4, 5, 6, 7, 8};
  for (uint32_t failed_flush = 1; failed_flush <= 5; ++failed_flush) {
    BuildImage();
    OofsVolume volume;
    volume.SetMutationWorkspace(MutationWorkspace());
    OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            kBlockCount, kBlockBytes, 0, kBlockCount) ==
               OofsVolumeStatus::kOk);
    OOOS_CHECK(volume.BeginTransaction(failed_flush, save_id) ==
               OofsVolumeStatus::kOk);
    uint64_t revision = 0;
    OOOS_CHECK(volume.SetMetadataField(2, field_name, sizeof(field_name),
                                       value, sizeof(value), 1, &revision) ==
               OofsVolumeStatus::kOk);
    g_flush_count = 0;
    g_fail_flush_at = failed_flush;
    const OofsVolumeStatus commit =
        volume.CommitTransaction(failed_flush);
    OOOS_CHECK(commit == (failed_flush == 2 ? OofsVolumeStatus::kIoError
                                            : OofsVolumeStatus::kOutcomeUnknown));

    g_fail_flush_at = 0;
    g_flush_count = 0;
    OofsVolume reopened;
    reopened.SetMutationWorkspace(MutationWorkspace());
    OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                              kBlockCount, kBlockBytes, 0, kBlockCount) ==
               OofsVolumeStatus::kOk);
    uint8_t actual[16]{};
    uint32_t actual_length = 0;
    uint64_t observed_revision = 0;
    const OofsVolumeStatus get = reopened.GetMetadataField(
        2, field_name, sizeof(field_name), actual, sizeof(actual),
        &actual_length, &observed_revision);
    const bool new_state_durable = failed_flush >= 3;
    OOOS_CHECK(get == (new_state_durable ? OofsVolumeStatus::kOk
                                         : OofsVolumeStatus::kNotFound));
    if (new_state_durable) {
      OOOS_CHECK(observed_revision == 2 && actual_length == sizeof(value));
      for (uint32_t index = 0; index < sizeof(value); ++index)
        OOOS_CHECK(actual[index] == value[index]);
    }
  }
  return 0;
}

int RemoveObjectWithExternalMetadataAtomically() {
  BuildImage();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  uint8_t metadata[47]{};
  metadata[0] = 6;
  metadata[1] = 42;
  metadata[5] = 1;
  metadata[9] = 'x';
  metadata[10] = 4;
  metadata[11] = 32;
  for (uint32_t index = 0; index < 32; ++index)
    metadata[15 + index] = static_cast<uint8_t>(index + 1);
  uint64_t revision = 0;
  OOOS_CHECK(volume.SetMetadata(2, metadata, sizeof(metadata), 1, &revision) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2);
  const uint8_t name[] = {'n', 'o', 't', 'e'};
  OOOS_CHECK(volume.Remove(1, name, sizeof(name), 2, revision) ==
             OofsVolumeStatus::kOk);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(volume.Lookup(1, name, sizeof(name), &entry) ==
             OofsVolumeStatus::kNotFound);
  OofsVolume restarted;
  restarted.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(restarted.Lookup(1, name, sizeof(name), &entry) ==
             OofsVolumeStatus::kNotFound);
  return 0;
}

int RemoveObjectAcrossExtentLeavesAndCollapseRoot() {
  BuildImage();
  constexpr uint64_t kObjectId = 2;
  constexpr uint64_t kMetadataStreamId = kObjectId | (1ull << 63);
  constexpr uint64_t kBranchBlock = 25;
  constexpr uint64_t kLeftLeaf = 26;
  constexpr uint64_t kRightLeaf = 27;
  constexpr uint64_t kMetadataBlock = 28;
  uint8_t* object_value =
      g_image[19] + kOofsV2BtreePageHeaderBytes + sizeof(uint64_t) +
      kOofsV2ObjectValueBytes + sizeof(uint64_t);
  ooos::wire::Write64(object_value + 32, 47);

  uint8_t* root = g_image[21];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV2TreeKind::kExtent, 0,
                  kOofsV2ExtentKeyBytes, 0);
  root[7] = 2;
  ooos::wire::Write64(root + 32, kBranchBlock);
  uint8_t* branch = g_image[kBranchBlock];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) branch[byte] = 0;
  BuildPageHeader(branch, OofsV2TreeKind::kExtent, 1,
                  kOofsV2ExtentKeyBytes, 0);
  branch[7] = 1;
  ooos::wire::Write64(branch + 32, kLeftLeaf);
  uint8_t* separator = branch + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(separator, kMetadataStreamId);
  ooos::wire::Write64(separator + 8, 0);
  ooos::wire::Write64(separator + kOofsV2ExtentKeyBytes, kRightLeaf);

  uint8_t* left = g_image[kLeftLeaf];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) left[byte] = 0;
  BuildPageHeader(left, OofsV2TreeKind::kExtent, 1,
                  kOofsV2ExtentKeyBytes, kOofsV2ExtentValueBytes);
  ooos::wire::Write64(left + 24, kRightLeaf);
  uint8_t* file_extent = left + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(file_extent, kObjectId);
  ooos::wire::Write64(file_extent + 8, 0);
  ooos::wire::Write64(file_extent + kOofsV2ExtentKeyBytes, 24);
  ooos::wire::Write32(file_extent + kOofsV2ExtentKeyBytes + 8, 1);
  ooos::wire::Write32(file_extent + kOofsV2ExtentKeyBytes + 12, 10);

  uint8_t* right = g_image[kRightLeaf];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) right[byte] = 0;
  BuildPageHeader(right, OofsV2TreeKind::kExtent, 1,
                  kOofsV2ExtentKeyBytes, kOofsV2ExtentValueBytes);
  uint8_t* metadata_extent = right + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(metadata_extent, kMetadataStreamId);
  ooos::wire::Write64(metadata_extent + 8, 0);
  ooos::wire::Write64(metadata_extent + kOofsV2ExtentKeyBytes,
                      kMetadataBlock);
  ooos::wire::Write32(metadata_extent + kOofsV2ExtentKeyBytes + 8, 1);
  ooos::wire::Write32(metadata_extent + kOofsV2ExtentKeyBytes + 12, 47);
  const uint64_t allocated_blocks[] = {
      kBranchBlock, kLeftLeaf, kRightLeaf, kMetadataBlock};
  for (uint64_t block : allocated_blocks) {
    g_image[23][kOofsV2BitmapHeaderBytes + block / 8] |=
        static_cast<uint8_t>(1u << (block % 8));
  }

  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t name[] = {'n', 'o', 't', 'e'};
  const OofsVolumeStatus remove_status =
      volume.Remove(1, name, sizeof(name), kObjectId, 1);
  OOOS_CHECK(remove_status == OofsVolumeStatus::kOk);
  OOOS_CHECK(ooos::wire::Read64(g_image[18] + 32) == 0);
  const uint64_t freed_blocks[] = {
      21, 24, kBranchBlock, kLeftLeaf, kRightLeaf, kMetadataBlock};
  for (uint64_t block : freed_blocks) {
    const uint8_t mask = static_cast<uint8_t>(1u << (block % 8));
    OOOS_CHECK((g_image[23][kOofsV2BitmapHeaderBytes + block / 8] & mask) ==
               0);
  }

  OofsVolume restarted;
  restarted.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(restarted.Lookup(1, name, sizeof(name), &entry) ==
             OofsVolumeStatus::kNotFound);
  return 0;
}

int RemoveObjectAcrossNonemptyLeavesUpdatesSeparator() {
  BuildImage();
  constexpr uint64_t kObjectId = 2;
  constexpr uint64_t kMetadataStreamId = kObjectId | (1ull << 63);
  constexpr uint64_t kFollowingMetadataStreamId = 3 | (1ull << 63);
  constexpr uint64_t kLeftLeaf = 25;
  constexpr uint64_t kRightLeaf = 26;
  uint8_t* object_value =
      g_image[19] + kOofsV2BtreePageHeaderBytes + sizeof(uint64_t) +
      kOofsV2ObjectValueBytes + sizeof(uint64_t);
  ooos::wire::Write64(object_value + 32, 47);

  uint8_t* root = g_image[21];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV2TreeKind::kExtent, 1,
                  kOofsV2ExtentKeyBytes, 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, kLeftLeaf);
  uint8_t* separator = root + kOofsV2BtreePageHeaderBytes;
  ooos::wire::Write64(separator, kMetadataStreamId);
  ooos::wire::Write64(separator + kOofsV2ExtentKeyBytes, kRightLeaf);

  auto write_extent = [](uint8_t* entry, uint64_t stream, uint64_t block,
                         uint32_t logical_bytes) {
    ooos::wire::Write64(entry, stream);
    ooos::wire::Write64(entry + 8, 0);
    ooos::wire::Write64(entry + kOofsV2ExtentKeyBytes, block);
    ooos::wire::Write32(entry + kOofsV2ExtentKeyBytes + 8, 1);
    ooos::wire::Write32(entry + kOofsV2ExtentKeyBytes + 12, logical_bytes);
  };
  constexpr uint32_t kExtentStride =
      kOofsV2ExtentKeyBytes + kOofsV2ExtentValueBytes;
  uint8_t* left = g_image[kLeftLeaf];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) left[byte] = 0;
  BuildPageHeader(left, OofsV2TreeKind::kExtent, 2,
                  kOofsV2ExtentKeyBytes, kOofsV2ExtentValueBytes);
  ooos::wire::Write64(left + 24, kRightLeaf);
  write_extent(left + kOofsV2BtreePageHeaderBytes, kObjectId, 24, 10);
  write_extent(left + kOofsV2BtreePageHeaderBytes + kExtentStride, 3, 28, 1);

  uint8_t* right = g_image[kRightLeaf];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) right[byte] = 0;
  BuildPageHeader(right, OofsV2TreeKind::kExtent, 2,
                  kOofsV2ExtentKeyBytes, kOofsV2ExtentValueBytes);
  write_extent(right + kOofsV2BtreePageHeaderBytes, kMetadataStreamId, 29, 47);
  write_extent(right + kOofsV2BtreePageHeaderBytes + kExtentStride,
               kFollowingMetadataStreamId, 30, 1);
  const uint64_t allocated_blocks[] = {kLeftLeaf, kRightLeaf, 28, 29, 30};
  for (uint64_t block : allocated_blocks) {
    g_image[23][kOofsV2BitmapHeaderBytes + block / 8] |=
        static_cast<uint8_t>(1u << (block % 8));
  }

  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t name[] = {'n', 'o', 't', 'e'};
  OOOS_CHECK(volume.Remove(1, name, sizeof(name), kObjectId, 1) ==
             OofsVolumeStatus::kOk);

  OofsV2BtreePageView root_page{};
  OofsV2BtreePageView left_page{};
  OofsV2BtreePageView right_page{};
  OOOS_CHECK(DecodeOofsV2BtreePage(g_image[21], 21, kBlockCount, 2,
                                   OofsV2TreeKind::kExtent, &root_page) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV2BtreePage(g_image[kLeftLeaf], kLeftLeaf, kBlockCount,
                                   2, OofsV2TreeKind::kExtent, &left_page) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV2BtreePage(g_image[kRightLeaf], kRightLeaf, kBlockCount,
                                   2, OofsV2TreeKind::kExtent, &right_page) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(root_page.entry_count == 1 && left_page.entry_count == 1 &&
             right_page.entry_count == 1);
  OOOS_CHECK(ooos::wire::Read64(root_page.entries) ==
             kFollowingMetadataStreamId);
  OOOS_CHECK(ooos::wire::Read64(left_page.entries) == 3);
  OOOS_CHECK(ooos::wire::Read64(right_page.entries) ==
             kFollowingMetadataStreamId);
  OOOS_CHECK(left_page.right_sibling == kRightLeaf &&
             right_page.right_sibling == 0);

  OofsVolume restarted;
  restarted.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(restarted.Lookup(1, name, sizeof(name), &entry) ==
             OofsVolumeStatus::kNotFound);
  return 0;
}

int RejectRemoveExceedingExtentLeafJournalBudgetWithoutMutation() {
  constexpr uint64_t kBlockCount = 5000;
  constexpr uint32_t kExtentLeafCount =
      ooos::module::kOofsV2JournalMaximumImages + 1;
  constexpr uint32_t kExtentCount =
      kExtentLeafCount * kOofsV2ExtentLeafCapacity;
  constexpr uint64_t kFirstLeafBlock = 40;
  constexpr uint64_t kFirstDataBlock = 100;
  BuildImage(kBlockCount);
  uint8_t* object_value =
      g_image[19] + kOofsV2BtreePageHeaderBytes + sizeof(uint64_t) +
      kOofsV2ObjectValueBytes + sizeof(uint64_t);
  ooos::wire::Write64(object_value + 24,
                      static_cast<uint64_t>(kExtentCount) * kBlockBytes);

  uint8_t* root = g_image[21];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV2TreeKind::kExtent,
                  static_cast<uint16_t>(kExtentLeafCount - 1),
                  kOofsV2ExtentKeyBytes, 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, kFirstLeafBlock);
  for (uint32_t leaf_index = 0; leaf_index < kExtentLeafCount; ++leaf_index) {
    const uint64_t leaf_block = kFirstLeafBlock + leaf_index;
    uint8_t* leaf = ExtraImageBlock(leaf_block);
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) leaf[byte] = 0;
    BuildPageHeader(leaf, OofsV2TreeKind::kExtent,
                    kOofsV2ExtentLeafCapacity, kOofsV2ExtentKeyBytes,
                    kOofsV2ExtentValueBytes);
    if (leaf_index + 1 < kExtentLeafCount)
      ooos::wire::Write64(leaf + 24, leaf_block + 1);
    for (uint32_t entry_index = 0; entry_index < kOofsV2ExtentLeafCapacity;
         ++entry_index) {
      const uint32_t extent_index =
          leaf_index * kOofsV2ExtentLeafCapacity + entry_index;
      uint8_t* entry = leaf + kOofsV2BtreePageHeaderBytes +
                       entry_index * (kOofsV2ExtentKeyBytes +
                                      kOofsV2ExtentValueBytes);
      ooos::wire::Write64(entry, 2);
      ooos::wire::Write64(entry + 8,
                          static_cast<uint64_t>(extent_index) * kBlockBytes);
      ooos::wire::Write64(entry + kOofsV2ExtentKeyBytes,
                          kFirstDataBlock + extent_index);
      ooos::wire::Write32(entry + kOofsV2ExtentKeyBytes + 8, 1);
      ooos::wire::Write32(entry + kOofsV2ExtentKeyBytes + 12, kBlockBytes);
      g_image[23][kOofsV2BitmapHeaderBytes + leaf_block / 8] |=
          static_cast<uint8_t>(1u << (leaf_block % 8));
      const uint64_t data_block = kFirstDataBlock + extent_index;
      g_image[23][kOofsV2BitmapHeaderBytes + data_block / 8] |=
          static_cast<uint8_t>(1u << (data_block % 8));
    }
    if (leaf_index != 0) {
      uint8_t* separator =
          root + kOofsV2BtreePageHeaderBytes +
          (leaf_index - 1) * (kOofsV2ExtentKeyBytes + sizeof(uint64_t));
      ooos::wire::Write64(separator, 2);
      ooos::wire::Write64(
          separator + 8,
          static_cast<uint64_t>(leaf_index * kOofsV2ExtentLeafCapacity) *
              kBlockBytes);
      ooos::wire::Write64(separator + kOofsV2ExtentKeyBytes, leaf_block);
    }
  }

  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint32_t flushes_before_remove = g_flush_count;
  const uint8_t name[] = {'n', 'o', 't', 'e'};
  OOOS_CHECK(volume.Remove(1, name, sizeof(name), 2, 1) ==
             OofsVolumeStatus::kTransactionTooLarge);
  OOOS_CHECK(g_flush_count == flushes_before_remove);
  OOOS_CHECK(ooos::wire::Read64(g_image[18] + 8) == 1 &&
             g_image[17][0] == 0);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(volume.Lookup(1, name, sizeof(name), &entry) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == 2 && entry.logical_size ==
                                        static_cast<uint64_t>(kExtentCount) *
                                            kBlockBytes);
  return 0;
}

int SplitFullExtentRootLeafAndReadAfterRestart() {
  BuildImage();
  FillExtentRootLeaf();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  const OofsVolumeStatus split_status =
      volume.Resize(2, 1, 1, &revision, &logical_size);
  OOOS_CHECK(split_status == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2 && logical_size == 1);

  const uint64_t root_block = ooos::wire::Read64(g_image[18] + 32);
  OOOS_CHECK(root_block >= kOofsV2FirstTreePageBlock);
  OofsV2BtreePageView root{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[root_block], root_block, kBlockCount, 2,
                 OofsV2TreeKind::kExtent, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 1 && root.entry_count == 1 &&
             root.first_child == 21);
  const uint8_t* root_separator = root.entries;
  const uint64_t right_leaf_block =
      ooos::wire::Read64(root_separator + kOofsV2ExtentKeyBytes);
  OOOS_CHECK(right_leaf_block != 0);
  OofsV2BtreePageView left{};
  OofsV2BtreePageView right{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[21], 21, kBlockCount, 2,
                 OofsV2TreeKind::kExtent, &left) == OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[right_leaf_block], right_leaf_block, kBlockCount, 2,
                 OofsV2TreeKind::kExtent, &right) == OofsDiskStatus::kOk);
  OOOS_CHECK(left.right_sibling == right_leaf_block &&
             left.entry_count + right.entry_count ==
                 kOofsV2ExtentLeafCapacity + 1);

  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  uint8_t byte = 0xFF;
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, &byte, 1, &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 1 && byte == 0);
  return 0;
}

int SplitFullExtentLeafAndPropagateIntoParent() {
  BuildFullExtentLeafUnderInternalRoot(false);
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          g_active_block_count, kBlockBytes, 0,
                          g_active_block_count) == OofsVolumeStatus::kOk);
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  const OofsVolumeStatus parent_status =
      volume.Resize(2, 1, 1, &revision, &logical_size);
  OOOS_CHECK(parent_status == OofsVolumeStatus::kOk);
  OofsV2BtreePageView root{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[21], 21, g_active_block_count, 2,
                 OofsV2TreeKind::kExtent, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 1 && root.entry_count == 2 &&
             root.first_child == 40);
  OOOS_CHECK(ooos::wire::Read64(root.entries) > 2 &&
             ooos::wire::Read64(root.entries) < 1000);
  OOOS_CHECK(ooos::wire::Read64(root.entries + kOofsV2ExtentKeyBytes) != 0);
  OOOS_CHECK(ooos::wire::Read64(
                 root.entries + kOofsV2ExtentKeyBytes +
                     kOofsV2ExtentKeyBytes + sizeof(uint64_t)) ==
                 41);
  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            g_active_block_count, kBlockBytes, 0,
                            g_active_block_count) == OofsVolumeStatus::kOk);
  uint8_t byte = 0xFF;
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, &byte, 1, &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 1 && byte == 0);
  return 0;
}

int SplitFullExtentLeafAndPropagateThroughFullRoot() {
  BuildFullExtentLeafUnderInternalRoot(true);
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          g_active_block_count, kBlockBytes, 0,
                          g_active_block_count) == OofsVolumeStatus::kOk);
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  const OofsVolumeStatus cascade_status =
      volume.Resize(2, 1, 1, &revision, &logical_size);
  OOOS_CHECK(cascade_status == OofsVolumeStatus::kOk);
  const uint64_t root_block = ooos::wire::Read64(g_image[18] + 32);
  OofsV2BtreePageView root{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[root_block], root_block, g_active_block_count, 2,
                 OofsV2TreeKind::kExtent, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 2 && root.entry_count == 1 &&
             root.first_child == 21);
  const uint64_t right_internal_block =
      ooos::wire::Read64(root.entries + kOofsV2ExtentKeyBytes);
  OofsV2BtreePageView left_internal{};
  OofsV2BtreePageView right_internal{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[21], 21, g_active_block_count, 2,
                 OofsV2TreeKind::kExtent, &left_internal) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 ImageBlock(right_internal_block),
                 right_internal_block, g_active_block_count, 2,
                 OofsV2TreeKind::kExtent, &right_internal) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(left_internal.level == 1 && right_internal.level == 1 &&
             left_internal.entry_count <
                 (kOofsV2FilesystemBlockBytes -
                  kOofsV2BtreePageHeaderBytes) /
                     (kOofsV2ExtentKeyBytes + sizeof(uint64_t)) &&
             right_internal.entry_count > 0);
  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            g_active_block_count, kBlockBytes, 0,
                            g_active_block_count) == OofsVolumeStatus::kOk);
  uint8_t byte = 0xFF;
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, &byte, 1, &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 1 && byte == 0);
  return 0;
}

int CreateDirectoryAndFileSurviveRemount() {
  BuildImage();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t directory_name[] = {'m', 'a', 'p', 's'};
  uint64_t directory_id = 0;
  uint64_t directory_revision = 0;
  OOOS_CHECK(volume.CreateDirectory(1, directory_name, sizeof(directory_name),
                                    &directory_id, &directory_revision) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(directory_id == 3 && directory_revision == 1);
  OofsVolume restarted;
  restarted.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(restarted.Lookup(1, directory_name, sizeof(directory_name),
                              &entry) == OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == directory_id && entry.kind == 1);
  const uint8_t file_name[] = {'t', 'i', 'l', 'e'};
  uint64_t file_id = 0;
  uint64_t file_revision = 0;
  constexpr uint64_t kOwnerUserId = 77;
  OOOS_CHECK(restarted.CreateFileForUser(
                 directory_id, file_name, sizeof(file_name), kOwnerUserId,
                 &file_id, &file_revision) ==
             OofsVolumeStatus::kOk);
  constexpr uint8_t kOwnerField[] =
      {'o', 'o', '.', 'o', 'w', 'n', 'e', 'r'};
  uint8_t encoded_owner[32]{};
  uint32_t encoded_owner_length = 0;
  uint64_t owner_revision = 0;
  OOOS_CHECK(restarted.GetMetadataField(
                 file_id, kOwnerField, sizeof(kOwnerField), encoded_owner,
                 sizeof(encoded_owner), &encoded_owner_length,
                 &owner_revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(owner_revision == 1 && encoded_owner_length == 13 &&
             encoded_owner[0] ==
                 static_cast<uint8_t>(ooos::ValueType::kBytes) &&
             ooos::wire::Read32(encoded_owner + 1) == sizeof(uint64_t) &&
             ooos::wire::Read64(encoded_owner + 5) == kOwnerUserId);

  uint8_t permissions[48] = {6, 43, 0, 0, 0};
  uint32_t cursor = 5;
  constexpr char kPermissionNames[][8] = {"read", "write", "execute"};
  constexpr uint8_t kPermissionNameLengths[] = {4, 5, 7};
  for (uint32_t index = 0; index < 3; ++index) {
    ooos::wire::Write32(permissions + cursor, kPermissionNameLengths[index]);
    cursor += sizeof(uint32_t);
    for (uint32_t byte = 0; byte < kPermissionNameLengths[index]; ++byte)
      permissions[cursor++] =
          static_cast<uint8_t>(kPermissionNames[index][byte]);
    permissions[cursor++] = static_cast<uint8_t>(ooos::ValueType::kList);
    ooos::wire::Write32(permissions + cursor, 0);
    cursor += sizeof(uint32_t);
  }
  OOOS_CHECK(cursor == sizeof(permissions));
  uint64_t permissions_revision = 0;
  constexpr char kPermissionsField[] = "oo.permissions";
  OOOS_CHECK(restarted.SetMetadataField(
                 file_id,
                 reinterpret_cast<const uint8_t*>(kPermissionsField),
                 sizeof(kPermissionsField) - 1, permissions, sizeof(permissions),
                 1, &permissions_revision) ==
             OofsVolumeStatus::kInvalidArgument);
  OOOS_CHECK(restarted.SetPermissionsField(file_id, permissions,
                                            sizeof(permissions), 1,
                                            &permissions_revision) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(permissions_revision == 2);
  OofsVolume second_restart;
  second_restart.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(second_restart.Mount(ReadImage, WriteImage, FlushImage, nullptr,
                                  0, kBlockCount, kBlockBytes, 0,
                                  kBlockCount) == OofsVolumeStatus::kOk);
  OOOS_CHECK(second_restart.Lookup(directory_id, file_name, sizeof(file_name),
                                   &entry) == OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == file_id && entry.kind == 2);
  encoded_owner_length = 0;
  OOOS_CHECK(second_restart.GetMetadataField(
                 file_id, kOwnerField, sizeof(kOwnerField), encoded_owner,
                 sizeof(encoded_owner), &encoded_owner_length,
                 &owner_revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(owner_revision == 2 && encoded_owner_length == 13 &&
             ooos::wire::Read64(encoded_owner + 5) == kOwnerUserId);
  return 0;
}

int CreateRecordsSplitObjectAndDirectoryIndexes() {
  constexpr uint32_t kCreatedObjects = 100;
  BuildImage(2048);
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          g_active_block_count, kBlockBytes, 0,
                          g_active_block_count) == OofsVolumeStatus::kOk);
  uint8_t name[8] = {'i', 't', 'e', 'm', '-', '0', '0', '0'};
  for (uint32_t item = 0; item < kCreatedObjects; ++item) {
    name[5] = static_cast<uint8_t>('0' + (item / 100) % 10);
    name[6] = static_cast<uint8_t>('0' + (item / 10) % 10);
    name[7] = static_cast<uint8_t>('0' + item % 10);
    uint64_t object_id = 0;
    uint64_t revision = 0;
    OOOS_CHECK(volume.CreateFile(1, name, sizeof(name), &object_id,
                                 &revision) == OofsVolumeStatus::kOk);
    OOOS_CHECK(object_id == item + 3 && revision == 1);
  }

  const uint64_t object_root = ooos::wire::Read64(g_image[18] + 16);
  const uint64_t directory_root = ooos::wire::Read64(g_image[18] + 24);
  OofsV2BtreePageView object_root_page{};
  OofsV2BtreePageView directory_root_page{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 ImageBlock(object_root), object_root, g_active_block_count,
                 kCreatedObjects + 1, OofsV2TreeKind::kObject,
                 &object_root_page) == OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 ImageBlock(directory_root), directory_root,
                 g_active_block_count, kCreatedObjects + 1,
                 OofsV2TreeKind::kDirectory, &directory_root_page) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(object_root_page.level == 1 && object_root_page.entry_count >= 1);
  OOOS_CHECK(directory_root_page.level == 1 &&
             directory_root_page.entry_count == 1);

  OofsVolume restarted;
  restarted.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             g_active_block_count, kBlockBytes, 0,
                             g_active_block_count) == OofsVolumeStatus::kOk);
  for (uint32_t item = 0; item < kCreatedObjects; ++item) {
    name[5] = static_cast<uint8_t>('0' + (item / 100) % 10);
    name[6] = static_cast<uint8_t>('0' + (item / 10) % 10);
    name[7] = static_cast<uint8_t>('0' + item % 10);
    OofsReadOnlyEntry entry{};
    OOOS_CHECK(restarted.Lookup(1, name, sizeof(name), &entry) ==
               OofsVolumeStatus::kOk);
    OOOS_CHECK(entry.object_id == item + 3 && entry.kind == 2);
  }
  return 0;
}

int SplitFullDirectoryIndexParentAndGrowRoot() {
  constexpr uint32_t kDirectoryCapacity =
      (kBlockBytes - kOofsV2BtreePageHeaderBytes) /
      (kOofsV2DirectoryKeyBytes + kOofsV2DirectoryValueBytes);
  constexpr uint32_t kLeafCount = kDirectoryCapacity + 1;
  constexpr uint64_t kDirectoryRoot = 30;
  constexpr uint64_t kFirstLeaf = 31;
  BuildImage(2048);

  auto write_key = [](uint8_t* key, uint32_t index) {
    ooos::wire::Write64(key, 1);
    key[8] = 6;
    key[9] = 'a';
    key[10] = static_cast<uint8_t>('0' + (index / 10000) % 10);
    key[11] = static_cast<uint8_t>('0' + (index / 1000) % 10);
    key[12] = static_cast<uint8_t>('0' + (index / 100) % 10);
    key[13] = static_cast<uint8_t>('0' + (index / 10) % 10);
    key[14] = static_cast<uint8_t>('0' + index % 10);
  };
  uint8_t* root = ImageBlock(kDirectoryRoot);
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV2TreeKind::kDirectory, kDirectoryCapacity,
                  kOofsV2DirectoryKeyBytes, 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, kFirstLeaf);
  g_image[23][kOofsV2BitmapHeaderBytes + kDirectoryRoot / 8] |=
      static_cast<uint8_t>(1u << (kDirectoryRoot % 8));
  for (uint32_t leaf_index = 0; leaf_index < kLeafCount; ++leaf_index) {
    const uint64_t leaf_block = kFirstLeaf + leaf_index;
    uint8_t* leaf = ImageBlock(leaf_block);
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) leaf[byte] = 0;
    BuildPageHeader(leaf, OofsV2TreeKind::kDirectory, kDirectoryCapacity,
                    kOofsV2DirectoryKeyBytes, kOofsV2DirectoryValueBytes);
    if (leaf_index + 1 < kLeafCount)
      ooos::wire::Write64(leaf + 24, leaf_block + 1);
    for (uint32_t entry_index = 0; entry_index < kDirectoryCapacity;
         ++entry_index) {
      const uint32_t global_index =
          leaf_index * kDirectoryCapacity + entry_index;
      uint8_t* record = leaf + kOofsV2BtreePageHeaderBytes +
                        entry_index * (kOofsV2DirectoryKeyBytes +
                                       kOofsV2DirectoryValueBytes);
      write_key(record, global_index);
      ooos::wire::Write64(record + kOofsV2DirectoryKeyBytes, 2);
    }
    if (leaf_index != 0) {
      uint8_t* separator = root + kOofsV2BtreePageHeaderBytes +
                           (leaf_index - 1) *
                               (kOofsV2DirectoryKeyBytes + sizeof(uint64_t));
      write_key(separator, leaf_index * kDirectoryCapacity);
      ooos::wire::Write64(separator + kOofsV2DirectoryKeyBytes, leaf_block);
    }
    const uint64_t mask = 1ull << (leaf_block % 8);
    g_image[23][kOofsV2BitmapHeaderBytes + leaf_block / 8] |=
        static_cast<uint8_t>(mask);
  }
  ooos::wire::Write64(g_image[18] + 24, kDirectoryRoot);

  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          g_active_block_count, kBlockBytes, 0,
                          g_active_block_count) == OofsVolumeStatus::kOk);
  constexpr uint8_t kNewName[] = {'z', 'z', 'z', 'z'};
  uint64_t object_id = 0;
  uint64_t revision = 0;
  OOOS_CHECK(volume.CreateFile(1, kNewName, sizeof(kNewName), &object_id,
                               &revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(object_id == 3 && revision == 1);

  const uint64_t new_root = ooos::wire::Read64(g_image[18] + 24);
  OofsV2BtreePageView root_page{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 ImageBlock(new_root), new_root, g_active_block_count, 2,
                 OofsV2TreeKind::kDirectory, &root_page) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(root_page.level == 2 && root_page.entry_count == 1 &&
             root_page.first_child == kDirectoryRoot);
  OofsVolume restarted;
  restarted.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             g_active_block_count, kBlockBytes, 0,
                             g_active_block_count) == OofsVolumeStatus::kOk);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(restarted.Lookup(1, kNewName, sizeof(kNewName), &entry) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == object_id && entry.kind == 2);
  constexpr uint8_t kLastOldName[] = {'a', '0', '7', '1', '3', '9'};
  OOOS_CHECK(restarted.Lookup(1, kLastOldName, sizeof(kLastOldName), &entry) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == 2);
  return 0;
}

int SplitFullObjectIndexParentAndGrowRoot() {
  constexpr uint32_t kObjectLeafCapacity =
      (kBlockBytes - kOofsV2BtreePageHeaderBytes) /
      (sizeof(uint64_t) + kOofsV2ObjectValueBytes);
  constexpr uint32_t kObjectInternalCapacity =
      (kBlockBytes - kOofsV2BtreePageHeaderBytes) /
      (sizeof(uint64_t) + sizeof(uint64_t));
  constexpr uint32_t kLeafCount = kObjectInternalCapacity + 1;
  constexpr uint32_t kObjectCount = kLeafCount * kObjectLeafCapacity;
  constexpr uint64_t kObjectRoot = 30;
  constexpr uint64_t kFirstLeaf = 31;
  constexpr uint64_t kBlockCount = 30000;
  BuildImage(kBlockCount);

  uint8_t* root = ImageBlock(kObjectRoot);
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV2TreeKind::kObject, kObjectInternalCapacity,
                  sizeof(uint64_t), 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, kFirstLeaf);
  g_image[23][kOofsV2BitmapHeaderBytes + kObjectRoot / 8] |=
      static_cast<uint8_t>(1u << (kObjectRoot % 8));
  for (uint32_t leaf_index = 0; leaf_index < kLeafCount; ++leaf_index) {
    const uint64_t leaf_block = kFirstLeaf + leaf_index;
    uint8_t* leaf = ImageBlock(leaf_block);
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) leaf[byte] = 0;
    BuildPageHeader(leaf, OofsV2TreeKind::kObject, kObjectLeafCapacity,
                    sizeof(uint64_t), kOofsV2ObjectValueBytes);
    if (leaf_index + 1 < kLeafCount)
      ooos::wire::Write64(leaf + 24, leaf_block + 1);
    for (uint32_t entry_index = 0; entry_index < kObjectLeafCapacity;
         ++entry_index) {
      const uint32_t object_number =
          leaf_index * kObjectLeafCapacity + entry_index + 1;
      uint8_t* record = leaf + kOofsV2BtreePageHeaderBytes +
                        entry_index *
                            (sizeof(uint64_t) + kOofsV2ObjectValueBytes);
      ooos::wire::Write64(record, object_number);
      uint8_t* value = record + sizeof(uint64_t);
      value[0] = object_number == 1 ? 1 : 2;
      ooos::wire::Write64(value + 8, 1);
      if (object_number != 1) ooos::wire::Write64(value + 16, 1);
    }
    if (leaf_index != 0) {
      uint8_t* separator = root + kOofsV2BtreePageHeaderBytes +
                           (leaf_index - 1) *
                               (sizeof(uint64_t) + sizeof(uint64_t));
      ooos::wire::Write64(separator,
                          (leaf_index * kObjectLeafCapacity) + 1);
      ooos::wire::Write64(separator + sizeof(uint64_t), leaf_block);
    }
    g_image[23][kOofsV2BitmapHeaderBytes + leaf_block / 8] |=
        static_cast<uint8_t>(1u << (leaf_block % 8));
  }
  ooos::wire::Write64(g_image[18] + 16, kObjectRoot);

  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  constexpr uint8_t kNewName[] = {'z', 'z', 'z', 'z'};
  uint64_t object_id = 0;
  uint64_t revision = 0;
  OOOS_CHECK(volume.CreateFile(1, kNewName, sizeof(kNewName), &object_id,
                               &revision) == OofsVolumeStatus::kOk);
  OOOS_CHECK(object_id == static_cast<uint64_t>(kObjectCount) + 1 &&
             revision == 1);
  const uint64_t new_root = ooos::wire::Read64(g_image[18] + 16);
  OofsV2BtreePageView root_page{};
  OOOS_CHECK(DecodeOofsV2BtreePage(ImageBlock(new_root), new_root, kBlockCount,
                                   2, OofsV2TreeKind::kObject, &root_page) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(root_page.level == 2 && root_page.entry_count == 1 &&
             root_page.first_child == kObjectRoot);

  OofsVolume restarted;
  restarted.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(restarted.Lookup(1, kNewName, sizeof(kNewName), &entry) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == object_id && entry.kind == 2);
  return 0;
}

int CreateSplitIndexesRecoverAtomicallyAtJournalBoundaries() {
  constexpr uint32_t kObjectLeafCapacity =
      (kBlockBytes - kOofsV2BtreePageHeaderBytes) /
      (sizeof(uint64_t) + kOofsV2ObjectValueBytes);
  constexpr uint32_t kDirectoryLeafCapacity =
      (kBlockBytes - kOofsV2BtreePageHeaderBytes) /
      (kOofsV2DirectoryKeyBytes + kOofsV2DirectoryValueBytes);
  for (uint32_t failed_flush = 1; failed_flush <= 5; ++failed_flush) {
    BuildImage(2048);
    uint8_t* objects = g_image[19];
    BuildPageHeader(objects, OofsV2TreeKind::kObject, kObjectLeafCapacity,
                    sizeof(uint64_t), kOofsV2ObjectValueBytes);
    for (uint32_t index = 0; index < kObjectLeafCapacity; ++index) {
      const uint64_t id = index + 1;
      uint8_t* record = objects + kOofsV2BtreePageHeaderBytes +
                        index * (sizeof(uint64_t) + kOofsV2ObjectValueBytes);
      ooos::wire::Write64(record, id);
      uint8_t* value = record + sizeof(uint64_t);
      value[0] = id == 1 ? 1 : 2;
      ooos::wire::Write64(value + 8, 1);
      if (id != 1) ooos::wire::Write64(value + 16, 1);
    }

    uint8_t* directory = g_image[20];
    BuildPageHeader(directory, OofsV2TreeKind::kDirectory,
                    kDirectoryLeafCapacity, kOofsV2DirectoryKeyBytes,
                    kOofsV2DirectoryValueBytes);
    for (uint32_t index = 0; index < kDirectoryLeafCapacity; ++index) {
      uint8_t* record = directory + kOofsV2BtreePageHeaderBytes +
                        index * (kOofsV2DirectoryKeyBytes +
                                 kOofsV2DirectoryValueBytes);
      ooos::wire::Write64(record, 1);
      record[8] = 5;
      record[9] = 'a';
      record[10] = static_cast<uint8_t>('0' + (index / 1000) % 10);
      record[11] = static_cast<uint8_t>('0' + (index / 100) % 10);
      record[12] = static_cast<uint8_t>('0' + (index / 10) % 10);
      record[13] = static_cast<uint8_t>('0' + index % 10);
      ooos::wire::Write64(record + kOofsV2DirectoryKeyBytes, 2);
    }

    OofsVolume volume;
    volume.SetMutationWorkspace(MutationWorkspace());
    OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            g_active_block_count, kBlockBytes, 0,
                            g_active_block_count) == OofsVolumeStatus::kOk);
    g_flush_count = 0;
    g_fail_flush_at = failed_flush;
    constexpr uint8_t kNewName[] = {'z', 'z', 'z', 'z'};
    uint64_t object_id = 0;
    uint64_t revision = 0;
    const OofsVolumeStatus create_status =
        volume.CreateFile(1, kNewName, sizeof(kNewName), &object_id, &revision);
    if (failed_flush == 2) {
      OOOS_CHECK(create_status == OofsVolumeStatus::kIoError);
    } else {
      OOOS_CHECK(create_status == OofsVolumeStatus::kOutcomeUnknown);
    }

    g_fail_flush_at = 0;
    g_flush_count = 0;
    OofsVolume recovered;
    recovered.SetMutationWorkspace(MutationWorkspace());
    OOOS_CHECK(recovered.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                               g_active_block_count, kBlockBytes, 0,
                               g_active_block_count) == OofsVolumeStatus::kOk);
    OofsReadOnlyEntry entry{};
    const OofsVolumeStatus lookup =
        recovered.Lookup(1, kNewName, sizeof(kNewName), &entry);
    const bool committed = failed_flush >= 3;
    OOOS_CHECK(lookup == (committed ? OofsVolumeStatus::kOk
                                    : OofsVolumeStatus::kNotFound));
    for (uint64_t block = 25; block < 29; ++block) {
      const uint8_t mask = static_cast<uint8_t>(1u << (block % 8));
      const bool allocated =
          (g_image[23][kOofsV2BitmapHeaderBytes + block / 8] & mask) != 0;
      OOOS_CHECK(allocated == committed);
    }
    if (committed) {
      OOOS_CHECK(entry.object_id == kObjectLeafCapacity + 1 &&
                 entry.kind == 2);
    }
  }
  return 0;
}

int WriteResizeAndReopenFile() {
  BuildImage();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t replacement[] = {'i'};
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  OOOS_CHECK(volume.WriteRange(2, 1, replacement, sizeof(replacement), 1,
                               &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2);
  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  uint8_t contents[16]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, contents, sizeof(contents),
                                &bytes_read) == OofsVolumeStatus::kOk);
  const uint8_t updated[] = "hillo OOOS";
  OOOS_CHECK(bytes_read == sizeof(updated) - 1);
  for (uint32_t index = 0; index < bytes_read; ++index)
    OOOS_CHECK(contents[index] == updated[index]);

  OOOS_CHECK(reopened.Resize(2, 3, revision, &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OofsVolume resized;
  resized.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(resized.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                           kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(resized.ReadRange(2, 0, contents, sizeof(contents), &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 3 && contents[0] == 'h' && contents[1] == 'i' &&
             contents[2] == 'l');
  OOOS_CHECK(resized.Resize(2, 0, revision, &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OofsVolume empty;
  empty.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(empty.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                         kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(empty.ReadRange(2, 0, contents, sizeof(contents), &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 0);
  return 0;
}

int MutationRequiresCallerWorkspace() {
  BuildImage();
  OofsVolume volume;
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t replacement[] = {'X'};
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  OOOS_CHECK(volume.WriteRange(2, 0, replacement, sizeof(replacement), 1,
                               &revision, &logical_size) ==
             OofsVolumeStatus::kUnsupported);
  OOOS_CHECK(volume.Resize(2, 0, 1, &revision, &logical_size) ==
             OofsVolumeStatus::kUnsupported);
  return 0;
}

int WriteAcrossBlocksAndResize() {
  BuildImage(128);
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          128, kBlockBytes, 0, 128) ==
             OofsVolumeStatus::kOk);
  const uint8_t replacement[] = {'X', 'Y'};
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  OOOS_CHECK(volume.WriteRange(2, kBlockBytes - 1, replacement,
                               sizeof(replacement), 1, &revision,
                               &logical_size) == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2 && logical_size == kBlockBytes + 1);

  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            128, kBlockBytes, 0, 128) ==
             OofsVolumeStatus::kOk);
  uint8_t tail[16]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, kBlockBytes - 8, tail, sizeof(tail),
                                &bytes_read) == OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 9 && tail[7] == 'X' && tail[8] == 'Y');
  for (uint32_t index = 0; index < 7; ++index) OOOS_CHECK(tail[index] == 0);

  OOOS_CHECK(reopened.Resize(2, 2 * kBlockBytes, revision, &revision,
                             &logical_size) == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 3 && logical_size == 2 * kBlockBytes);
  OOOS_CHECK(reopened.ReadRange(2, kBlockBytes, tail, sizeof(tail),
                                &bytes_read) == OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == sizeof(tail) && tail[0] == 'Y');
  for (uint32_t index = 1; index < sizeof(tail); ++index)
    OOOS_CHECK(tail[index] == 0);

  OOOS_CHECK(reopened.Resize(2, kBlockBytes, revision, &revision,
                             &logical_size) == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 4 && logical_size == kBlockBytes);
  OOOS_CHECK(reopened.ReadRange(2, kBlockBytes - 1, tail, sizeof(tail),
                                &bytes_read) == OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 1 && tail[0] == 'X');
  constexpr uint64_t kExpandedFileBytes = 64 * 1024;
  OOOS_CHECK(reopened.Resize(2, kExpandedFileBytes, revision,
                             &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 5 && logical_size == kExpandedFileBytes);
  OOOS_CHECK(reopened.ReadRange(2, kExpandedFileBytes - 8, tail,
                                sizeof(tail), &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 8);
  for (uint32_t index = 0; index < bytes_read; ++index)
    OOOS_CHECK(tail[index] == 0);
  OOOS_CHECK(reopened.Resize(2, kOofsV2MaximumMutableFileBytes + 1, revision,
                             &revision, &logical_size) ==
             OofsVolumeStatus::kTransactionTooLarge);
  OOOS_CHECK(reopened.Resize(2, 0, revision, &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 6 && logical_size == 0);
  return 0;
}

int AllocatorUsesJournaledBitmapGroups() {
  const uint64_t block_count = kOofsV2BitmapGroupBlocks + 10;
  BuildImage(block_count);
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  uint8_t before[16]{};
  uint32_t before_length = 0;
  OOOS_CHECK(volume.ReadRange(2, 0, before, sizeof(before), &before_length) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(before_length == 10 && before[0] == 'h');
  const uint8_t replacement[] = {'H'};
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  const OofsVolumeStatus write_status = volume.WriteRange(
      2, 0, replacement, sizeof(replacement), 1, &revision, &logical_size);
  OOOS_CHECK(write_status == OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2 && logical_size == 10);
  const uint64_t allocated_block = kOofsV2BitmapGroupBlocks;
  const auto data = g_extra_blocks.find(allocated_block);
  OOOS_CHECK(data != g_extra_blocks.end() && (*data).second[0] == 'H');
  OOOS_CHECK((g_image[24][kOofsV2BitmapHeaderBytes] & 1u) != 0);
  OOOS_CHECK((g_image[23][kOofsV2BitmapHeaderBytes + 25 / 8] &
              static_cast<uint8_t>(1u << (25 % 8))) == 0);

  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  uint8_t contents[16]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, contents, sizeof(contents), &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 10 && contents[0] == 'H');
  return 0;
}

int CreateMissingBitmapGroupAndReopen() {
  const uint64_t block_count = kOofsV2BitmapGroupBlocks + 10;
  BuildImage(block_count);
  RemoveSecondBitmapIndexEntry();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  const uint8_t replacement[] = {'H'};
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  OOOS_CHECK(volume.WriteRange(2, 0, replacement, sizeof(replacement), 1,
                               &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2 && logical_size == 10);

  const uint64_t group_start = kOofsV2BitmapGroupBlocks;
  const auto bitmap = g_extra_blocks.find(group_start);
  const auto data = g_extra_blocks.find(group_start + 1);
  OOOS_CHECK(bitmap != g_extra_blocks.end() && data != g_extra_blocks.end());
  OOOS_CHECK((*bitmap).second[0] == 'O' && (*bitmap).second[3] == 'M');
  OOOS_CHECK(((*bitmap).second[kOofsV2BitmapHeaderBytes] & 0x03u) == 0x03u);
  OOOS_CHECK((*data).second[0] == 'H');
  OofsV2BtreePageView index{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[22], 22, block_count, 2,
                 OofsV2TreeKind::kBitmap, &index) == OofsDiskStatus::kOk);
  OOOS_CHECK(index.entry_count == 2 &&
             ooos::wire::Read64(index.entries + kOofsV2BitmapKeyBytes) == 23 &&
             ooos::wire::Read64(index.entries + kOofsV2BitmapKeyBytes +
                                kOofsV2BitmapKeyBytes) == 1 &&
             ooos::wire::Read64(index.entries + kOofsV2BitmapKeyBytes * 2 +
                                kOofsV2BitmapKeyBytes) == group_start);

  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  uint8_t contents[10]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, contents, sizeof(contents),
                                &bytes_read) == OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == sizeof(contents) && contents[0] == 'H');
  return 0;
}

int RejectSecondMissingGroupWithoutPublishing() {
  const uint64_t block_count = 2 * kOofsV2BitmapGroupBlocks + 10;
  BuildImage(block_count);
  RemoveSecondBitmapIndexEntry();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  const uint64_t requested_size =
      2 * kOofsV2BitmapGroupBlocks * kOofsV2FilesystemBlockBytes;
  OOOS_CHECK(volume.Resize(2, requested_size, 1, &revision, &logical_size) ==
             OofsVolumeStatus::kTransactionTooLarge);
  OOOS_CHECK(ooos::wire::Read64(g_image[18] + 8) == 1);
  OOOS_CHECK(g_image[17][0] == 0);
  OOOS_CHECK(g_extra_blocks.find(kOofsV2BitmapGroupBlocks) ==
             g_extra_blocks.end());
  OofsReadOnlyVolume reopened;
  reopened.SetMountScratch(&g_mutation_workspace.readonly_mount);
  OOOS_CHECK(reopened.Mount(ReadImage, nullptr, 0, block_count, kBlockBytes, 0,
                            block_count) == OofsReadOnlyStatus::kOk);
  const uint8_t note_name[] = {'n', 'o', 't', 'e'};
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(reopened.Lookup(1, note_name, sizeof(note_name), &entry) ==
             OofsReadOnlyStatus::kOk);
  OOOS_CHECK(entry.revision == 1 && entry.logical_size == 10);
  return 0;
}

int SplitFullBitmapIndexWhenCreatingGroup() {
  const uint64_t block_count = BuildFullBitmapIndexWithMissingNextGroup();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  const uint8_t replacement[] = {'H'};
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  OOOS_CHECK(volume.WriteRange(2, 0, replacement, sizeof(replacement), 1,
                               &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  const uint64_t new_group = kOofsV2BitmapIndexCapacity;
  const uint64_t group_start = new_group * kOofsV2BitmapGroupBlocks;
  const auto bitmap = g_extra_blocks.find(group_start);
  const auto data = g_extra_blocks.find(group_start + 3);
  OOOS_CHECK(bitmap != g_extra_blocks.end() && data != g_extra_blocks.end());
  OOOS_CHECK((*data).second[0] == 'H');
  OOOS_CHECK(((*bitmap).second[kOofsV2BitmapHeaderBytes] & 0x0Fu) == 0x0Fu);

  const uint64_t root_block = ooos::wire::Read64(g_image[18] + 48);
  OOOS_CHECK(root_block == group_start + 2);
  OofsV2BtreePageView root{};
  OofsV2BtreePageView left{};
  OofsV2BtreePageView right{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 ImageBlock(root_block), root_block, block_count, 2,
                 OofsV2TreeKind::kBitmap, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 1 && root.entry_count == 1 && root.first_child == 22);
  const uint64_t right_block =
      ooos::wire::Read64(root.entries + kOofsV2BitmapKeyBytes);
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[22], 22, block_count, 2, OofsV2TreeKind::kBitmap,
                 &left) == OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 ImageBlock(right_block), right_block, block_count, 2,
                 OofsV2TreeKind::kBitmap, &right) == OofsDiskStatus::kOk);
  OOOS_CHECK(left.entry_count == (kOofsV2BitmapIndexCapacity + 1) / 2 &&
             right.entry_count == kOofsV2BitmapIndexCapacity + 1 -
                                      left.entry_count &&
             ooos::wire::Read64(root.entries) == left.entry_count);

  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  uint8_t contents[10]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, contents, sizeof(contents),
                                &bytes_read) == OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == sizeof(contents) && contents[0] == 'H');
  return 0;
}

int SplitFullBitmapIndexParentWhenCreatingGroup() {
  const uint64_t block_count = BuildFullBitmapIndexUnderFullInternalRoot();
  OofsVolume volume;
  volume.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  const uint8_t replacement[] = {'H'};
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  OOOS_CHECK(volume.WriteRange(2, 0, replacement, sizeof(replacement), 1,
                               &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  const uint64_t group_start =
      kOofsV2BitmapIndexCapacity * kOofsV2BitmapGroupBlocks;
  const auto bitmap = g_extra_blocks.find(group_start);
  const auto data = g_extra_blocks.find(group_start + 4);
  OOOS_CHECK(bitmap != g_extra_blocks.end() && data != g_extra_blocks.end());
  OOOS_CHECK((*data).second[0] == 'H');
  OOOS_CHECK(((*bitmap).second[kOofsV2BitmapHeaderBytes] & 0x1Fu) == 0x1Fu);
  const uint64_t root_block = ooos::wire::Read64(g_image[18] + 48);
  OOOS_CHECK(root_block == group_start + 3);
  OofsV2BtreePageView root{};
  OofsV2BtreePageView left_internal{};
  OofsV2BtreePageView right_internal{};
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 ImageBlock(root_block), root_block, block_count, 2,
                 OofsV2TreeKind::kBitmap, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 2 && root.entry_count == 1 &&
             root.first_child == 22);
  const uint64_t right_internal_block =
      ooos::wire::Read64(root.entries + kOofsV2BitmapKeyBytes);
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 g_image[22], 22, block_count, 2,
                 OofsV2TreeKind::kBitmap, &left_internal) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV2BtreePage(
                 ImageBlock(right_internal_block), right_internal_block,
                 block_count, 2, OofsV2TreeKind::kBitmap, &right_internal) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(left_internal.level == 1 && right_internal.level == 1 &&
             left_internal.entry_count > 0 &&
             right_internal.entry_count > 0);

  OofsVolume reopened;
  reopened.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            block_count, kBlockBytes, 0, block_count) ==
             OofsVolumeStatus::kOk);
  uint8_t contents[10]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, contents, sizeof(contents),
                                &bytes_read) == OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == sizeof(contents) && contents[0] == 'H');
  return 0;
}

int JournalRecoveryAtCommitFlushBoundaries() {
  for (uint32_t failed_flush = 3; failed_flush <= 4; ++failed_flush) {
    BuildImage();
    OofsVolume volume;
    volume.SetMutationWorkspace(MutationWorkspace());
    OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            kBlockCount, kBlockBytes, 0, kBlockCount) ==
               OofsVolumeStatus::kOk);
    g_flush_count = 0;
    g_fail_flush_at = failed_flush;
    const uint8_t replacement[] = {'H'};
    uint64_t revision = 0;
    uint64_t logical_size = 0;
    const OofsVolumeStatus status = volume.WriteRange(
        2, 0, replacement, sizeof(replacement), 1, &revision, &logical_size);
    OOOS_CHECK(status == (failed_flush == 3
                              ? OofsVolumeStatus::kIoError
                              : OofsVolumeStatus::kOutcomeUnknown));

    g_fail_flush_at = 0;
    g_flush_count = 0;
    OofsVolume recovered;
    recovered.SetMutationWorkspace(MutationWorkspace());
    OOOS_CHECK(recovered.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                               kBlockCount, kBlockBytes, 0, kBlockCount) ==
               OofsVolumeStatus::kOk);
    uint8_t contents[16]{};
    uint32_t bytes_read = 0;
    OOOS_CHECK(recovered.ReadRange(2, 0, contents, sizeof(contents),
                                   &bytes_read) == OofsVolumeStatus::kOk);
    OOOS_CHECK(bytes_read == 10);
    OOOS_CHECK(contents[0] == (failed_flush == 3 ? 'h' : 'H'));
  }
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"oofs.read_file_from_formatted_image", ReadFileFromFormattedImage},
      {"oofs.read_file_through_internal_object_index",
       ReadFileThroughInternalObjectIndex},
      {"oofs.read_object_metadata_inline_and_extent",
       ReadObjectMetadataInlineAndFromExtent},
      {"oofs.set_object_metadata_inline_external_inline_restart",
       SetObjectMetadataInlineExternalInlineAndRestart},
       {"oofs.get_set_object_metadata_fields",
        GetSetObjectMetadataFields},
      {"oofs.transactions_stage_commit_and_abort_atomically",
       OofsTransactionsStageCommitAndAbortAtomically},
      {"oofs.save_receipts_retain_latest_outcomes",
       OofsSaveReceiptsRetainLatestOutcomes},
      {"oofs.save_receipts_recover_with_data_commit",
       OofsSaveReceiptsRecoverWithTheDataCommit},
      {"oofs.transaction_commit_recovers_at_journal_flush_boundaries",
       OofsTransactionCommitRecoversAtJournalFlushBoundaries},
       {"oofs.remove_object_with_external_metadata_atomically",
        RemoveObjectWithExternalMetadataAtomically},
      {"oofs.remove_object_across_extent_leaves_and_collapse_root",
       RemoveObjectAcrossExtentLeavesAndCollapseRoot},
      {"oofs.remove_object_across_nonempty_leaves_updates_separator",
       RemoveObjectAcrossNonemptyLeavesUpdatesSeparator},
      {"oofs.reject_remove_over_journal_extent_leaf_budget",
       RejectRemoveExceedingExtentLeafJournalBudgetWithoutMutation},
      {"oofs.split_full_extent_root_leaf_and_reopen",
       SplitFullExtentRootLeafAndReadAfterRestart},
      {"oofs.split_full_extent_leaf_updates_parent",
       SplitFullExtentLeafAndPropagateIntoParent},
      {"oofs.split_full_extent_leaf_propagates_full_root",
       SplitFullExtentLeafAndPropagateThroughFullRoot},
      {"oofs.create_records_survive_remount",
       CreateDirectoryAndFileSurviveRemount},
      {"oofs.create_records_split_object_and_directory_indexes",
       CreateRecordsSplitObjectAndDirectoryIndexes},
      {"oofs.split_full_directory_parent_and_grow_root",
       SplitFullDirectoryIndexParentAndGrowRoot},
      {"oofs.split_full_object_parent_and_grow_root",
       SplitFullObjectIndexParentAndGrowRoot},
      {"oofs.create_split_indexes_recover_at_journal_boundaries",
       CreateSplitIndexesRecoverAtomicallyAtJournalBoundaries},
      {"oofs.write_resize_and_reopen_file", WriteResizeAndReopenFile},
      {"oofs.mutation_requires_caller_workspace",
       MutationRequiresCallerWorkspace},
      {"oofs.write_across_blocks_and_resize", WriteAcrossBlocksAndResize},
      {"oofs.journaled_bitmap_groups", AllocatorUsesJournaledBitmapGroups},
      {"oofs.create_missing_bitmap_group_and_reopen",
       CreateMissingBitmapGroupAndReopen},
      {"oofs.reject_second_new_bitmap_group_atomically",
       RejectSecondMissingGroupWithoutPublishing},
      {"oofs.bitmap_index_root_split_on_group_create",
       SplitFullBitmapIndexWhenCreatingGroup},
      {"oofs.bitmap_index_parent_split_on_group_create",
       SplitFullBitmapIndexParentWhenCreatingGroup},
      {"oofs.journal_recovery_flush_boundaries",
       JournalRecoveryAtCommitFlushBoundaries},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
