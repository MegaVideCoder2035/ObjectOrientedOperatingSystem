#ifndef OOOS_KERNEL_FILESYSTEM_H_
#define OOOS_KERNEL_FILESYSTEM_H_

#include <stdint.h>

#include "ooos/filesystem_driver.h"

namespace ooos {

// In-memory dictionary filesystem driver used by the native filesystem
// service prototype.
class DictionaryFileSystem {
 public:
  static constexpr uint32_t kMaximumFiles = 16;

  void Initialize();
  FileStatus Create(FolderId parent, const char* name, ObjectId owner,
                    FileId* file);
  FileStatus Lookup(FolderId parent, const char* name,
                    FileId* file) const;
  // Reads up to `capacity` bytes starting at `offset`. `length` receives the
  // number of bytes copied. Reading at or past the end returns zero bytes.
  FileStatus Read(FileId file, ObjectId requester, uint32_t offset,
                  uint8_t* output, uint32_t capacity, uint32_t* length) const;
  // Writes bytes at `offset`. The file grows when the write passes the old
  // end, and the gap is zero-filled. A zero-length write at offset zero
  // truncates the file.
  FileStatus Write(FileId file, ObjectId requester, uint32_t offset,
                   const uint8_t* input, uint32_t length);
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
