#ifndef OOOS_KERNEL_FOLDER_PROTOCOL_H_
#define OOOS_KERNEL_FOLDER_PROTOCOL_H_

#include <stdint.h>

#include "ooos/service.h"

namespace ooos {

// Wire format and prototype limits are documented in
// docs/protocols/folder_protocol.md.
constexpr uint32_t kMaximumFolderMessageSize = 64;
constexpr uint8_t kFolderProtocolVersion = 2;

struct FolderRequestMessage {
  FolderRequest request;
  FolderId folder;
  ServiceId service;
  uint32_t reply_endpoint;
  uint32_t name_length;
  char name[kMaximumFolderPath + 1];
  uint8_t version;
  uint32_t request_id;
};

struct FolderReplyMessage {
  ServiceStatus status;
  FolderId folder;
  ServiceId service;
  EndpointId endpoint;
  uint8_t version;
  uint32_t request_id;
};

enum class FolderProtocolStatus {
  kOk,
  kBufferTooSmall,
  kMalformed,
  kInvalidRequest,
};

FolderProtocolStatus EncodeFolderRequest(const FolderRequestMessage& request,
                                          uint8_t* output, uint32_t capacity,
                                          uint32_t* length);
FolderProtocolStatus DecodeFolderRequest(const uint8_t* input, uint32_t length,
                                          FolderRequestMessage* request);
FolderProtocolStatus EncodeFolderReply(const FolderReplyMessage& reply,
                                        uint8_t* output, uint32_t capacity,
                                        uint32_t* length);
FolderProtocolStatus DecodeFolderReply(const uint8_t* input, uint32_t length,
                                        FolderReplyMessage* reply);

}  // namespace ooos

#endif  // OOOS_KERNEL_FOLDER_PROTOCOL_H_
