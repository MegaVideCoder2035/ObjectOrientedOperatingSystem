#ifndef OOOS_MODULE_VFS_OBJECT_PROTOCOL_H_
#define OOOS_MODULE_VFS_OBJECT_PROTOCOL_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint8_t kVfsObjectProtocolVersion = 5;
constexpr uint32_t kVfsObjectMaximumMessageBytes = 16 * 1024;
constexpr uint32_t kVfsObjectMaximumRangeBytes = 12 * 1024;
constexpr uint32_t kVfsObjectRequestHeaderBytes = 20;
constexpr uint32_t kVfsObjectReplyHeaderBytes = 8;
constexpr uint32_t kVfsObjectMaximumPayloadBytes =
    kVfsObjectMaximumMessageBytes - kVfsObjectRequestHeaderBytes;

enum class VfsObjectOperation : uint8_t {
  kLookup = 1,
  kList = 2,
  kCreateDirectory = 3,
  kCreateFile = 4,
  kOpen = 5,
  kDescribe = 6,
  kGet = 7,
  kReadRange = 8,
  kSet = 9,
  kPatch = 10,
  kWriteRange = 11,
  kResize = 12,
  kMove = 13,
  kRemove = 14,
  kBegin = 15,
  kCommit = 16,
  kAbort = 17,
  kQuerySave = 18,
  kSync = 19,
  kMount = 20,
  kUnmount = 21,
  kClose = 22,
  kCloseList = 23,
  kSetPermissions = 24,
};

enum class VfsObjectStatus : uint8_t {
  kOk = 0,
  kInvalidRequest = 1,
  kNotFound = 2,
  kAlreadyExists = 3,
  kPermissionDenied = 4,
  kNoSpace = 5,
  kStaleToken = 6,
  kConflict = 7,
  kInvalidMount = 8,
  kTransactionTooLarge = 9,
  kOutcomeUnknown = 10,
  kUnsupported = 11,
  kIoError = 12,
  kReadOnly = 13,
  kTableFull = 14,
  kDirectoryNotEmpty = 15,
};

struct VfsObjectRequest {
  uint8_t version;
  uint32_t request_id;
  VfsObjectOperation operation;
  uint32_t reply_endpoint;
  uint64_t transaction_id;
  uint32_t payload_length;
  const uint8_t* payload;
};

struct VfsObjectReply {
  uint8_t version;
  uint32_t request_id;
  VfsObjectStatus status;
  uint32_t payload_length;
  const uint8_t* payload;
};

enum class VfsObjectProtocolStatus {
  kOk,
  kBufferTooSmall,
  kMalformed,
  kInvalidRequest,
};

VfsObjectProtocolStatus EncodeVfsObjectRequest(
    const VfsObjectRequest& request, uint8_t* output, uint32_t capacity,
    uint32_t* length);
VfsObjectProtocolStatus DecodeVfsObjectRequest(const uint8_t* input,
                                               uint32_t length,
                                               VfsObjectRequest* request);
VfsObjectProtocolStatus EncodeVfsObjectReply(const VfsObjectReply& reply,
                                             uint8_t* output,
                                             uint32_t capacity,
                                             uint32_t* length);
VfsObjectProtocolStatus DecodeVfsObjectReply(const uint8_t* input,
                                             uint32_t length,
                                             VfsObjectReply* reply);

}  // namespace ooos::module

#endif  // OOOS_MODULE_VFS_OBJECT_PROTOCOL_H_
