#ifndef OOOS_MODULE_VFS_OBJECT_DISPATCHER_H_
#define OOOS_MODULE_VFS_OBJECT_DISPATCHER_H_

#include <stdint.h>

#include "ooos/vfs_object_protocol.h"

namespace ooos::module {

using VfsObjectHandler = VfsObjectStatus (*) (
    uint64_t sender, const VfsObjectRequest& request, VfsObjectReply* reply,
    void* context);

enum class VfsObjectDispatchStatus {
  kOk,
  kMalformed,
  kReplyOwnerMismatch,
  kHandlerUnavailable,
  kInvalidHandlerReply,
};

// Decodes the envelope, enforces reply-endpoint ownership using trusted
// metadata supplied by the caller, then invokes a mockable storage/namespace
// handler. Operation payloads remain opaque at this boundary.
VfsObjectDispatchStatus DispatchVfsObjectRequest(
    const uint8_t* input, uint32_t input_length, uint64_t sender,
    uint64_t reply_owner, VfsObjectHandler handler, void* context,
    VfsObjectReply* reply);

}  // namespace ooos::module

#endif  // OOOS_MODULE_VFS_OBJECT_DISPATCHER_H_
