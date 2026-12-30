#ifndef OOOS_KERNEL_VFS_NAMESPACE_H_
#define OOOS_KERNEL_VFS_NAMESPACE_H_

#include <stdint.h>

#include "ooos/service.h"

namespace ooos {

// Folder namespace tree. Mounts are tracked separately in MountTable.
class FolderTree {
 public:
  static constexpr uint32_t kMaximumFolders = 16;
  static constexpr uint32_t kMaximumChildren = 8;

  void Initialize();
  FolderId Root() const { return 1; }
  bool IsValid(FolderId folder) const;
  ServiceStatus Create(FolderId parent, const char* name, FolderId* folder);
  // Reparents a folder without changing its ID or its descendants.
  ServiceStatus Move(FolderId folder, FolderId destination_parent,
                     const char* name);
  // Removes a non-root folder only when it has no children.
  ServiceStatus Remove(FolderId folder);
  ServiceStatus Lookup(FolderId parent, const char* name,
                       FolderId* folder) const;
  // Returns the occupied child at a stable slot-order index.
  ServiceStatus ChildAt(FolderId parent, uint32_t index, FolderId* folder,
                        char* name, uint32_t name_capacity,
                        uint32_t* name_length) const;
  // Returns the parent folder of `folder` in `parent`.
  ServiceStatus Parent(FolderId folder, FolderId* parent) const;
  // Builds a normalized mount-relative path from `ancestor` to `folder`.
  ServiceStatus RelativePath(FolderId ancestor, FolderId folder,
                             char* output, uint32_t capacity,
                             uint32_t* length) const;

 private:
  struct Child {
    bool occupied;
    FolderId id;
    char name[kMaximumFolderName + 1];
  };
  struct Folder {
    bool occupied;
    FolderId id;
    FolderId parent;
    Child children[kMaximumChildren];
  };

  Folder folders_[kMaximumFolders];
  FolderId next_id_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_VFS_NAMESPACE_H_
