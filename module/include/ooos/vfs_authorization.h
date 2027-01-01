#ifndef OOOS_MODULE_VFS_AUTHORIZATION_H_
#define OOOS_MODULE_VFS_AUTHORIZATION_H_

#include <stdint.h>

#include "ooos/vfs_object_protocol.h"

namespace ooos::module {

enum VfsRequiredPermission : uint8_t {
  kVfsNeedsNoPermission = 0,
  kVfsNeedsRead = 1 << 0,
  kVfsNeedsWrite = 1 << 1,
  kVfsNeedsExecute = 1 << 2,
};

constexpr bool IsValidVfsPermissionMask(uint8_t permissions) {
  constexpr uint8_t kKnownPermissions =
      kVfsNeedsRead | kVfsNeedsWrite | kVfsNeedsExecute;
  return (permissions & static_cast<uint8_t>(~kKnownPermissions)) == 0;
}

// Required rights for operations before persisted per-object grants exist.
// VFS applies these against the configured weakest-token implicit grant.
constexpr uint8_t RequiredPermissions(VfsObjectOperation operation) {
  switch (operation) {
    case VfsObjectOperation::kLookup:
    case VfsObjectOperation::kOpen:
      return kVfsNeedsExecute;
    case VfsObjectOperation::kList:
      return kVfsNeedsRead | kVfsNeedsExecute;
    case VfsObjectOperation::kCreateDirectory:
    case VfsObjectOperation::kCreateFile:
    case VfsObjectOperation::kWriteRange:
    case VfsObjectOperation::kResize:
    case VfsObjectOperation::kMove:
    case VfsObjectOperation::kRemove:
      return kVfsNeedsWrite | kVfsNeedsExecute;
    case VfsObjectOperation::kDescribe:
    case VfsObjectOperation::kGet:
    case VfsObjectOperation::kReadRange:
      return kVfsNeedsRead;
    case VfsObjectOperation::kPatch:
    case VfsObjectOperation::kSet:
    case VfsObjectOperation::kBegin:
    case VfsObjectOperation::kCommit:
    case VfsObjectOperation::kAbort:
    case VfsObjectOperation::kQuerySave:
    case VfsObjectOperation::kSync:
    case VfsObjectOperation::kMount:
    case VfsObjectOperation::kUnmount:
      return kVfsNeedsWrite | kVfsNeedsExecute;
    case VfsObjectOperation::kClose:
    case VfsObjectOperation::kCloseList:
    case VfsObjectOperation::kSetPermissions:
      return kVfsNeedsNoPermission;
  }
  return kVfsNeedsRead | kVfsNeedsWrite | kVfsNeedsExecute;
}

}  // namespace ooos::module

#endif  // OOOS_MODULE_VFS_AUTHORIZATION_H_
