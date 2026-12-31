#ifndef OOOS_MODULE_OOFS_READONLY_H_
#define OOOS_MODULE_OOFS_READONLY_H_

#include <stdint.h>

#include "ooos/oofs_disk_format.h"

namespace ooos::module {

using OofsReadDeviceBlocks = bool (*)(void* context, uint64_t first_block,
                                     uint32_t block_count, uint8_t* output,
                                     uint32_t output_capacity);

enum class OofsReadOnlyStatus {
  kOk,
  kEnd,
  kInvalidArgument,
  kMalformed,
  kUnsupported,
  kOutOfRange,
  kNotFound,
  kIoError,
  kBufferTooSmall,
};

struct OofsReadOnlyEntry {
  uint8_t kind;
  uint64_t object_id;
  uint64_t revision;
  uint64_t logical_size;
  uint64_t metadata_size;
  uint8_t name_length;
  uint8_t name[kOofsV2DirectoryKeyBytes - 9];
};

struct OofsReadOnlyMountScratch {
  uint8_t first_superblock[kOofsV2FilesystemBlockBytes];
  uint8_t second_superblock[kOofsV2FilesystemBlockBytes];
};

// Bounded, read-only OOFS access over a synchronous block reader. The caller
// owns the block service connection and supplies one device-block read at a
// time. A volume object stores no pointers into caller buffers.
class OofsReadOnlyVolume {
 public:
  OofsReadOnlyVolume() = default;

  void SetMountScratch(OofsReadOnlyMountScratch* scratch) {
    mount_scratch_ = scratch;
  }

  OofsReadOnlyStatus Mount(OofsReadDeviceBlocks read_blocks, void* context,
                           uint64_t device_first_block,
                           uint64_t device_block_count,
                           uint32_t device_block_size,
                           uint64_t partition_first_block,
                           uint64_t partition_block_count);
  OofsReadOnlyStatus Lookup(uint64_t parent_id, const uint8_t* name,
                            uint8_t name_length, OofsReadOnlyEntry* entry);
  OofsReadOnlyStatus Enumerate(uint64_t parent_id, uint64_t cursor,
                               uint16_t maximum_entries,
                               OofsReadOnlyEntry* entries,
                               uint16_t entry_capacity,
                               uint16_t* entry_count,
                               uint64_t* next_cursor);
  OofsReadOnlyStatus ReadRange(uint64_t object_id, uint64_t offset,
                               uint8_t* output, uint32_t capacity,
                               uint32_t* bytes_read);
  OofsReadOnlyStatus ReadMetadata(uint64_t object_id, uint8_t* output,
                                  uint32_t capacity, uint32_t* bytes_read);
  OofsReadOnlyStatus MetadataInfo(uint64_t object_id, uint64_t* metadata_size,
                                  uint64_t* revision);

  bool mounted() const { return mounted_; }
  uint64_t volume_block_count() const { return volume_block_count_; }

 private:
  OofsReadOnlyStatus ReadDeviceBlock(uint64_t volume_block,
                                     bool apply_journal, uint8_t* output);
  OofsReadOnlyStatus ReadPage(uint64_t page_block, OofsV2TreeKind kind,
                              OofsV2BtreePageView* page);
  OofsReadOnlyStatus FindLeaf(uint64_t root, OofsV2TreeKind kind,
                              const uint8_t* key, uint16_t key_bytes,
                              uint64_t* leaf_block,
                              OofsV2BtreePageView* page);
  OofsReadOnlyStatus ReadObject(uint64_t object_id,
                                OofsV2ObjectView* object);
  OofsReadOnlyStatus ReadExtentStream(uint64_t stream_id,
                                      uint64_t stream_size, uint64_t offset,
                                      uint8_t* output, uint32_t capacity,
                                      uint32_t* bytes_read);
  int CompareKey(OofsV2TreeKind kind, const uint8_t* left,
                 const uint8_t* right) const;

  OofsReadDeviceBlocks read_blocks_ = nullptr;
  void* context_ = nullptr;
  uint64_t device_first_block_ = 0;
  uint64_t device_block_count_ = 0;
  uint64_t partition_first_block_ = 0;
  uint64_t partition_block_count_ = 0;
  uint32_t device_block_size_ = 0;
  uint32_t device_blocks_per_oofs_block_ = 0;
  uint64_t volume_block_count_ = 0;
  uint64_t catalog_generation_ = 0;
  OofsReadOnlyMountScratch* mount_scratch_ = nullptr;
  OofsV2RootCatalogView catalog_{};
  OofsV2JournalView journal_{};
  bool mounted_ = false;
  uint8_t scratch_[kOofsV2FilesystemBlockBytes]{};
  uint8_t mount_scratch_fallback_[kOofsV2FilesystemBlockBytes]{};
};

}  // namespace ooos::module

#endif  // OOOS_MODULE_OOFS_READONLY_H_
