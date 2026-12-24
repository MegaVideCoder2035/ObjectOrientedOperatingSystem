#ifndef OOOS_KERNEL_FOLDER_PROTOCOL_H_
#define OOOS_KERNEL_FOLDER_PROTOCOL_H_

#include <stdint.h>

#include "ooos/service.h"

namespace ooos {

// Wire format and prototype limits are documented in
// docs/protocols/folder_protocol.md.
constexpr uint32_t kMaximumFolderMountParameterBytes = 48;
constexpr uint32_t kFolderRequestHeaderBytes = 20;
constexpr uint32_t kMaximumFolderMessageSize = kFolderRequestHeaderBytes +
                                               kMaximumFolderPath +
                                               kMaximumFolderMountParameterBytes;
constexpr uint8_t kFolderProtocolVersion = 3;

struct FolderRequestMessage {
  FolderRequest request;
  FolderId folder;
  ServiceId service;
  uint32_t reply_endpoint;
  uint32_t name_length;
  char name[kMaximumFolderPath + 1];
  // For kMount, `service` is the filesystem-type driver's public endpoint.
  // Parameters are opaque to VFS and are forwarded to that driver.
  uint32_t parameter_length;
  uint8_t parameters[kMaximumFolderMountParameterBytes];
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
