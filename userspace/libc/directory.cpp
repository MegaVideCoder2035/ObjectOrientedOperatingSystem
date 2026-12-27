#include <stddef.h>
#include <stdint.h>

#include "dirent.h"
#include "errno.h"
#include "ooos/file_descriptor.h"
#include "ooos/vfs_object_operations.h"
#include "stdlib.h"

struct ooos_DIR {
  uint32_t folder_id;
  uint64_t cursor;
  bool finished;
  uint16_t entry_count;
  uint16_t entry_index;
  uint8_t* page;
  ooos::module::VfsObjectListEntryView
      entries[ooos::module::kVfsObjectMaximumListEntries];
  struct dirent current;
  ooos_DIR* next;
};

namespace {

constexpr uint32_t kListPageCapacity =
    ooos::module::kVfsObjectListResultHeaderBytes +
    ooos::module::kVfsObjectMaximumListEntries *
        (ooos::module::kVfsObjectListEntryHeaderBytes +
         ooos::module::kVfsObjectMaximumComponentBytes);

DIR* g_directories = nullptr;

bool IsDirectoryHandle(DIR* candidate) {
  for (DIR* current = g_directories; current != nullptr;
       current = current->next) {
    if (current == candidate) return true;
  }
  return false;
}

void UnlinkDirectory(DIR* target) {
  DIR** link = &g_directories;
  while (*link != nullptr) {
    if (*link == target) {
      *link = target->next;
      return;
    }
    link = &(*link)->next;
  }
}

bool ReadNextPage(DIR* directory) {
  uint32_t result_length = 0;
  if (!ooos::userspace::ListDirectoryPage(
          directory->folder_id, directory->cursor,
          static_cast<uint16_t>(ooos::module::kVfsObjectMaximumListEntries),
          directory->page, kListPageCapacity, &result_length)) {
    return false;
  }
  ooos::module::VfsObjectListResult result{};
  if (ooos::module::DecodeVfsObjectListResult(
          directory->page, result_length, directory->entries,
          ooos::module::kVfsObjectMaximumListEntries, &result) !=
      ooos::module::VfsObjectStatus::kOk) {
    errno = EIO;
    return false;
  }
  if (result.entry_count == 0 && result.next_cursor != 0) {
    errno = EIO;
    return false;
  }
  directory->entry_count = result.entry_count;
  directory->entry_index = 0;
  directory->cursor = result.next_cursor;
  directory->finished = result.next_cursor == 0;
  return true;
}

}  // namespace

extern "C" DIR* opendir(const char* path) {
  uint32_t folder_id = 0;
  if (!ooos::userspace::ResolveDirectoryPath(path, &folder_id)) return nullptr;
  auto* directory = static_cast<DIR*>(malloc(sizeof(DIR)));
  if (directory == nullptr) {
    errno = ENOMEM;
    return nullptr;
  }
  *directory = DIR{};
  directory->page = static_cast<uint8_t*>(malloc(kListPageCapacity));
  if (directory->page == nullptr) {
    free(directory);
    errno = ENOMEM;
    return nullptr;
  }
  directory->folder_id = folder_id;
  directory->next = g_directories;
  g_directories = directory;
  return directory;
}

extern "C" struct dirent* readdir(DIR* directory) {
  if (!IsDirectoryHandle(directory)) {
    errno = EBADF;
    return nullptr;
  }
  if (directory->entry_index == directory->entry_count) {
    if (directory->finished) return nullptr;
    if (!ReadNextPage(directory)) return nullptr;
    if (directory->entry_count == 0) return nullptr;
  }
  const auto& entry = directory->entries[directory->entry_index++];
  directory->current.d_ino = entry.identity;
  directory->current.d_size = entry.size;
  directory->current.d_type =
      entry.kind == ooos::module::VfsObjectTargetKind::kDirectory ? DT_DIR
                                                                 : DT_REG;
  for (uint32_t index = 0; index < entry.name_length; ++index)
    directory->current.d_name[index] = entry.name[index];
  directory->current.d_name[entry.name_length] = '\0';
  return &directory->current;
}

extern "C" int closedir(DIR* directory) {
  if (!IsDirectoryHandle(directory)) {
    errno = EBADF;
    return -1;
  }
  const bool closed = ooos::userspace::CloseDirectoryList(directory->cursor);
  const int saved_errno = errno;
  UnlinkDirectory(directory);
  free(directory->page);
  free(directory);
  if (!closed) {
    errno = saved_errno;
    return -1;
  }
  return 0;
}

extern "C" void rewinddir(DIR* directory) {
  if (!IsDirectoryHandle(directory)) {
    errno = EBADF;
    return;
  }
  if (!ooos::userspace::CloseDirectoryList(directory->cursor)) return;
  directory->cursor = 0;
  directory->finished = false;
  directory->entry_count = 0;
  directory->entry_index = 0;
}
