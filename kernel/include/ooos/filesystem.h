#ifndef OOOS_KERNEL_FILESYSTEM_H_
#define OOOS_KERNEL_FILESYSTEM_H_

#include <stdint.h>

#include "ooos/object.h"
#include "ooos/service.h"

namespace ooos {

using FileId = uint32_t;

constexpr uint32_t kMaximumFileName = 31;
constexpr uint32_t kMaximumFileContent = 128;

enum class FileStatus {
  kOk,
  kInvalidName,
  kNotFound,
  kAlreadyExists,
  kTableFull,
  kPermissionDenied,
  kBufferTooSmall,
  kInvalidContent,
};

class DictionaryFileSystem {
 public:
  static constexpr uint32_t kMaximumFiles = 16;

  void Initialize();
  FileStatus Create(FolderId parent, const char* name, ObjectId owner,
                    FileId* file);
  FileStatus Lookup(FolderId parent, const char* name, FileId* file) const;
  FileStatus Read(FileId file, ObjectId requester, uint8_t* output,
                  uint32_t capacity, uint32_t* length) const;
  FileStatus Write(FileId file, ObjectId requester, const uint8_t* input,
                   uint32_t length);
  FileStatus Size(FileId file, uint32_t* length) const;

 private:
  struct Entry {
    bool occupied;
    FileId id;
    FolderId parent;
    ObjectId owner;
    uint32_t size;
    char name[kMaximumFileName + 1];
    uint8_t content[kMaximumFileContent];
  };

  Entry entries_[kMaximumFiles];
};

}  // namespace ooos

#endif  // OOOS_KERNEL_FILESYSTEM_H_
