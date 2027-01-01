#ifndef OOOS_MODULE_VFS_OBJECT_OPERATIONS_H_
#define OOOS_MODULE_VFS_OBJECT_OPERATIONS_H_

#include <stdint.h>

#include "ooos/vfs_object_protocol.h"

namespace ooos::module {

constexpr uint32_t kVfsObjectMaximumComponentBytes = 31;
constexpr uint32_t kVfsObjectMaximumListEntries = 128;
constexpr uint32_t kVfsObjectListRequestBytes = 14;
constexpr uint32_t kVfsObjectLookupResultBytes = 17;
constexpr uint32_t kVfsObjectListResultHeaderBytes = 10;
constexpr uint32_t kVfsObjectListEntryHeaderBytes = 18;
constexpr uint32_t kVfsObjectTokenBytes = 8;
constexpr uint32_t kVfsObjectOpenResultBytes = 24;
constexpr uint32_t kVfsObjectDescribeResultBytes = 32;
constexpr uint32_t kVfsObjectReadRangeRequestBytes = 20;
constexpr uint32_t kVfsObjectWriteRangeHeaderBytes = 24;
constexpr uint32_t kVfsObjectResizeRequestBytes = 24;
constexpr uint32_t kVfsObjectSetRequestHeaderBytes =
    sizeof(uint64_t) * 2 + sizeof(uint16_t);
constexpr uint32_t kVfsObjectSetFieldLengthOffsetBytes = sizeof(uint64_t) * 2;
constexpr uint32_t kVfsObjectMutationResultBytes = 16;
constexpr uint32_t kVfsObjectGetResultHeaderBytes = sizeof(uint64_t);
constexpr uint32_t kVfsObjectSaveIdBytes = 16;
constexpr uint32_t kVfsObjectSaveFingerprintBytes = 16;
constexpr uint32_t kVfsObjectSaveReceiptBytes =
    kVfsObjectSaveFingerprintBytes + sizeof(uint8_t);
constexpr uint32_t kVfsObjectBeginRequestBytes = sizeof(uint32_t) +
                                                  kVfsObjectSaveIdBytes;

struct VfsObjectTokenRequest {
  uint64_t token;
};

struct VfsObjectBeginRequest {
  uint32_t folder_id;
  const uint8_t* save_id;
};

struct VfsObjectReadRangeRequest {
  uint64_t token;
  uint64_t offset;
  uint32_t length;
};

struct VfsObjectWriteRangeRequest {
  uint64_t token;
  uint64_t expected_revision;
  uint64_t offset;
  const uint8_t* data;
  uint32_t length;
};

struct VfsObjectResizeRequest {
  uint64_t token;
  uint64_t expected_revision;
  uint64_t size;
};

struct VfsObjectGetRequest {
  uint64_t token;
  const uint8_t* field_name;
  uint16_t field_name_length;
};

struct VfsObjectSetRequest {
  uint64_t token;
  uint64_t expected_revision;
  const uint8_t* field_name;
  uint16_t field_name_length;
  const uint8_t* encoded_value;
  uint16_t encoded_value_length;
};

struct VfsObjectSetPermissionsRequest {
  uint64_t token;
  uint64_t expected_revision;
  const uint8_t* encoded_value;
  uint16_t encoded_value_length;
};

struct VfsObjectGetResult {
  uint64_t revision;
  const uint8_t* encoded_value;
  uint32_t encoded_value_length;
};

enum class VfsObjectTargetKind : uint8_t { kDirectory = 1, kFile = 2 };

struct VfsObjectComponentRequest {
  uint32_t folder_id;
  uint32_t component_length;
  const char* component;
};

struct VfsObjectMoveRequest {
  uint32_t source_folder_id;
  uint8_t source_name_length;
  const char* source_name;
  uint32_t destination_folder_id;
  uint8_t destination_name_length;
  const char* destination_name;
};

struct VfsObjectListRequest {
  uint32_t folder_id;
  uint64_t cursor_token;
  uint32_t maximum_entries;
};

struct VfsObjectListEntryView {
  VfsObjectTargetKind kind;
  uint8_t name_length;
  uint64_t identity;
  uint64_t size;
  const char* name;
};

struct VfsObjectListResult {
  uint16_t entry_count;
  uint64_t next_cursor;
};

VfsObjectStatus DecodeVfsObjectComponentRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectComponentRequest* request);
VfsObjectStatus DecodeVfsObjectMoveRequest(const uint8_t* payload,
                                           uint32_t length,
                                           VfsObjectMoveRequest* request);
VfsObjectStatus DecodeVfsObjectListRequest(const uint8_t* payload,
                                           uint32_t length,
                                           VfsObjectListRequest* request);
VfsObjectStatus DecodeVfsObjectListResult(
    const uint8_t* payload, uint32_t length, VfsObjectListEntryView* entries,
    uint32_t entry_capacity, VfsObjectListResult* result);
VfsObjectStatus EncodeVfsObjectLookupResult(VfsObjectTargetKind kind,
                                            uint64_t identity,
                                            uint64_t size, uint8_t* output,
                                            uint32_t capacity,
                                            uint32_t* length);
VfsObjectStatus EncodeVfsObjectFolderResult(uint32_t folder_id,
                                            uint8_t* output,
                                            uint32_t capacity,
                                            uint32_t* length);
VfsObjectStatus DecodeVfsObjectTokenRequest(const uint8_t* payload,
                                            uint32_t length,
                                            VfsObjectTokenRequest* request);
VfsObjectStatus DecodeVfsObjectBeginRequest(
    const uint8_t* payload, uint32_t length, VfsObjectBeginRequest* request);
VfsObjectStatus EncodeVfsObjectTransactionResult(uint64_t token,
                                                 uint8_t* output,
                                                 uint32_t capacity,
                                                 uint32_t* length);
VfsObjectStatus DecodeVfsObjectReadRangeRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectReadRangeRequest* request);
VfsObjectStatus DecodeVfsObjectWriteRangeRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectWriteRangeRequest* request);
VfsObjectStatus DecodeVfsObjectResizeRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectResizeRequest* request);
VfsObjectStatus DecodeVfsObjectGetRequest(
    const uint8_t* payload, uint32_t length, VfsObjectGetRequest* request);
VfsObjectStatus DecodeVfsObjectSetRequest(
    const uint8_t* payload, uint32_t length, VfsObjectSetRequest* request);
VfsObjectStatus DecodeVfsObjectSetPermissionsRequest(
    const uint8_t* payload, uint32_t length,
    VfsObjectSetPermissionsRequest* request);
VfsObjectStatus EncodeVfsObjectGetResult(
    uint64_t revision, const uint8_t* encoded_value,
    uint32_t encoded_value_length, uint8_t* output, uint32_t capacity,
    uint32_t* length);
VfsObjectStatus DecodeVfsObjectGetResult(
    const uint8_t* payload, uint32_t length, VfsObjectGetResult* result);
VfsObjectStatus EncodeVfsObjectMutationResult(
    uint64_t revision, uint64_t size, uint8_t* output, uint32_t capacity,
    uint32_t* length);
VfsObjectStatus EncodeVfsObjectOpenResult(uint64_t token, uint64_t size,
                                          uint64_t revision, uint8_t* output,
                                          uint32_t capacity,
                                          uint32_t* length);
VfsObjectStatus EncodeVfsObjectDescribeResult(uint64_t size,
                                              uint64_t revision,
                                              uint64_t identity,
                                              uint32_t mount_instance,
                                              uint8_t* output,
                                              uint32_t capacity,
                                              uint32_t* length);

}  // namespace ooos::module

#endif  // OOOS_MODULE_VFS_OBJECT_OPERATIONS_H_
