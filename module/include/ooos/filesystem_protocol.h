#ifndef OOOS_MODULE_FILESYSTEM_PROTOCOL_H_
#define OOOS_MODULE_FILESYSTEM_PROTOCOL_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint8_t kFilesystemProtocolVersion = 1;
constexpr uint32_t kFilesystemMaximumPath = 44;
constexpr uint32_t kFilesystemMaximumName = 31;
constexpr uint32_t kFilesystemMaximumMountParameterBytes = 48;
constexpr uint32_t kFilesystemMaximumDataBytes = 45;
constexpr uint32_t kFilesystemRequestHeaderBytes = 28;
constexpr uint32_t kFilesystemReplyHeaderBytes = 22;
constexpr uint32_t kFilesystemMaximumMessageBytes =
    kFilesystemRequestHeaderBytes + kFilesystemMaximumPath +
    kFilesystemMaximumName + kFilesystemMaximumMountParameterBytes +
    kFilesystemMaximumDataBytes;

enum class FilesystemOperation : uint8_t {
  kMount = 1,
  kUnmount = 2,
  kEnumerate = 3,
  kLookup = 4,
  kRead = 5,
  kCreate = 6,
  kWrite = 7,
  kFlush = 8,
  kCreateDirectory = 9,
};

enum class FilesystemStatus : uint8_t {
  kOk = 0,
  kEnd = 1,
  kInvalidRequest = 2,
  kNotFound = 3,
  kAlreadyExists = 4,
  kReadOnly = 5,
  kNoSpace = 6,
  kIoError = 7,
  kPermissionDenied = 8,
};

enum class FilesystemEntryType : uint8_t { kNone = 0, kDirectory = 1, kFile = 2 };

struct FilesystemRequest {
  FilesystemOperation operation;
  uint32_t mount_instance;
  uint32_t object;
  uint32_t offset;
  uint32_t reply_endpoint;
  uint32_t maximum_result_length;
  uint32_t path_length;
  char path[kFilesystemMaximumPath + 1];
  uint32_t name_length;
  char name[kFilesystemMaximumName + 1];
  uint32_t parameter_length;
  uint8_t parameters[kFilesystemMaximumMountParameterBytes];
  uint32_t data_length;
  uint8_t data[kFilesystemMaximumDataBytes];
  uint8_t version;
  uint32_t request_id;
};

struct FilesystemReply {
  FilesystemStatus status;
  uint32_t object;
  uint32_t total_length;
  uint32_t cursor;
  FilesystemEntryType entry_type;
  uint32_t name_length;
  char name[kFilesystemMaximumName + 1];
  uint32_t data_length;
  uint8_t data[kFilesystemMaximumDataBytes];
  uint8_t version;
  uint32_t request_id;
};

enum class FilesystemProtocolStatus { kOk, kBufferTooSmall, kMalformed, kInvalidRequest };

FilesystemProtocolStatus EncodeFilesystemRequest(const FilesystemRequest& request,
                                                   uint8_t* output,
                                                   uint32_t capacity,
                                                   uint32_t* length);
FilesystemProtocolStatus DecodeFilesystemRequest(const uint8_t* input,
                                                   uint32_t length,
                                                   FilesystemRequest* request);
FilesystemProtocolStatus EncodeFilesystemReply(const FilesystemReply& reply,
                                                 uint8_t* output,
                                                 uint32_t capacity,
                                                 uint32_t* length);
FilesystemProtocolStatus DecodeFilesystemReply(const uint8_t* input,
                                                 uint32_t length,
                                                 FilesystemReply* reply);

}  // namespace ooos::module

#endif  // OOOS_MODULE_FILESYSTEM_PROTOCOL_H_
