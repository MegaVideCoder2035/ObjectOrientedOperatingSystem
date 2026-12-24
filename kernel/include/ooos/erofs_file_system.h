#ifndef OOOS_KERNEL_EROFS_FILE_SYSTEM_H_
#define OOOS_KERNEL_EROFS_FILE_SYSTEM_H_

#include <stdint.h>

#include "ooos/erofs.h"
#include "ooos/filesystem_driver.h"
#include "ooos/vfs_namespace.h"

namespace ooos {

// Read-only filesystem driver for a mounted OOOS EROFS image. Mount() creates
// the folders implied by image paths below `root` and records the file
// entries. Create and Write always fail with kReadOnly for folders and files
// that belong to the image.
class ErofsFileSystem {
 public:
  void Initialize();

  // Images may hold at most kErofsMaximumEntries files. A path component must
  // fit the VFS folder or file name limit. Returns false on a conflict, a
  // limit failure, or an invalid image.
  bool Mount(const ErofsImage* image, FolderTree* folders, FolderId root);

  bool ContainsFolder(FolderId folder) const;

  FileStatus Create(FolderId parent, const char* name, ObjectId owner,
                    FileId* file);
  FileStatus Lookup(FolderId parent, const char* name, FileId* file) const;
  FileStatus Read(FileId file, ObjectId requester, uint32_t offset,
                  uint8_t* output, uint32_t capacity, uint32_t* length) const;
  FileStatus Write(FileId file, ObjectId requester, uint32_t offset,
                   const uint8_t* input, uint32_t length);
  FileStatus Size(FileId file, uint32_t* length) const;

 private:
  struct Record {
    bool occupied;
    FolderId parent;
    char name[kMaximumFileName + 1];
    ErofsFile data;
  };

  bool AddFolder(FolderId folder);
  bool HasFile(FolderId parent, const char* name) const;
  const Record* FindRecord(FileId file) const;

  const ErofsImage* image_ = nullptr;
  FolderId folder_ids_[FolderTree::kMaximumFolders]{};
  uint32_t folder_count_ = 0;
  Record records_[kErofsMaximumEntries]{};
};

}  // namespace ooos

#endif  // OOOS_KERNEL_EROFS_FILE_SYSTEM_H_
