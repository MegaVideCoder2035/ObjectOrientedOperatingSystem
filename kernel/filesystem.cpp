#include "ooos/filesystem.h"

namespace ooos {
namespace {

bool ValidName(const char* name) {
  if (name == nullptr || name[0] == '\0') return false;
  for (uint32_t index = 0; index < kMaximumFileName + 1; ++index) {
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
  for (; index < kMaximumFileName && source[index] != '\0'; ++index)
    destination[index] = source[index];
  destination[index] = '\0';
}

}  // namespace

void DictionaryFileSystem::Initialize() {
  for (uint32_t index = 0; index < kMaximumFiles; ++index) {
    entries_[index].occupied = false;
    entries_[index].id = 0;
    entries_[index].parent = 0;
    entries_[index].owner = 0;
    entries_[index].size = 0;
    entries_[index].name[0] = '\0';
  }
}

FileStatus DictionaryFileSystem::Create(FolderId parent, const char* name,
                                         ObjectId owner, FileId* file) {
  if (!ValidName(name) || owner == 0 || file == nullptr)
    return FileStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumFiles; ++index) {
    if (entries_[index].occupied && entries_[index].parent == parent &&
        SameName(entries_[index].name, name))
      return FileStatus::kAlreadyExists;
  }
  for (uint32_t index = 0; index < kMaximumFiles; ++index) {
    if (!entries_[index].occupied) {
      Entry& entry = entries_[index];
      entry.occupied = true;
      entry.id = index + 1;
      entry.parent = parent;
      entry.owner = owner;
      entry.size = 0;
      CopyName(entry.name, name);
      *file = entry.id;
      return FileStatus::kOk;
    }
  }
  return FileStatus::kTableFull;
}

FileStatus DictionaryFileSystem::Lookup(FolderId parent, const char* name,
                                         FileId* file) const {
  if (!ValidName(name) || file == nullptr) return FileStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumFiles; ++index) {
    if (entries_[index].occupied && entries_[index].parent == parent &&
        SameName(entries_[index].name, name)) {
      *file = entries_[index].id;
      return FileStatus::kOk;
    }
  }
  return FileStatus::kNotFound;
}

FileStatus DictionaryFileSystem::Read(FileId file, ObjectId requester,
                                       uint8_t* output, uint32_t capacity,
                                       uint32_t* length) const {
  if (file == 0 || file > kMaximumFiles || !entries_[file - 1].occupied)
    return FileStatus::kNotFound;
  if (length == nullptr || (capacity != 0 && output == nullptr))
    return FileStatus::kInvalidContent;
  const Entry& entry = entries_[file - 1];
  if (requester == 0) return FileStatus::kPermissionDenied;
  *length = entry.size;
  if (capacity < entry.size) return FileStatus::kBufferTooSmall;
  for (uint32_t index = 0; index < entry.size; ++index)
    output[index] = entry.content[index];
  return FileStatus::kOk;
}

FileStatus DictionaryFileSystem::Write(FileId file, ObjectId requester,
                                        const uint8_t* input, uint32_t length) {
  if (file == 0 || file > kMaximumFiles || !entries_[file - 1].occupied)
    return FileStatus::kNotFound;
  if (input == nullptr || length > kMaximumFileContent)
    return FileStatus::kInvalidContent;
  Entry& entry = entries_[file - 1];
  if (requester != entry.owner) return FileStatus::kPermissionDenied;
  for (uint32_t index = 0; index < length; ++index)
    entry.content[index] = input[index];
  entry.size = length;
  return FileStatus::kOk;
}

FileStatus DictionaryFileSystem::Size(FileId file, uint32_t* length) const {
  if (file == 0 || file > kMaximumFiles || !entries_[file - 1].occupied)
    return FileStatus::kNotFound;
  if (length == nullptr) return FileStatus::kInvalidContent;
  *length = entries_[file - 1].size;
  return FileStatus::kOk;
}

}  // namespace ooos
