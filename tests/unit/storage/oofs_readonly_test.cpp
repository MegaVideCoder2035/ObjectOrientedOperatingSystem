#include <array>
#include <cstdint>
#include <cstdlib>
#include <map>

#include "ooos/oofs_readonly.h"
#include "ooos/oofs_volume.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

using namespace ooos::module;

constexpr uint32_t kBlockBytes = kOofsV1FilesystemBlockBytes;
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

void BuildPageHeader(uint8_t* block, OofsV1TreeKind kind, uint16_t count,
                     uint16_t key_bytes, uint16_t value_bytes) {
  block[0] = 'O'; block[1] = 'O'; block[2] = 'B'; block[3] = 'T';
  ooos::wire::Write16(block + 4, 1);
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
  const uint8_t magic[8] = {'O', 'O', 'F', 'S', 'v', '1', 0, 0};
  for (uint32_t i = 0; i < sizeof(magic); ++i) superblock[i] = magic[i];
  ooos::wire::Write32(superblock + 8, 1);
  ooos::wire::Write32(superblock + 12, kBlockBytes);
  ooos::wire::Write64(superblock + 16, block_count);
  superblock[24] = 0x42;
  ooos::wire::Write64(superblock + 40, 1);
  ooos::wire::Write64(superblock + 56, kOofsV1RootCatalogBlock);
  ooos::wire::Write64(superblock + 64, 1);
  for (uint32_t i = 0; i < kBlockBytes; ++i) g_image[1][i] = superblock[i];

  uint8_t* catalog = g_image[kOofsV1RootCatalogBlock];
  catalog[0] = 'O'; catalog[1] = 'O'; catalog[2] = 'R'; catalog[3] = 'C';
  ooos::wire::Write16(catalog + 4, 1);
  ooos::wire::Write16(catalog + 6, kOofsV1RootCatalogHeaderBytes);
  ooos::wire::Write64(catalog + 8, 1);
  ooos::wire::Write64(catalog + 16, 19);
  ooos::wire::Write64(catalog + 24, 20);
  ooos::wire::Write64(catalog + 32, 21);
  ooos::wire::Write64(catalog + 48, 22);

  uint8_t* objects = g_image[19];
  BuildPageHeader(objects, OofsV1TreeKind::kObject, 2, 8,
                  kOofsV1ObjectValueBytes);
  uint8_t* root = objects + kOofsV1BtreePageHeaderBytes;
  ooos::wire::Write64(root, 1);
  root[8] = 1;
  ooos::wire::Write64(root + 16, 1);
  ooos::wire::Write64(root + 56, 2);
  root[64] = 2;
  ooos::wire::Write64(root + 72, 1);
  ooos::wire::Write64(root + 80, 1);
  ooos::wire::Write64(root + 88, 10);

  uint8_t* directory = g_image[20];
  BuildPageHeader(directory, OofsV1TreeKind::kDirectory, 1,
                  kOofsV1DirectoryKeyBytes, kOofsV1DirectoryValueBytes);
  uint8_t* directory_entry = directory + kOofsV1BtreePageHeaderBytes;
  ooos::wire::Write64(directory_entry, 1);
  directory_entry[8] = 4;
  directory_entry[9] = 'n'; directory_entry[10] = 'o';
  directory_entry[11] = 't'; directory_entry[12] = 'e';
  ooos::wire::Write64(directory_entry + kOofsV1DirectoryKeyBytes, 2);

  uint8_t* extents = g_image[21];
  BuildPageHeader(extents, OofsV1TreeKind::kExtent, 1,
                  kOofsV1ExtentKeyBytes, kOofsV1ExtentValueBytes);
  uint8_t* extent = extents + kOofsV1BtreePageHeaderBytes;
  ooos::wire::Write64(extent, 2);
  ooos::wire::Write64(extent + 8, 0);
  const uint64_t data_block =
      block_count > kOofsV1BitmapGroupBlocks ? 25 : 24;
  ooos::wire::Write64(extent + kOofsV1ExtentKeyBytes, data_block);
  ooos::wire::Write32(extent + kOofsV1ExtentKeyBytes + 8, 1);
  ooos::wire::Write32(extent + kOofsV1ExtentKeyBytes + 12, 10);
  const uint8_t contents[] = "hello OOOS";
  for (uint32_t i = 0; i < sizeof(contents) - 1; ++i)
    if (data_block < kBlockCount)
      g_image[data_block][i] = contents[i];
    else
      g_extra_blocks[data_block][i] = contents[i];

  uint8_t* bitmap_index = g_image[22];
  BuildPageHeader(bitmap_index, OofsV1TreeKind::kBitmap, 1,
                  kOofsV1BitmapKeyBytes, kOofsV1BitmapValueBytes);
  const bool multiple_groups = block_count > kOofsV1BitmapGroupBlocks;
  const uint16_t groups = multiple_groups ? 2 : 1;
  ooos::wire::Write16(bitmap_index + 8, groups);
  ooos::wire::Write64(bitmap_index + kOofsV1BtreePageHeaderBytes, 0);
  ooos::wire::Write64(bitmap_index + kOofsV1BtreePageHeaderBytes + 8, 23);
  if (multiple_groups) {
    ooos::wire::Write64(bitmap_index + kOofsV1BtreePageHeaderBytes + 16, 1);
    ooos::wire::Write64(bitmap_index + kOofsV1BtreePageHeaderBytes + 24, 24);
  }
  uint8_t* bitmap = g_image[23];
  bitmap[0] = 'O'; bitmap[1] = 'O'; bitmap[2] = 'B'; bitmap[3] = 'M';
  ooos::wire::Write16(bitmap + 4, 1);
  ooos::wire::Write16(bitmap + 6, kOofsV1BitmapHeaderBytes);
  ooos::wire::Write64(bitmap + 8, 0);
  const uint64_t group_zero_end =
      multiple_groups ? kOofsV1BitmapGroupBlocks : 25;
  for (uint64_t block = 0; block < group_zero_end; ++block)
    bitmap[kOofsV1BitmapHeaderBytes + block / 8] |=
        static_cast<uint8_t>(1u << (block % 8));
  if (multiple_groups) {
    uint8_t* second_bitmap = g_image[24];
    second_bitmap[0] = 'O'; second_bitmap[1] = 'O';
    second_bitmap[2] = 'B'; second_bitmap[3] = 'M';
    ooos::wire::Write16(second_bitmap + 4, 1);
    ooos::wire::Write16(second_bitmap + 6,
                        kOofsV1BitmapHeaderBytes);
    ooos::wire::Write64(second_bitmap + 8, 1);
  }
}

void RemoveSecondBitmapIndexEntry() {
  uint8_t* index = g_image[22];
  ooos::wire::Write16(index + 8, 1);
  for (uint32_t byte = kOofsV1BtreePageHeaderBytes +
                       kOofsV1BitmapKeyBytes + kOofsV1BitmapValueBytes;
       byte < kBlockBytes; ++byte) {
    index[byte] = 0;
  }
}

uint64_t BuildFullBitmapIndexWithMissingNextGroup() {
  const uint64_t indexed_group_count = kOofsV1BitmapIndexCapacity;
  const uint64_t block_count =
      (indexed_group_count + 1) * kOofsV1BitmapGroupBlocks + 10;
  BuildImage(block_count);
  uint8_t* index = g_image[22];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) index[byte] = 0;
  BuildPageHeader(index, OofsV1TreeKind::kBitmap,
                  kOofsV1BitmapIndexCapacity, kOofsV1BitmapKeyBytes,
                  kOofsV1BitmapValueBytes);
  for (uint64_t group = 0; group < indexed_group_count; ++group) {
    const uint64_t bitmap_block =
        group == 0 ? 23 : group * kOofsV1BitmapGroupBlocks;
    uint8_t* bitmap =
        group == 0 ? g_image[23] : ExtraImageBlock(bitmap_block);
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) bitmap[byte] = 0;
    bitmap[0] = 'O'; bitmap[1] = 'O'; bitmap[2] = 'B'; bitmap[3] = 'M';
    ooos::wire::Write16(bitmap + 4, 1);
    ooos::wire::Write16(bitmap + 6, kOofsV1BitmapHeaderBytes);
    ooos::wire::Write64(bitmap + 8, group);
    for (uint32_t byte = kOofsV1BitmapHeaderBytes; byte < kBlockBytes; ++byte)
      bitmap[byte] = 0xFF;
    uint8_t* entry = index + kOofsV1BtreePageHeaderBytes +
                     group * (kOofsV1BitmapKeyBytes +
                              kOofsV1BitmapValueBytes);
    ooos::wire::Write64(entry, group);
    ooos::wire::Write64(entry + kOofsV1BitmapKeyBytes, bitmap_block);
  }
  return block_count;
}

uint64_t BuildFullBitmapIndexUnderFullInternalRoot() {
  const uint64_t indexed_group_count = kOofsV1BitmapIndexCapacity;
  const uint64_t block_count =
      (indexed_group_count + 1) * kOofsV1BitmapGroupBlocks + 10;
  BuildImage(block_count);
  uint8_t* root = g_image[22];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV1TreeKind::kBitmap,
                  kOofsV1BitmapIndexCapacity, kOofsV1BitmapKeyBytes, 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, 30);
  for (uint32_t index = 0; index < kOofsV1BitmapIndexCapacity; ++index) {
    uint8_t* separator =
        root + kOofsV1BtreePageHeaderBytes +
        index * (kOofsV1BitmapKeyBytes + sizeof(uint64_t));
    ooos::wire::Write64(separator, 1000 + index);
    ooos::wire::Write64(separator + kOofsV1BitmapKeyBytes, 31 + index);
  }
  uint8_t* leaf = g_image[30];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) leaf[byte] = 0;
  BuildPageHeader(leaf, OofsV1TreeKind::kBitmap,
                  kOofsV1BitmapIndexCapacity, kOofsV1BitmapKeyBytes,
                  kOofsV1BitmapValueBytes);
  for (uint64_t group = 0; group < indexed_group_count; ++group) {
    const uint64_t bitmap_block =
        group == 0 ? 23 : group * kOofsV1BitmapGroupBlocks;
    uint8_t* bitmap =
        group == 0 ? g_image[23] : ExtraImageBlock(bitmap_block);
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) bitmap[byte] = 0;
    bitmap[0] = 'O'; bitmap[1] = 'O'; bitmap[2] = 'B'; bitmap[3] = 'M';
    ooos::wire::Write16(bitmap + 4, 1);
    ooos::wire::Write16(bitmap + 6, kOofsV1BitmapHeaderBytes);
    ooos::wire::Write64(bitmap + 8, group);
    for (uint32_t byte = kOofsV1BitmapHeaderBytes; byte < kBlockBytes; ++byte)
      bitmap[byte] = 0xFF;
    uint8_t* entry = leaf + kOofsV1BtreePageHeaderBytes +
                     group * (kOofsV1BitmapKeyBytes +
                              kOofsV1BitmapValueBytes);
    ooos::wire::Write64(entry, group);
    ooos::wire::Write64(entry + kOofsV1BitmapKeyBytes, bitmap_block);
  }
  return block_count;
}

void BuildTwoLevelObjectTree() {
  uint8_t root_object[kOofsV1ObjectValueBytes + sizeof(uint64_t)]{};
  uint8_t file_object[kOofsV1ObjectValueBytes + sizeof(uint64_t)]{};
  const uint8_t* existing_entries =
      g_image[19] + kOofsV1BtreePageHeaderBytes;
  for (uint32_t byte = 0; byte < sizeof(root_object); ++byte) {
    root_object[byte] = existing_entries[byte];
    file_object[byte] = existing_entries[sizeof(root_object) + byte];
  }

  uint8_t* root = g_image[19];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV1TreeKind::kObject, 1, sizeof(uint64_t), 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, 25);
  uint8_t* separator = root + kOofsV1BtreePageHeaderBytes;
  ooos::wire::Write64(separator, 2);
  ooos::wire::Write64(separator + sizeof(uint64_t), 26);

  uint8_t* left = g_image[25];
  BuildPageHeader(left, OofsV1TreeKind::kObject, 1, sizeof(uint64_t),
                  kOofsV1ObjectValueBytes);
  ooos::wire::Write64(left + 24, 26);
  uint8_t* left_entry = left + kOofsV1BtreePageHeaderBytes;
  for (uint32_t byte = 0; byte < sizeof(root_object); ++byte)
    left_entry[byte] = root_object[byte];

  uint8_t* right = g_image[26];
  BuildPageHeader(right, OofsV1TreeKind::kObject, 1, sizeof(uint64_t),
                  kOofsV1ObjectValueBytes);
  uint8_t* right_entry = right + kOofsV1BtreePageHeaderBytes;
  for (uint32_t byte = 0; byte < sizeof(file_object); ++byte)
    right_entry[byte] = file_object[byte];
}

void FillExtentRootLeaf() {
  uint8_t* file_record =
      g_image[19] + kOofsV1BtreePageHeaderBytes +
      (sizeof(uint64_t) + kOofsV1ObjectValueBytes) + sizeof(uint64_t);
  ooos::wire::Write64(file_record + 24, 0);
  uint8_t* page = g_image[21];
  BuildPageHeader(page, OofsV1TreeKind::kExtent,
                  kOofsV1ExtentLeafCapacity, kOofsV1ExtentKeyBytes,
                  kOofsV1ExtentValueBytes);
  uint8_t* entry = page + kOofsV1BtreePageHeaderBytes;
  for (uint32_t index = 0; index < kOofsV1ExtentLeafCapacity; ++index) {
    uint8_t* key = entry + index *
        (kOofsV1ExtentKeyBytes + kOofsV1ExtentValueBytes);
    ooos::wire::Write64(key, 10 + index);
    ooos::wire::Write64(key + 8, 0);
    ooos::wire::Write64(key + kOofsV1ExtentKeyBytes, 30);
    ooos::wire::Write32(key + kOofsV1ExtentKeyBytes + 8, 1);
    ooos::wire::Write32(key + kOofsV1ExtentKeyBytes + 12, 1);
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
                (kOofsV1FilesystemBlockBytes -
                 kOofsV1BtreePageHeaderBytes) /
                (kOofsV1ExtentKeyBytes + sizeof(uint64_t)))
          : 1;
  uint8_t* root = g_image[21];
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) root[byte] = 0;
  BuildPageHeader(root, OofsV1TreeKind::kExtent, parent_count,
                  kOofsV1ExtentKeyBytes, 0);
  root[7] = 1;
  ooos::wire::Write64(root + 32, 40);
  for (uint32_t index = 0; index < parent_count; ++index) {
    uint8_t* separator = root + kOofsV1BtreePageHeaderBytes +
                         index * (kOofsV1ExtentKeyBytes + sizeof(uint64_t));
    ooos::wire::Write64(separator, 1000 + index);
    ooos::wire::Write64(separator + 8, 0);
    ooos::wire::Write64(separator + kOofsV1ExtentKeyBytes, 41 + index);
  }
  uint8_t* leaf = ExtraImageBlock(40);
  for (uint32_t byte = 0; byte < kBlockBytes; ++byte) leaf[byte] = 0;
  uint8_t* file_record =
      g_image[19] + kOofsV1BtreePageHeaderBytes +
      (sizeof(uint64_t) + kOofsV1ObjectValueBytes) + sizeof(uint64_t);
  ooos::wire::Write64(file_record + 24, 0);
  BuildPageHeader(leaf, OofsV1TreeKind::kExtent,
                  kOofsV1ExtentLeafCapacity, kOofsV1ExtentKeyBytes,
                  kOofsV1ExtentValueBytes);
  for (uint32_t index = 0; index < kOofsV1ExtentLeafCapacity; ++index) {
    uint8_t* entry = leaf + kOofsV1BtreePageHeaderBytes +
                     index * (kOofsV1ExtentKeyBytes +
                              kOofsV1ExtentValueBytes);
    ooos::wire::Write64(entry, 10 + index);
    ooos::wire::Write64(entry + 8, 0);
    ooos::wire::Write64(entry + kOofsV1ExtentKeyBytes, 400);
    ooos::wire::Write32(entry + kOofsV1ExtentKeyBytes + 8, 1);
    ooos::wire::Write32(entry + kOofsV1ExtentKeyBytes + 12, 1);
  }
  for (uint32_t index = 0; index <= parent_count; ++index) {
    const uint64_t child_block = 40 + index;
    g_image[23][kOofsV1BitmapHeaderBytes + child_block / 8] |=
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
  OOOS_CHECK(root_block >= kOofsV1FirstTreePageBlock);
  OofsV1BtreePageView root{};
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[root_block], root_block, kBlockCount, 2,
                 OofsV1TreeKind::kExtent, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 1 && root.entry_count == 1 &&
             root.first_child == 21);
  const uint8_t* root_separator = root.entries;
  const uint64_t right_leaf_block =
      ooos::wire::Read64(root_separator + kOofsV1ExtentKeyBytes);
  OOOS_CHECK(right_leaf_block != 0);
  OofsV1BtreePageView left{};
  OofsV1BtreePageView right{};
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[21], 21, kBlockCount, 2,
                 OofsV1TreeKind::kExtent, &left) == OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[right_leaf_block], right_leaf_block, kBlockCount, 2,
                 OofsV1TreeKind::kExtent, &right) == OofsDiskStatus::kOk);
  OOOS_CHECK(left.right_sibling == right_leaf_block &&
             left.entry_count + right.entry_count ==
                 kOofsV1ExtentLeafCapacity + 1);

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
  OofsV1BtreePageView root{};
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[21], 21, g_active_block_count, 2,
                 OofsV1TreeKind::kExtent, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 1 && root.entry_count == 2 &&
             root.first_child == 40);
  OOOS_CHECK(ooos::wire::Read64(root.entries) > 2 &&
             ooos::wire::Read64(root.entries) < 1000);
  OOOS_CHECK(ooos::wire::Read64(root.entries + kOofsV1ExtentKeyBytes) != 0);
  OOOS_CHECK(ooos::wire::Read64(
                 root.entries + kOofsV1ExtentKeyBytes +
                     kOofsV1ExtentKeyBytes + sizeof(uint64_t)) ==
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
  OofsV1BtreePageView root{};
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[root_block], root_block, g_active_block_count, 2,
                 OofsV1TreeKind::kExtent, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 2 && root.entry_count == 1 &&
             root.first_child == 21);
  const uint64_t right_internal_block =
      ooos::wire::Read64(root.entries + kOofsV1ExtentKeyBytes);
  OofsV1BtreePageView left_internal{};
  OofsV1BtreePageView right_internal{};
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[21], 21, g_active_block_count, 2,
                 OofsV1TreeKind::kExtent, &left_internal) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 ImageBlock(right_internal_block),
                 right_internal_block, g_active_block_count, 2,
                 OofsV1TreeKind::kExtent, &right_internal) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(left_internal.level == 1 && right_internal.level == 1 &&
             left_internal.entry_count <
                 (kOofsV1FilesystemBlockBytes -
                  kOofsV1BtreePageHeaderBytes) /
                     (kOofsV1ExtentKeyBytes + sizeof(uint64_t)) &&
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
  OOOS_CHECK(restarted.CreateFile(directory_id, file_name, sizeof(file_name),
                                  &file_id, &file_revision) ==
             OofsVolumeStatus::kOk);
  OofsVolume second_restart;
  second_restart.SetMutationWorkspace(MutationWorkspace());
  OOOS_CHECK(second_restart.Mount(ReadImage, WriteImage, FlushImage, nullptr,
                                  0, kBlockCount, kBlockBytes, 0,
                                  kBlockCount) == OofsVolumeStatus::kOk);
  OOOS_CHECK(second_restart.Lookup(directory_id, file_name, sizeof(file_name),
                                   &entry) == OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == file_id && entry.kind == 2);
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
  OOOS_CHECK(reopened.Resize(2, kOofsV1MaximumMutableFileBytes + 1, revision,
                             &revision, &logical_size) ==
             OofsVolumeStatus::kTransactionTooLarge);
  OOOS_CHECK(reopened.Resize(2, 0, revision, &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 6 && logical_size == 0);
  return 0;
}

int AllocatorUsesJournaledBitmapGroups() {
  const uint64_t block_count = kOofsV1BitmapGroupBlocks + 10;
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
  const uint64_t allocated_block = kOofsV1BitmapGroupBlocks;
  const auto data = g_extra_blocks.find(allocated_block);
  OOOS_CHECK(data != g_extra_blocks.end() && (*data).second[0] == 'H');
  OOOS_CHECK((g_image[24][kOofsV1BitmapHeaderBytes] & 1u) != 0);
  OOOS_CHECK((g_image[23][kOofsV1BitmapHeaderBytes + 25 / 8] &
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
  const uint64_t block_count = kOofsV1BitmapGroupBlocks + 10;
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

  const uint64_t group_start = kOofsV1BitmapGroupBlocks;
  const auto bitmap = g_extra_blocks.find(group_start);
  const auto data = g_extra_blocks.find(group_start + 1);
  OOOS_CHECK(bitmap != g_extra_blocks.end() && data != g_extra_blocks.end());
  OOOS_CHECK((*bitmap).second[0] == 'O' && (*bitmap).second[3] == 'M');
  OOOS_CHECK(((*bitmap).second[kOofsV1BitmapHeaderBytes] & 0x03u) == 0x03u);
  OOOS_CHECK((*data).second[0] == 'H');
  OofsV1BtreePageView index{};
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[22], 22, block_count, 2,
                 OofsV1TreeKind::kBitmap, &index) == OofsDiskStatus::kOk);
  OOOS_CHECK(index.entry_count == 2 &&
             ooos::wire::Read64(index.entries + kOofsV1BitmapKeyBytes) == 23 &&
             ooos::wire::Read64(index.entries + kOofsV1BitmapKeyBytes +
                                kOofsV1BitmapKeyBytes) == 1 &&
             ooos::wire::Read64(index.entries + kOofsV1BitmapKeyBytes * 2 +
                                kOofsV1BitmapKeyBytes) == group_start);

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
  const uint64_t block_count = 2 * kOofsV1BitmapGroupBlocks + 10;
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
      2 * kOofsV1BitmapGroupBlocks * kOofsV1FilesystemBlockBytes;
  OOOS_CHECK(volume.Resize(2, requested_size, 1, &revision, &logical_size) ==
             OofsVolumeStatus::kTransactionTooLarge);
  OOOS_CHECK(ooos::wire::Read64(g_image[18] + 8) == 1);
  OOOS_CHECK(g_image[17][0] == 0);
  OOOS_CHECK(g_extra_blocks.find(kOofsV1BitmapGroupBlocks) ==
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
  const uint64_t new_group = kOofsV1BitmapIndexCapacity;
  const uint64_t group_start = new_group * kOofsV1BitmapGroupBlocks;
  const auto bitmap = g_extra_blocks.find(group_start);
  const auto data = g_extra_blocks.find(group_start + 3);
  OOOS_CHECK(bitmap != g_extra_blocks.end() && data != g_extra_blocks.end());
  OOOS_CHECK((*data).second[0] == 'H');
  OOOS_CHECK(((*bitmap).second[kOofsV1BitmapHeaderBytes] & 0x0Fu) == 0x0Fu);

  const uint64_t root_block = ooos::wire::Read64(g_image[18] + 48);
  OOOS_CHECK(root_block == group_start + 2);
  OofsV1BtreePageView root{};
  OofsV1BtreePageView left{};
  OofsV1BtreePageView right{};
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 ImageBlock(root_block), root_block, block_count, 2,
                 OofsV1TreeKind::kBitmap, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 1 && root.entry_count == 1 && root.first_child == 22);
  const uint64_t right_block =
      ooos::wire::Read64(root.entries + kOofsV1BitmapKeyBytes);
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[22], 22, block_count, 2, OofsV1TreeKind::kBitmap,
                 &left) == OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 ImageBlock(right_block), right_block, block_count, 2,
                 OofsV1TreeKind::kBitmap, &right) == OofsDiskStatus::kOk);
  OOOS_CHECK(left.entry_count == (kOofsV1BitmapIndexCapacity + 1) / 2 &&
             right.entry_count == kOofsV1BitmapIndexCapacity + 1 -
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
      kOofsV1BitmapIndexCapacity * kOofsV1BitmapGroupBlocks;
  const auto bitmap = g_extra_blocks.find(group_start);
  const auto data = g_extra_blocks.find(group_start + 4);
  OOOS_CHECK(bitmap != g_extra_blocks.end() && data != g_extra_blocks.end());
  OOOS_CHECK((*data).second[0] == 'H');
  OOOS_CHECK(((*bitmap).second[kOofsV1BitmapHeaderBytes] & 0x1Fu) == 0x1Fu);
  const uint64_t root_block = ooos::wire::Read64(g_image[18] + 48);
  OOOS_CHECK(root_block == group_start + 3);
  OofsV1BtreePageView root{};
  OofsV1BtreePageView left_internal{};
  OofsV1BtreePageView right_internal{};
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 ImageBlock(root_block), root_block, block_count, 2,
                 OofsV1TreeKind::kBitmap, &root) == OofsDiskStatus::kOk);
  OOOS_CHECK(root.level == 2 && root.entry_count == 1 &&
             root.first_child == 22);
  const uint64_t right_internal_block =
      ooos::wire::Read64(root.entries + kOofsV1BitmapKeyBytes);
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 g_image[22], 22, block_count, 2,
                 OofsV1TreeKind::kBitmap, &left_internal) ==
             OofsDiskStatus::kOk);
  OOOS_CHECK(DecodeOofsV1BtreePage(
                 ImageBlock(right_internal_block), right_internal_block,
                 block_count, 2, OofsV1TreeKind::kBitmap, &right_internal) ==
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
      {"oofs.split_full_extent_root_leaf_and_reopen",
       SplitFullExtentRootLeafAndReadAfterRestart},
      {"oofs.split_full_extent_leaf_updates_parent",
       SplitFullExtentLeafAndPropagateIntoParent},
      {"oofs.split_full_extent_leaf_propagates_full_root",
       SplitFullExtentLeafAndPropagateThroughFullRoot},
      {"oofs.create_records_survive_remount",
       CreateDirectoryAndFileSurviveRemount},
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
