#ifndef OOOS_KERNEL_VFS_H_
#define OOOS_KERNEL_VFS_H_

#include <stdint.h>

#include "ooos/filesystem.h"
#include "ooos/service.h"

namespace ooos {

class VirtualFileSystem {
 public:
  void Initialize();
  FolderId Root() const { return folders_.Root(); }
  ServiceStatus CreateFolder(FolderId parent, const char* name,
                             FolderId* folder);
  ServiceStatus LookupChild(FolderId parent, const char* name,
                            FolderId* folder) const;
  ServiceStatus LookupFolder(const char* path, FolderId* folder) const;
  ServiceStatus Mount(const char* path, ServiceId service);
  ServiceStatus MountFolder(FolderId folder, ServiceId service);
  ServiceStatus MountedService(const char* path, ServiceId* service) const;
  FileStatus CreateFile(const char* folder_path, const char* name,
                        ObjectId owner, FileId* file);
  FileStatus LookupFile(const char* folder_path, const char* name,
                        FileId* file) const;
  FileStatus ReadFile(FileId file, ObjectId requester, uint8_t* output,
                      uint32_t capacity, uint32_t* length) const;
  FileStatus WriteFile(FileId file, ObjectId requester, const uint8_t* input,
                       uint32_t length);

 private:
  FolderTree folders_;
  DictionaryFileSystem files_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_VFS_H_
