#include "ooos/erofs.h"

#include "ooos/wire.h"

namespace ooos {

const uint8_t kErofsMagic[8] = {'O', 'O', 'O', 'E', 'R', 'O', 'F', 'S'};

namespace {

constexpr uint32_t kMagicOffset = 0;
constexpr uint32_t kVersionOffset = 8;
constexpr uint32_t kHeaderSizeOffset = 12;
constexpr uint32_t kImageSizeOffset = 16;
constexpr uint32_t kEntryCountOffset = 20;
constexpr uint32_t kEntryTableOffsetOffset = 24;
constexpr uint32_t kDataOffsetOffset = 28;
constexpr uint32_t kFlagsOffset = 32;
constexpr uint32_t kSuperblockReservedOffset = 36;

constexpr uint32_t kEntryPathOffset = 0;
constexpr uint32_t kEntryDataOffsetOffset = 64;
constexpr uint32_t kEntrySizeOffset = 68;
constexpr uint32_t kEntryReservedOffset = 72;

bool SameBytes(const uint8_t* left, const uint8_t* right, uint32_t count) {
  for (uint32_t index = 0; index < count; ++index) {
    if (left[index] != right[index]) return false;
  }
  return true;
}

bool ValidNameCharacter(unsigned char character) {
  if (character < 0x20 || character == 0x7F || character == '\\') return false;
  return true;
}

// Validates a normalized relative path: no leading, trailing, or repeated
// slashes, no "." or ".." components, and at most kErofsMaximumPath bytes.
ErofsStatus ValidatePath(const char* path, uint32_t* length) {
  if (path == nullptr) return ErofsStatus::kInvalidArgument;
  uint32_t path_length = 0;
  uint32_t component_length = 0;
  while (path[path_length] != '\0') {
    if (path_length >= kErofsMaximumPath) return ErofsStatus::kInvalidPath;
    const unsigned char character =
        static_cast<unsigned char>(path[path_length]);
    if (character == '/') {
      if (component_length == 0) return ErofsStatus::kInvalidPath;
      component_length = 0;
    } else {
      if (!ValidNameCharacter(character)) return ErofsStatus::kInvalidPath;
      ++component_length;
    }
    ++path_length;
  }
  if (path_length == 0 || component_length == 0)
    return ErofsStatus::kInvalidPath;
  // Reject "." and ".." components.
  uint32_t start = 0;
  for (uint32_t index = 0; index <= path_length; ++index) {
    if (index != path_length && path[index] != '/') continue;
    const uint32_t component = index - start;
    if (component == 1 && path[start] == '.') return ErofsStatus::kInvalidPath;
    if (component == 2 && path[start] == '.' && path[start + 1] == '.')
      return ErofsStatus::kInvalidPath;
    start = index + 1;
  }
  if (length != nullptr) *length = path_length;
  return ErofsStatus::kOk;
}

bool ValidEntryPath(const uint8_t* entry) {
  const char* path = reinterpret_cast<const char*>(entry + kEntryPathOffset);
  bool terminated = false;
  for (uint32_t index = 0; index <= kErofsMaximumPath; ++index) {
    if (path[index] == '\0') {
      terminated = true;
      break;
    }
  }
  if (!terminated) return false;
  uint32_t length = 0;
  return ValidatePath(path, &length) == ErofsStatus::kOk;
}

bool SamePath(const uint8_t* left, const uint8_t* right) {
  for (uint32_t index = 0; index <= kErofsMaximumPath; ++index) {
    const uint8_t left_byte = left[kEntryPathOffset + index];
    const uint8_t right_byte = right[kEntryPathOffset + index];
    if (left_byte == '\0' || right_byte == '\0')
      return left_byte == right_byte;
    if (left_byte != right_byte) return false;
  }
  return false;
}

}  // namespace

ErofsStatus ErofsImage::Initialize(const uint8_t* image, uint32_t size) {
  image_ = nullptr;
  size_ = 0;
  entry_count_ = 0;
  entry_table_offset_ = 0;
  data_offset_ = 0;
  if (image == nullptr || size < kErofsSuperblockSize ||
      size > kErofsMaximumImageSize) {
    return ErofsStatus::kInvalidImage;
  }
  if (!SameBytes(image + kMagicOffset, kErofsMagic, 8))
    return ErofsStatus::kInvalidImage;
  const uint32_t version = wire::Read32(image + kVersionOffset);
  if (version != kErofsVersion) return ErofsStatus::kUnsupportedVersion;
  const uint32_t header_size = wire::Read32(image + kHeaderSizeOffset);
  if (header_size != kErofsSuperblockSize) return ErofsStatus::kInvalidImage;
  const uint32_t image_size = wire::Read32(image + kImageSizeOffset);
  if (image_size < kErofsSuperblockSize || image_size > size)
    return ErofsStatus::kInvalidImage;
  const uint32_t entry_count = wire::Read32(image + kEntryCountOffset);
  if (entry_count > kErofsMaximumEntries) return ErofsStatus::kInvalidImage;
  const uint32_t entry_table_offset =
      wire::Read32(image + kEntryTableOffsetOffset);
  if (entry_table_offset < header_size || entry_table_offset > image_size)
    return ErofsStatus::kInvalidImage;
  const uint64_t table_bytes =
      static_cast<uint64_t>(entry_count) * kErofsEntrySize;
  const uint64_t table_end = entry_table_offset + table_bytes;
  if (table_end > image_size) return ErofsStatus::kInvalidImage;
  const uint32_t data_offset = wire::Read32(image + kDataOffsetOffset);
  if (data_offset < table_end || data_offset > image_size)
    return ErofsStatus::kInvalidImage;
  const uint32_t flags = wire::Read32(image + kFlagsOffset);
  if (flags != kErofsFlagReadOnly) return ErofsStatus::kInvalidImage;
  for (uint32_t offset = kSuperblockReservedOffset;
       offset < kErofsSuperblockSize; offset += 4) {
    if (wire::Read32(image + offset) != 0)
      return ErofsStatus::kInvalidImage;
  }

  for (uint32_t index = 0; index < entry_count; ++index) {
    const uint8_t* entry =
        image + entry_table_offset + index * kErofsEntrySize;
    if (!ValidEntryPath(entry)) return ErofsStatus::kInvalidImage;
    if (wire::Read32(entry + kEntryReservedOffset) != 0 ||
        wire::Read32(entry + kEntryReservedOffset + 4) != 0) {
      return ErofsStatus::kInvalidImage;
    }
    const uint32_t file_offset = wire::Read32(entry + kEntryDataOffsetOffset);
    const uint32_t file_size = wire::Read32(entry + kEntrySizeOffset);
    if (file_size > kErofsMaximumFileSize || file_offset < data_offset ||
        file_offset > image_size ||
        static_cast<uint64_t>(file_offset) + file_size > image_size) {
      return ErofsStatus::kInvalidImage;
    }
    for (uint32_t previous = 0; previous < index; ++previous) {
      const uint8_t* other =
          image + entry_table_offset + previous * kErofsEntrySize;
      if (SamePath(entry, other)) return ErofsStatus::kInvalidImage;
    }
  }

  image_ = image;
  size_ = image_size;
  entry_count_ = entry_count;
  entry_table_offset_ = entry_table_offset;
  data_offset_ = data_offset;
  return ErofsStatus::kOk;
}

ErofsStatus ErofsImage::EntryAt(uint32_t index, ErofsFile* file, char* path,
                                 uint32_t capacity,
                                 uint32_t* path_length) const {
  if (image_ == nullptr) return ErofsStatus::kInvalidArgument;
  if (file == nullptr || path == nullptr || path_length == nullptr)
    return ErofsStatus::kInvalidArgument;
  if (index >= entry_count_) return ErofsStatus::kNotFound;
  const uint8_t* entry =
      image_ + entry_table_offset_ + index * kErofsEntrySize;
  const char* entry_path = reinterpret_cast<const char*>(entry);
  uint32_t length = 0;
  while (entry_path[length] != '\0') ++length;
  if (capacity < length + 1) return ErofsStatus::kInvalidArgument;
  for (uint32_t position = 0; position <= length; ++position)
    path[position] = entry_path[position];
  file->offset = wire::Read32(entry + kEntryDataOffsetOffset);
  file->size = wire::Read32(entry + kEntrySizeOffset);
  file->index = index;
  *path_length = length;
  return ErofsStatus::kOk;
}

ErofsStatus ErofsImage::Lookup(const char* path, ErofsFile* file) const {
  if (image_ == nullptr) return ErofsStatus::kInvalidArgument;
  if (file == nullptr) return ErofsStatus::kInvalidArgument;
  uint32_t length = 0;
  const ErofsStatus path_status = ValidatePath(path, &length);
  if (path_status != ErofsStatus::kOk) return path_status;
  for (uint32_t index = 0; index < entry_count_; ++index) {
    const uint8_t* entry =
        image_ + entry_table_offset_ + index * kErofsEntrySize;
    const char* entry_path = reinterpret_cast<const char*>(entry);
    bool same = true;
    for (uint32_t position = 0; position <= length; ++position) {
      if (entry_path[position] != path[position]) {
        same = false;
        break;
      }
    }
    if (!same) continue;
    file->offset = wire::Read32(entry + kEntryDataOffsetOffset);
    file->size = wire::Read32(entry + kEntrySizeOffset);
    file->index = index;
    return ErofsStatus::kOk;
  }
  return ErofsStatus::kNotFound;
}

bool ErofsImage::ValidFile(const ErofsFile& file) const {
  if (image_ == nullptr) return false;
  if (file.size > kErofsMaximumFileSize || file.offset < data_offset_ ||
      file.offset > size_)
    return false;
  return static_cast<uint64_t>(file.offset) + file.size <= size_;
}

ErofsStatus ErofsImage::Read(const ErofsFile& file, uint32_t offset,
                             uint8_t* output, uint32_t capacity,
                             uint32_t* length) const {
  if (length == nullptr || (capacity != 0 && output == nullptr))
    return ErofsStatus::kInvalidArgument;
  if (!ValidFile(file)) return ErofsStatus::kInvalidArgument;
  if (offset >= file.size) {
    *length = 0;
    return ErofsStatus::kOk;
  }
  uint32_t available = file.size - offset;
  if (available > capacity) available = capacity;
  for (uint32_t index = 0; index < available; ++index)
    output[index] = image_[file.offset + offset + index];
  *length = available;
  return ErofsStatus::kOk;
}

}  // namespace ooos
