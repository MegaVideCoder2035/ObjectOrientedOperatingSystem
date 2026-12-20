#include "ooos/compat_fs.h"

namespace ooos {
namespace {

bool ValidName(const char* name) {
  if (name == nullptr || name[0] == '\0') return false;
  for (uint32_t index = 0; index <= kMaximumCompatibilityName; ++index) {
    if (name[index] == '\0') return true;
  }
  return false;
}

bool SameName(const char* left, const char* right) {
  for (uint32_t index = 0;; ++index) {
    if (left[index] != right[index]) return false;
    if (left[index] == '\0') return true;
  }
}

void CopyName(char* destination, const char* source) {
  uint32_t index = 0;
  for (; index < kMaximumCompatibilityName && source[index] != '\0'; ++index)
    destination[index] = source[index];
  destination[index] = '\0';
}

}  // namespace

void ByteStringFileSystem::Initialize() {
  for (uint32_t index = 0; index < kMaximumFiles; ++index) {
    entries_[index].occupied = false;
    entries_[index].id = 0;
    entries_[index].owner = 0;
    entries_[index].content_length = 0;
    entries_[index].name[0] = '\0';
  }
}

CompatibilityStatus ByteStringFileSystem::Attach(
    const char* name, ObjectId owner, CompatibilityFileId* file) {
  if (!ValidName(name) || owner == 0 || file == nullptr)
    return CompatibilityStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumFiles; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name))
      return CompatibilityStatus::kAlreadyExists;
  }
  for (uint32_t index = 0; index < kMaximumFiles; ++index) {
    if (!entries_[index].occupied) {
      Entry& entry = entries_[index];
      entry.occupied = true;
      entry.id = index + 1;
      entry.owner = owner;
      entry.content_length = 0;
      CopyName(entry.name, name);
      *file = entry.id;
      return CompatibilityStatus::kOk;
    }
  }
  return CompatibilityStatus::kTableFull;
}

CompatibilityStatus ByteStringFileSystem::Lookup(
    const char* name, CompatibilityFileId* file) const {
  if (!ValidName(name) || file == nullptr) return CompatibilityStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumFiles; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name)) {
      *file = entries_[index].id;
      return CompatibilityStatus::kOk;
    }
  }
  return CompatibilityStatus::kNotFound;
}

CompatibilityStatus ByteStringFileSystem::Read(
    CompatibilityFileId file, ObjectId requester, uint8_t* output,
    uint32_t capacity, uint32_t* length) const {
  if (file == 0 || file > kMaximumFiles || !entries_[file - 1].occupied)
    return CompatibilityStatus::kNotFound;
  if (requester == 0 || length == nullptr || (capacity != 0 && output == nullptr))
    return requester == 0 ? CompatibilityStatus::kPermissionDenied
                          : CompatibilityStatus::kInvalidContent;
  const Entry& entry = entries_[file - 1];
  *length = entry.content_length;
  if (capacity < entry.content_length)
    return CompatibilityStatus::kBufferTooSmall;
  for (uint32_t index = 0; index < entry.content_length; ++index)
    output[index] = entry.content[index];
  return CompatibilityStatus::kOk;
}

CompatibilityStatus ByteStringFileSystem::Write(
    CompatibilityFileId file, ObjectId requester, const uint8_t* input,
    uint32_t length) {
  if (file == 0 || file > kMaximumFiles || !entries_[file - 1].occupied)
    return CompatibilityStatus::kNotFound;
  if (input == nullptr || length > kMaximumCompatibilityContent)
    return CompatibilityStatus::kInvalidContent;
  Entry& entry = entries_[file - 1];
  if (requester != entry.owner) return CompatibilityStatus::kPermissionDenied;
  for (uint32_t index = 0; index < length; ++index)
    entry.content[index] = input[index];
  entry.content_length = length;
  return CompatibilityStatus::kOk;
}

CompatibilityStatus ByteStringFileSystem::Size(CompatibilityFileId file,
                                               uint32_t* length) const {
  if (file == 0 || file > kMaximumFiles || !entries_[file - 1].occupied)
    return CompatibilityStatus::kNotFound;
  if (length == nullptr) return CompatibilityStatus::kInvalidContent;
  *length = entries_[file - 1].content_length;
  return CompatibilityStatus::kOk;
}

}  // namespace ooos
