#ifndef OOOS_KERNEL_FILE_PROTOCOL_H_
#define OOOS_KERNEL_FILE_PROTOCOL_H_

#include <stdint.h>

#include "ooos/filesystem.h"

namespace ooos {

constexpr uint32_t kMaximumFileProtocolPayload = 48;
constexpr uint32_t kMaximumFileMessageSize = 64;

enum class FileRequest : uint8_t { kCreate = 1, kLookup = 2, kRead = 3, kWrite = 4 };

struct FileRequestMessage {
  FileRequest request;
  uint32_t object;
  uint32_t reply_endpoint;
  uint32_t payload_length;
  uint8_t payload[kMaximumFileProtocolPayload];
};

struct FileReplyMessage {
  FileStatus status;
  FileId file;
  uint32_t content_length;
  uint8_t content[kMaximumFileProtocolPayload];
};

enum class FileProtocolStatus { kOk, kBufferTooSmall, kMalformed, kInvalidRequest };

FileProtocolStatus EncodeFileRequest(const FileRequestMessage& request,
                                     uint8_t* output, uint32_t capacity,
                                     uint32_t* length);
FileProtocolStatus DecodeFileRequest(const uint8_t* input, uint32_t length,
                                     FileRequestMessage* request);
FileProtocolStatus EncodeFileReply(const FileReplyMessage& reply, uint8_t* output,
                                   uint32_t capacity, uint32_t* length);
FileProtocolStatus DecodeFileReply(const uint8_t* input, uint32_t length,
                                   FileReplyMessage* reply);

}  // namespace ooos

#endif  // OOOS_KERNEL_FILE_PROTOCOL_H_
