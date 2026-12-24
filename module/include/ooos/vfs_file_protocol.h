#ifndef OOOS_MODULE_VFS_FILE_PROTOCOL_H_
#define OOOS_MODULE_VFS_FILE_PROTOCOL_H_

#include <stdint.h>

#include "ooos/filesystem_protocol.h"

namespace ooos::module {

constexpr uint8_t kVfsFileProtocolVersion = 1;
constexpr uint32_t kVfsFileRequestHeaderBytes = 18;
constexpr uint32_t kVfsFileReplyHeaderBytes = 12;
constexpr uint32_t kVfsFileMaximumMessageBytes =
    kVfsFileRequestHeaderBytes + kFilesystemMaximumPath +
    kFilesystemMaximumName + kFilesystemMaximumDataBytes;

enum class VfsFileOperation : uint8_t { kRead = 1 };

struct VfsFileRequest {
  uint8_t version;
  uint32_t request_id;
  VfsFileOperation operation;
  uint32_t reply_endpoint;
  uint32_t path_length;
  char path[kFilesystemMaximumPath + 1];
  uint32_t name_length;
  char name[kFilesystemMaximumName + 1];
  uint32_t offset;
  uint32_t maximum_result_length;
};

struct VfsFileReply {
  uint8_t version;
  uint32_t request_id;
  FilesystemStatus status;
  uint32_t total_length;
  uint32_t data_length;
  uint8_t data[kFilesystemMaximumDataBytes];
};

enum class VfsFileProtocolStatus { kOk, kBufferTooSmall, kMalformed, kInvalidRequest };

VfsFileProtocolStatus EncodeVfsFileRequest(const VfsFileRequest& request,
                                           uint8_t* output,
                                           uint32_t capacity,
                                           uint32_t* length);
VfsFileProtocolStatus DecodeVfsFileRequest(const uint8_t* input,
                                           uint32_t length,
                                           VfsFileRequest* request);
VfsFileProtocolStatus EncodeVfsFileReply(const VfsFileReply& reply,
                                         uint8_t* output,
                                         uint32_t capacity,
                                         uint32_t* length);
VfsFileProtocolStatus DecodeVfsFileReply(const uint8_t* input,
                                         uint32_t length,
                                         VfsFileReply* reply);

}  // namespace ooos::module

#endif  // OOOS_MODULE_VFS_FILE_PROTOCOL_H_
