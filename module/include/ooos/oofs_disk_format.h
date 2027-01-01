#ifndef OOOS_MODULE_OOFS_DISK_FORMAT_H_
#define OOOS_MODULE_OOFS_DISK_FORMAT_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint32_t kOofsV2FilesystemBlockBytes = 4096;
constexpr uint16_t kOofsV2FormatVersion = 2;
constexpr uint64_t kOofsV2RootCatalogBlock = 18;
constexpr uint64_t kOofsV2FirstTreePageBlock = 19;
constexpr uint32_t kOofsV2RootCatalogHeaderBytes = 64;
constexpr uint32_t kOofsV2BtreePageHeaderBytes = 40;
constexpr uint32_t kOofsV2ObjectInlineMetadataBytes = 32;
constexpr uint32_t kOofsV2ObjectValueBytes = 80;
constexpr uint32_t kOofsV2DirectoryKeyBytes = 40;
constexpr uint32_t kOofsV2DirectoryValueBytes = 8;
constexpr uint32_t kOofsV2ExtentKeyBytes = 16;
constexpr uint32_t kOofsV2ExtentValueBytes = 16;
constexpr uint32_t kOofsV2ExtentLeafCapacity =
    (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) /
    (kOofsV2ExtentKeyBytes + kOofsV2ExtentValueBytes);
constexpr uint32_t kOofsV2BitmapKeyBytes = 8;
constexpr uint32_t kOofsV2BitmapValueBytes = 8;
constexpr uint32_t kOofsV2ReceiptKeyBytes = 16;
constexpr uint32_t kOofsV2ReceiptFingerprintBytes = 16;
constexpr uint32_t kOofsV2ReceiptValueBytes =
    kOofsV2ReceiptFingerprintBytes + sizeof(uint8_t) + sizeof(uint64_t);
constexpr uint64_t kOofsV2ReceiptLeafBlock = 21;
constexpr uint64_t kOofsV2ReceiptRightLeafBlock = 22;
constexpr uint64_t kOofsV2ReceiptRootBlock = 23;
constexpr uint64_t kOofsV2FirstDynamicBlock = 24;
constexpr uint64_t kOofsV2MinimumBlockCount =
    kOofsV2FirstDynamicBlock + 2;
constexpr uint32_t kOofsV2ReceiptLeafCapacity =
    (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) /
    (kOofsV2ReceiptKeyBytes + kOofsV2ReceiptValueBytes);
constexpr uint32_t kOofsV2BitmapIndexCapacity =
    (kOofsV2FilesystemBlockBytes - kOofsV2BtreePageHeaderBytes) /
    (kOofsV2BitmapKeyBytes + kOofsV2BitmapValueBytes);
constexpr uint32_t kOofsV2BitmapHeaderBytes = 16;
constexpr uint32_t kOofsV2BitmapPayloadBytes =
    kOofsV2FilesystemBlockBytes - kOofsV2BitmapHeaderBytes;
constexpr uint64_t kOofsV2BitmapGroupBlocks =
    static_cast<uint64_t>(kOofsV2BitmapPayloadBytes) * 8;
constexpr uint64_t kOofsV2MaximumMutableFileBlocks =
    static_cast<uint64_t>(kOofsV2ExtentLeafCapacity) *
    kOofsV2BitmapGroupBlocks;
constexpr uint64_t kOofsV2MaximumMutableFileBytes =
    kOofsV2MaximumMutableFileBlocks * kOofsV2FilesystemBlockBytes;
constexpr uint32_t kOofsV2JournalMaximumImages = 14;
constexpr uint32_t kOofsV2MaximumTreeLevel = 63;
constexpr uint32_t kOofsV2MaximumTreeDepth = kOofsV2MaximumTreeLevel + 1;

enum class OofsV2TreeKind : uint8_t {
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

struct OofsV2SuperblockView {
  uint64_t volume_block_count;
  uint8_t volume_id[16];
  uint64_t format_generation;
  uint64_t feature_bits;
};

struct OofsV2RootCatalogView {
  uint64_t generation;
  uint64_t object_root;
  uint64_t directory_root;
  uint64_t extent_root;
  uint64_t field_root;
  uint64_t allocation_bitmap_root;
  uint64_t receipt_root;
};

struct OofsV2BtreePageView {
  OofsV2TreeKind kind;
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

struct OofsV2ObjectView {
  uint8_t kind;
  uint64_t revision;
  uint64_t parent_id;
  uint64_t logical_size;
  uint64_t metadata_size;
  uint8_t inline_metadata_length;
  const uint8_t* inline_metadata;
};

struct OofsV2DirectoryKeyView {
  uint64_t parent_id;
  const uint8_t* name;
  uint8_t name_length;
};

struct OofsV2ExtentView {
  uint64_t object_id;
  uint64_t logical_offset;
  uint64_t logical_bytes;
  uint64_t physical_start_block;
  uint32_t block_count;
  uint32_t valid_bytes_in_final_block;
};

struct OofsV2BitmapView {
  uint64_t group_index;
  const uint8_t* bits;
};

struct OofsV2JournalView {
  bool committed;
  uint64_t sequence;
  uint16_t image_count;
  uint64_t home_blocks[kOofsV2JournalMaximumImages];
};

OofsDiskStatus DecodeOofsV2Superblock(
    const uint8_t* block, OofsV2SuperblockView* superblock);
OofsDiskStatus ValidateOofsV2SuperblockPair(
    const uint8_t* first, const uint8_t* second,
    OofsV2SuperblockView* superblock);
OofsDiskStatus DecodeOofsV2RootCatalog(
    const uint8_t* block, uint64_t volume_block_count,
    OofsV2RootCatalogView* catalog);
OofsDiskStatus DecodeOofsV2Journal(
    const uint8_t* header_block, const uint8_t* marker_block,
    uint64_t volume_block_count, OofsV2JournalView* journal);
OofsDiskStatus FindOofsV2JournalImage(
    const OofsV2JournalView& journal, uint64_t home_block,
    uint64_t* journal_image_block);
OofsDiskStatus DecodeOofsV2BtreePage(
    const uint8_t* block, uint64_t page_block, uint64_t volume_block_count,
    uint64_t catalog_generation, OofsV2TreeKind expected_kind,
    OofsV2BtreePageView* page);
OofsDiskStatus DecodeOofsV2ObjectValue(
    uint64_t object_id, const uint8_t* value, OofsV2ObjectView* object);
OofsDiskStatus DecodeOofsV2DirectoryKey(
    const uint8_t* key, OofsV2DirectoryKeyView* directory_key);
OofsDiskStatus DecodeOofsV2ExtentValue(
    const uint8_t* value, uint64_t volume_block_count,
    OofsV2ExtentView* extent);
OofsDiskStatus DecodeOofsV2ExtentRecord(
    const uint8_t* key, const uint8_t* value, uint64_t volume_block_count,
    OofsV2ExtentView* extent);
OofsDiskStatus DecodeOofsV2BitmapBlock(const uint8_t* block,
                                       uint64_t expected_group_index,
                                       OofsV2BitmapView* bitmap);

}  // namespace ooos::module

#endif  // OOOS_MODULE_OOFS_DISK_FORMAT_H_
