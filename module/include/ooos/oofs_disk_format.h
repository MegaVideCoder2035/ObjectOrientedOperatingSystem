#ifndef OOOS_MODULE_OOFS_DISK_FORMAT_H_
#define OOOS_MODULE_OOFS_DISK_FORMAT_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint32_t kOofsV1FilesystemBlockBytes = 4096;
constexpr uint64_t kOofsV1RootCatalogBlock = 18;
constexpr uint64_t kOofsV1FirstTreePageBlock = 19;
constexpr uint32_t kOofsV1RootCatalogHeaderBytes = 64;
constexpr uint32_t kOofsV1BtreePageHeaderBytes = 40;
constexpr uint32_t kOofsV1ObjectValueBytes = 48;
constexpr uint32_t kOofsV1DirectoryKeyBytes = 40;
constexpr uint32_t kOofsV1DirectoryValueBytes = 8;
constexpr uint32_t kOofsV1ExtentKeyBytes = 16;
constexpr uint32_t kOofsV1ExtentValueBytes = 16;
constexpr uint32_t kOofsV1ExtentLeafCapacity =
    (kOofsV1FilesystemBlockBytes - kOofsV1BtreePageHeaderBytes) /
    (kOofsV1ExtentKeyBytes + kOofsV1ExtentValueBytes);
constexpr uint32_t kOofsV1BitmapKeyBytes = 8;
constexpr uint32_t kOofsV1BitmapValueBytes = 8;
constexpr uint32_t kOofsV1BitmapIndexCapacity =
    (kOofsV1FilesystemBlockBytes - kOofsV1BtreePageHeaderBytes) /
    (kOofsV1BitmapKeyBytes + kOofsV1BitmapValueBytes);
constexpr uint32_t kOofsV1BitmapHeaderBytes = 16;
constexpr uint32_t kOofsV1BitmapPayloadBytes =
    kOofsV1FilesystemBlockBytes - kOofsV1BitmapHeaderBytes;
constexpr uint64_t kOofsV1BitmapGroupBlocks =
    static_cast<uint64_t>(kOofsV1BitmapPayloadBytes) * 8;
constexpr uint64_t kOofsV1MaximumMutableFileBlocks =
    static_cast<uint64_t>(kOofsV1ExtentLeafCapacity) *
    kOofsV1BitmapGroupBlocks;
constexpr uint64_t kOofsV1MaximumMutableFileBytes =
    kOofsV1MaximumMutableFileBlocks * kOofsV1FilesystemBlockBytes;
constexpr uint32_t kOofsV1JournalMaximumImages = 14;
constexpr uint32_t kOofsV1MaximumTreeLevel = 63;
constexpr uint32_t kOofsV1MaximumTreeDepth = kOofsV1MaximumTreeLevel + 1;

enum class OofsV1TreeKind : uint8_t {
  kObject = 1,
  kDirectory = 2,
  kExtent = 3,
  kField = 4,
  kBitmap = 5,
  kReceipt = 6,
};

enum class OofsDiskStatus {
  kOk,
  kInvalidArgument,
  kMalformed,
  kUnsupported,
  kOutOfRange,
  kNotFound,
};

struct OofsV1SuperblockView {
  uint64_t volume_block_count;
  uint8_t volume_id[16];
  uint64_t format_generation;
  uint64_t feature_bits;
};

struct OofsV1RootCatalogView {
  uint64_t generation;
  uint64_t object_root;
  uint64_t directory_root;
  uint64_t extent_root;
  uint64_t field_root;
  uint64_t allocation_bitmap_root;
  uint64_t receipt_root;
};

struct OofsV1BtreePageView {
  OofsV1TreeKind kind;
  uint8_t level;
  uint16_t entry_count;
  uint16_t key_bytes;
  uint16_t value_bytes;
  uint64_t generation;
  uint64_t right_sibling;
  uint64_t first_child;
  const uint8_t* entries;
  uint32_t entry_stride;
};

struct OofsV1ObjectView {
  uint8_t kind;
  uint64_t revision;
  uint64_t parent_id;
  uint64_t logical_size;
};

struct OofsV1DirectoryKeyView {
  uint64_t parent_id;
  const uint8_t* name;
  uint8_t name_length;
};

struct OofsV1ExtentView {
  uint64_t object_id;
  uint64_t logical_offset;
  uint64_t logical_bytes;
  uint64_t physical_start_block;
  uint32_t block_count;
  uint32_t valid_bytes_in_final_block;
};

struct OofsV1BitmapView {
  uint64_t group_index;
  const uint8_t* bits;
};

struct OofsV1JournalView {
  bool committed;
  uint64_t sequence;
  uint16_t image_count;
  uint64_t home_blocks[kOofsV1JournalMaximumImages];
};

OofsDiskStatus DecodeOofsV1Superblock(
    const uint8_t* block, OofsV1SuperblockView* superblock);
OofsDiskStatus ValidateOofsV1SuperblockPair(
    const uint8_t* first, const uint8_t* second,
    OofsV1SuperblockView* superblock);
OofsDiskStatus DecodeOofsV1RootCatalog(
    const uint8_t* block, uint64_t volume_block_count,
    OofsV1RootCatalogView* catalog);
OofsDiskStatus DecodeOofsV1Journal(
    const uint8_t* header_block, const uint8_t* marker_block,
    uint64_t volume_block_count, OofsV1JournalView* journal);
OofsDiskStatus FindOofsV1JournalImage(
    const OofsV1JournalView& journal, uint64_t home_block,
    uint64_t* journal_image_block);
OofsDiskStatus DecodeOofsV1BtreePage(
    const uint8_t* block, uint64_t page_block, uint64_t volume_block_count,
    uint64_t catalog_generation, OofsV1TreeKind expected_kind,
    OofsV1BtreePageView* page);
OofsDiskStatus DecodeOofsV1ObjectValue(
    uint64_t object_id, const uint8_t* value, OofsV1ObjectView* object);
OofsDiskStatus DecodeOofsV1DirectoryKey(
    const uint8_t* key, OofsV1DirectoryKeyView* directory_key);
OofsDiskStatus DecodeOofsV1ExtentValue(
    const uint8_t* value, uint64_t volume_block_count,
    OofsV1ExtentView* extent);
OofsDiskStatus DecodeOofsV1ExtentRecord(
    const uint8_t* key, const uint8_t* value, uint64_t volume_block_count,
    OofsV1ExtentView* extent);
OofsDiskStatus DecodeOofsV1BitmapBlock(const uint8_t* block,
                                       uint64_t expected_group_index,
                                       OofsV1BitmapView* bitmap);

}  // namespace ooos::module

#endif  // OOOS_MODULE_OOFS_DISK_FORMAT_H_
