#ifndef OOOS_KERNEL_VFS_H_
#define OOOS_KERNEL_VFS_H_

#include <stdint.h>

#include "ooos/erofs.h"
#include "ooos/erofs_file_system.h"
#include "ooos/filesystem_driver.h"
#include "ooos/mount_table.h"
#include "ooos/vfs_namespace.h"

namespace ooos {

class VirtualFileSystem {
 public:
  void Initialize();
  FolderId Root() const { return folders_.Root(); }
  ServiceStatus CreateFolder(FolderId parent, const char* name,
                             FolderId* folder);
  ServiceStatus LookupChild(FolderId parent, const char* name,
                            FolderId* folder) const;
  // Resolves a POSIX-style path from `start`. Absolute paths start at root.
  // Supports ".", "..", repeated slashes, and trailing slashes. When `service`
  // is not null it receives the mounted service crossed or owned at the end.
  ServiceStatus ResolvePath(FolderId start, const char* path, FolderId* folder,
                            ServiceId* service = nullptr) const;
  ServiceStatus LookupFolder(const char* path, FolderId* folder) const {
    return ResolvePath(folders_.Root(), path, folder, nullptr);
  }
  ServiceStatus Mount(const char* path, ServiceId service);
  ServiceStatus MountFolder(FolderId folder, ServiceId service);
  ServiceStatus MountFolder(FolderId folder, ServiceId filesystem_service,
                            const uint8_t* parameters,
                            uint32_t parameter_length,
                            uint32_t* instance_id);
  // Mounts the embedded read-only EROFS image at `folder` for `service`. The
  // image bytes must stay valid while the VFS is mounted. Only one EROFS image
  // can be mounted. The image must be mounted before other filesystem mounts.
  ServiceStatus MountErofs(FolderId folder, const uint8_t* image_data,
                           uint32_t image_size, ServiceId service);
  bool ErofsMounted() const { return erofs_image_.IsInitialized(); }
  ServiceStatus MountedService(const char* path, ServiceId* service) const;
  ServiceStatus SetMountAvailable(ServiceId service, bool available);
  ServiceStatus RebindMount(ServiceId previous_service,
                            ServiceId new_service);
  // Finds the mounted service for a folder or its nearest mounted ancestor.
  ServiceStatus FolderService(FolderId folder, ServiceId* service) const;
  FileStatus CreateFileAt(FolderId folder, const char* name, ObjectId owner,
                          FileId* file);
  FileStatus LookupFileAt(FolderId folder, const char* name,
                          FileId* file) const;
  FileStatus CreateFile(const char* folder_path, const char* name,
                        ObjectId owner, FileId* file);
  FileStatus LookupFile(const char* folder_path, const char* name,
                        FileId* file) const;
  FileStatus ReadFile(FileId file, ObjectId requester, uint32_t offset,
                      uint8_t* output, uint32_t capacity,
                      uint32_t* length) const;
  FileStatus WriteFile(FileId file, ObjectId requester, uint32_t offset,
                       const uint8_t* input, uint32_t length);
  FileStatus FileSize(FileId file, uint32_t* length) const;

 private:
  FolderTree folders_;
  MountTable mounts_;
  ErofsImage erofs_image_;
  ErofsFileSystem erofs_;
  FileSystemDriver driver_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_VFS_H_
