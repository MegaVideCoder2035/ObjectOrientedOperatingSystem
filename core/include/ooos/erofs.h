#ifndef OOOS_CORE_EROFS_H_
#define OOOS_CORE_EROFS_H_

#include <stdint.h>

namespace ooos {

// On-disk format and limits are documented in docs/protocols/erofs.md.
// The image is read-only. All integers are little-endian.
constexpr uint32_t kErofsVersion = 1;
constexpr uint32_t kErofsSuperblockSize = 64;
constexpr uint32_t kErofsEntrySize = 80;
constexpr uint32_t kErofsMaximumImageSize = 16U * 1024U * 1024U;
constexpr uint32_t kErofsMaximumEntries = 128;
constexpr uint32_t kErofsMaximumPath = 63;
constexpr uint32_t kErofsMaximumFileSize = 4U * 1024U * 1024U;
constexpr uint32_t kErofsFlagReadOnly = 1U;

extern const uint8_t kErofsMagic[8];

enum class ErofsStatus {
  kOk,
  kInvalidArgument,
  kInvalidImage,
  kUnsupportedVersion,
  kInvalidPath,
  kNotFound,
};

struct ErofsFile {
  uint32_t offset;
  uint32_t size;
  uint32_t index;
};

// Bounded reader for the OOOS EROFS boot image. The image bytes must stay
// valid and unchanged while the reader is initialized.
class ErofsImage {
 public:
  // Validates the superblock, entry table, and every entry. Rejects truncated
  // images, bad versions, out-of-range offsets, duplicate paths, and malformed
  // entry paths.
  ErofsStatus Initialize(const uint8_t* image, uint32_t size);

  bool IsInitialized() const { return image_ != nullptr; }
  uint32_t FileCount() const { return entry_count_; }

  // Copies entry `index` file data location, table index, and its null-
  // terminated normalized path. `capacity` must hold the path plus its null
  // byte.
  ErofsStatus EntryAt(uint32_t index, ErofsFile* file, char* path,
                      uint32_t capacity, uint32_t* path_length) const;

  // Looks up a normalized relative path. A path has no leading slash, no empty
  // components, no ".", "..", "\\", or control bytes, and at most
  // kErofsMaximumPath characters.
  ErofsStatus Lookup(const char* path, ErofsFile* file) const;

  // Reads up to `capacity` bytes at `offset`. Reading at or past the end is
  // success with zero bytes. Never writes past `capacity`.
  ErofsStatus Read(const ErofsFile& file, uint32_t offset, uint8_t* output,
                   uint32_t capacity, uint32_t* length) const;

 private:
  bool ValidFile(const ErofsFile& file) const;

  const uint8_t* image_ = nullptr;
  uint32_t size_ = 0;
  uint32_t entry_count_ = 0;
  uint32_t entry_table_offset_ = 0;
  uint32_t data_offset_ = 0;
};

}  // namespace ooos

#endif  // OOOS_CORE_EROFS_H_
