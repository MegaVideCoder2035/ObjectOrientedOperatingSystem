#include "ooos/vfs_object_dispatcher.h"

namespace ooos::module {

VfsObjectDispatchStatus DispatchVfsObjectRequest(
    const uint8_t* input, uint32_t input_length, uint64_t sender,
    uint64_t reply_owner, VfsObjectHandler handler, void* context,
    VfsObjectReply* reply) {
  if (reply == nullptr) return VfsObjectDispatchStatus::kMalformed;

  VfsObjectRequest request{};
  if (DecodeVfsObjectRequest(input, input_length, &request) !=
      VfsObjectProtocolStatus::kOk) {
    return VfsObjectDispatchStatus::kMalformed;
  }
  if (sender == 0 || sender != reply_owner)
    return VfsObjectDispatchStatus::kReplyOwnerMismatch;
  if (handler == nullptr) return VfsObjectDispatchStatus::kHandlerUnavailable;

  *reply = VfsObjectReply{};
  reply->version = kVfsObjectProtocolVersion;
  reply->request_id = request.request_id;
  reply->status = handler(sender, request, reply, context);
  if (reply->status > VfsObjectStatus::kDirectoryNotEmpty ||
      reply->payload_length >
          kVfsObjectMaximumMessageBytes - kVfsObjectReplyHeaderBytes) {
    *reply = VfsObjectReply{};
    return VfsObjectDispatchStatus::kInvalidHandlerReply;
  }
  reply->version = kVfsObjectProtocolVersion;
  reply->request_id = request.request_id;
  return VfsObjectDispatchStatus::kOk;
}

}  // namespace ooos::module
