#include "ooos/erofs_file_system.h"

namespace ooos {
namespace {

bool ValidName(const char* name, uint32_t maximum) {
  if (name == nullptr || name[0] == '\0') return false;
  if (name[0] == '.' &&
      (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
    return false;
  }
  for (uint32_t index = 0; index < maximum; ++index) {
    const unsigned char character = static_cast<unsigned char>(name[index]);
    if (character == '\0') return true;
    if (character == '/' || character == '\\' || character < 0x20 ||
        character == 0x7F) {
      return false;
    }
  }
  return false;
}

bool SameName(const char* left, const char* right) {
  for (uint32_t index = 0;; ++index) {
    if (left[index] != right[index]) return false;
    if (left[index] == '\0') return true;
  }
}

void CopyComponent(char* destination, const char* path, uint32_t offset,
                   uint32_t length) {
  for (uint32_t index = 0; index < length; ++index)
    destination[index] = path[offset + index];
  destination[length] = '\0';
}

}  // namespace

void ErofsFileSystem::Initialize() {
  image_ = nullptr;
  folder_count_ = 0;
  for (uint32_t index = 0; index < FolderTree::kMaximumFolders; ++index)
    folder_ids_[index] = 0;
  for (uint32_t index = 0; index < kErofsMaximumEntries; ++index) {
    records_[index].occupied = false;
    records_[index].parent = 0;
    records_[index].name[0] = '\0';
    records_[index].data.offset = 0;
    records_[index].data.size = 0;
  }
}

bool ErofsFileSystem::AddFolder(FolderId folder) {
  for (uint32_t index = 0; index < folder_count_; ++index) {
    if (folder_ids_[index] == folder) return true;
  }
  if (folder_count_ >= FolderTree::kMaximumFolders) return false;
  folder_ids_[folder_count_++] = folder;
  return true;
}

bool ErofsFileSystem::ContainsFolder(FolderId folder) const {
  for (uint32_t index = 0; index < folder_count_; ++index) {
    if (folder_ids_[index] == folder) return true;
  }
  return false;
}

bool ErofsFileSystem::HasFile(FolderId parent, const char* name) const {
  for (uint32_t index = 0; index < kErofsMaximumEntries; ++index) {
    if (records_[index].occupied && records_[index].parent == parent &&
        SameName(records_[index].name, name)) {
      return true;
    }
  }
  return false;
}

const ErofsFileSystem::Record* ErofsFileSystem::FindRecord(FileId file) const {
  if (file == 0 || file > kErofsMaximumEntries) return nullptr;
  const Record& record = records_[file - 1];
  if (!record.occupied) return nullptr;
  return &record;
}

bool ErofsFileSystem::Mount(const ErofsImage* image, FolderTree* folders,
                            FolderId root) {
  Initialize();
  if (image == nullptr || !image->IsInitialized() || folders == nullptr ||
      !folders->IsValid(root)) {
    return false;
  }
  image_ = image;
  auto fail = [this]() {
    Initialize();
    return false;
  };
  if (!AddFolder(root)) return fail();

  for (uint32_t index = 0; index < image->FileCount(); ++index) {
    char path[kErofsMaximumPath + 1]{};
    uint32_t path_length = 0;
    ErofsFile data{};
    if (image->EntryAt(index, &data, path, sizeof(path), &path_length) !=
        ErofsStatus::kOk) {
      return fail();
    }
    FolderId parent = root;
    uint32_t start = 0;
    while (start < path_length) {
      uint32_t end = start;
      while (end < path_length && path[end] != '/') ++end;
      const bool last = end == path_length;
      const uint32_t length = end - start;
      if (last) {
        if (length > kMaximumFileName) return fail();
        char name[kMaximumFileName + 1]{};
        CopyComponent(name, path, start, length);
        FolderId existing_folder = 0;
        if (folders->Lookup(parent, name, &existing_folder) ==
            ServiceStatus::kOk) {
          return fail();
        }
        if (HasFile(parent, name)) return fail();
        Record& record = records_[index];
        record.occupied = true;
        record.parent = parent;
        for (uint32_t position = 0; position <= length; ++position)
          record.name[position] = name[position];
        record.data = data;
      } else {
        if (length > kMaximumFolderName) return fail();
        char name[kMaximumFolderName + 1]{};
        CopyComponent(name, path, start, length);
        if (HasFile(parent, name)) return fail();
        FolderId child = 0;
        ServiceStatus status = folders->Lookup(parent, name, &child);
        if (status == ServiceStatus::kNotFound) {
          status = folders->Create(parent, name, &child);
          if (status != ServiceStatus::kOk) return fail();
        } else if (status != ServiceStatus::kOk) {
          return fail();
        }
        if (!AddFolder(child)) return fail();
        parent = child;
      }
      start = end + 1;
    }
  }
  return true;
}

FileStatus ErofsFileSystem::Create(FolderId parent, const char* name,
                                    ObjectId owner, FileId* file) {
  (void)owner;
  (void)file;
  if (!ValidName(name, kMaximumFileName + 1)) return FileStatus::kInvalidName;
  if (!ContainsFolder(parent)) return FileStatus::kNotFound;
  return FileStatus::kReadOnly;
}

FileStatus ErofsFileSystem::Lookup(FolderId parent, const char* name,
                                    FileId* file) const {
  if (!ValidName(name, kMaximumFileName + 1) || file == nullptr)
    return FileStatus::kInvalidName;
  if (!ContainsFolder(parent)) return FileStatus::kNotFound;
  for (uint32_t index = 0; index < kErofsMaximumEntries; ++index) {
    if (records_[index].occupied && records_[index].parent == parent &&
        SameName(records_[index].name, name)) {
      *file = index + 1;
      return FileStatus::kOk;
    }
  }
  return FileStatus::kNotFound;
}

FileStatus ErofsFileSystem::Read(FileId file, ObjectId requester,
                                  uint32_t offset, uint8_t* output,
                                  uint32_t capacity, uint32_t* length) const {
  const Record* record = FindRecord(file);
  if (record == nullptr) return FileStatus::kNotFound;
  if (length == nullptr || (capacity != 0 && output == nullptr))
    return FileStatus::kInvalidContent;
  if (requester == 0) return FileStatus::kPermissionDenied;
  uint32_t read_length = 0;
  if (image_ == nullptr ||
      image_->Read(record->data, offset, output, capacity, &read_length) !=
          ErofsStatus::kOk) {
    return FileStatus::kInvalidContent;
  }
  *length = read_length;
  return FileStatus::kOk;
}

FileStatus ErofsFileSystem::Write(FileId file, ObjectId requester,
                                   uint32_t offset, const uint8_t* input,
                                   uint32_t length) {
  (void)requester;
  (void)offset;
  (void)input;
  (void)length;
  if (FindRecord(file) == nullptr) return FileStatus::kNotFound;
  return FileStatus::kReadOnly;
}

FileStatus ErofsFileSystem::Size(FileId file, uint32_t* length) const {
  const Record* record = FindRecord(file);
  if (record == nullptr) return FileStatus::kNotFound;
  if (length == nullptr) return FileStatus::kInvalidContent;
  *length = record->data.size;
  return FileStatus::kOk;
}

}  // namespace ooos
