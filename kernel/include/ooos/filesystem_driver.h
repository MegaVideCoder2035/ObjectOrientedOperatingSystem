#ifndef OOOS_KERNEL_FILESYSTEM_DRIVER_H_
#define OOOS_KERNEL_FILESYSTEM_DRIVER_H_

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
  kReadOnly,
};

// Filesystem driver interface. The VFS calls only this explicit interface for
// file operations. Function pointers avoid virtual dispatch, so the driver has
// no global-constructor dependency in the freestanding kernel.
class FileSystemDriver {
 public:
  using CreateFn = FileStatus (*)(void* context, FolderId parent,
                                  const char* name, ObjectId owner,
                                  FileId* file);
  using LookupFn = FileStatus (*)(void* context, FolderId parent,
                                  const char* name, FileId* file);
  using ReadFn = FileStatus (*)(void* context, FileId file,
                                ObjectId requester, uint32_t offset,
                                uint8_t* output, uint32_t capacity,
                                uint32_t* length);
  using WriteFn = FileStatus (*)(void* context, FileId file,
                                 ObjectId requester, uint32_t offset,
                                 const uint8_t* input, uint32_t length);
  using SizeFn = FileStatus (*)(void* context, FileId file,
                                uint32_t* length);

  void Initialize(void* context, CreateFn create, LookupFn lookup,
                  ReadFn read, WriteFn write, SizeFn size) {
    context_ = context;
    create_ = create;
    lookup_ = lookup;
    read_ = read;
    write_ = write;
    size_ = size;
  }
  FileStatus Create(FolderId parent, const char* name, ObjectId owner,
                    FileId* file) const {
    return create_(context_, parent, name, owner, file);
  }
  FileStatus Lookup(FolderId parent, const char* name, FileId* file) const {
    return lookup_(context_, parent, name, file);
  }
  FileStatus Read(FileId file, ObjectId requester, uint32_t offset,
                  uint8_t* output, uint32_t capacity,
                  uint32_t* length) const {
    return read_(context_, file, requester, offset, output, capacity, length);
  }
  FileStatus Write(FileId file, ObjectId requester, uint32_t offset,
                   const uint8_t* input, uint32_t length) const {
    return write_(context_, file, requester, offset, input, length);
  }
  FileStatus Size(FileId file, uint32_t* length) const {
    return size_(context_, file, length);
  }

 private:
  void* context_ = nullptr;
  CreateFn create_ = nullptr;
  LookupFn lookup_ = nullptr;
  ReadFn read_ = nullptr;
  WriteFn write_ = nullptr;
  SizeFn size_ = nullptr;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_FILESYSTEM_DRIVER_H_
