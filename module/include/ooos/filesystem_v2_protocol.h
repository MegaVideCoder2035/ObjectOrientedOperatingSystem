#ifndef OOOS_MODULE_FILESYSTEM_V2_PROTOCOL_H_
#define OOOS_MODULE_FILESYSTEM_V2_PROTOCOL_H_

#include <stdint.h>

#include "ooos/request_fingerprint.h"

namespace ooos::module {

constexpr uint8_t kFilesystemV2ProtocolVersion = 2;
constexpr uint32_t kFilesystemV2RequestHeaderBytes = 56;
constexpr uint32_t kFilesystemV2ReplyHeaderBytes = 49;
constexpr uint32_t kFilesystemV2MaximumMessageBytes = 16 * 1024;
constexpr uint32_t kFilesystemV2MaximumRangeBytes = 12 * 1024;
constexpr uint32_t kFilesystemV2MaximumReplyPayloadBytes =
    kFilesystemV2MaximumMessageBytes - kFilesystemV2ReplyHeaderBytes;
constexpr uint32_t kFilesystemV2ReadRangeLengthBytes = sizeof(uint32_t);
constexpr uint32_t kFilesystemV2MaximumComponentBytes = 31;
constexpr uint32_t kFilesystemV2MaximumEnumeratedEntries = 128;
constexpr uint32_t kFilesystemV2SaveIdBytes = 16;
constexpr uint32_t kFilesystemV2RequestFingerprintBytes =
    kRequestFingerprintBytes;
constexpr uint32_t kFilesystemV2SaveReceiptBytes =
    kFilesystemV2RequestFingerprintBytes + sizeof(uint8_t);
constexpr uint32_t kOofsV2MountParameterBytes = 20;

enum class FilesystemV2Operation : uint8_t {
  kMount = 1,
  kUnmount = 2,
  kEnumerate = 3,
  kLookup = 4,
  kReadRange = 5,
  kCreateFile = 6,
  kCreateDirectory = 7,
  kGet = 8,
  kSet = 9,
  kPatch = 10,
  kWriteRange = 11,
  kResize = 12,
  kMove = 13,
  kRemove = 14,
  kBegin = 15,
  kExpect = 16,
  kCommit = 17,
  kAbort = 18,
  kQuerySave = 19,
  kSync = 20,
  kSetPermissions = 21,
};

enum class FilesystemV2Status : uint8_t {
  kOk = 0,
  kEnd = 1,
  kInvalidRequest = 2,
  kNotFound = 3,
  kAlreadyExists = 4,
  kReadOnly = 5,
  kNoSpace = 6,
  kConflict = 7,
  kUnsupported = 8,
  kIoError = 9,
  kPermissionDenied = 10,
  kTransactionTooLarge = 11,
  kOutcomeUnknown = 12,
  kInvalidMount = 13,
  kTableFull = 14,
  kDirectoryNotEmpty = 15,
};

enum class FilesystemV2EntryType : uint8_t {
  kNone = 0,
  kDirectory = 1,
  kFile = 2,
};

enum class FilesystemV2SaveOutcome : uint8_t {
  kCommitted = 1,
  kAborted = 2,
};

// Payloads are borrowed views into the caller's frame. Operation-specific
// payload codecs validate their structure after the envelope is decoded.
struct FilesystemV2Request {
  uint32_t request_id;
  FilesystemV2Operation operation;
  uint32_t mount_instance;
  uint32_t reply_endpoint;
  uint64_t object_id;
  uint64_t parent_id;
  uint64_t expected_revision;
  uint64_t offset;
  uint64_t transaction_id;
  const uint8_t* payload;
  uint16_t payload_length;
};

struct FilesystemV2Reply {
  uint32_t request_id;
  FilesystemV2Status status;
  uint64_t object_id;
  uint64_t transaction_id;
  uint64_t revision;
  uint64_t logical_size;
  uint64_t cursor;
  FilesystemV2EntryType entry_type;
  const uint8_t* payload;
  uint16_t payload_length;
};

struct FilesystemV2FieldRequest {
  const uint8_t* field_name;
  uint16_t field_name_length;
  const uint8_t* encoded_value;
  uint16_t encoded_value_length;
};

struct FilesystemV2ComponentRequest {
  const uint8_t* name;
  uint8_t name_length;
};

struct FilesystemV2CreateObjectRequest {
  const uint8_t* name;
  uint8_t name_length;
  uint64_t owner_user_id;
};

struct FilesystemV2DirectoryEntryView {
  FilesystemV2EntryType type;
  uint64_t object_id;
  uint64_t revision;
  uint64_t logical_size;
  const uint8_t* name;
  uint8_t name_length;
};

struct FilesystemV2MoveRequest {
  const uint8_t* source_name;
  uint8_t source_name_length;
  uint64_t destination_parent_id;
  const uint8_t* name;
  uint8_t name_length;
};

struct OofsV2MountParameters {
  uint32_t block_service_endpoint;
  uint64_t first_logical_block;
  uint64_t logical_block_count;
};

enum class FilesystemV2CodecStatus {
  kOk,
  kBufferTooSmall,
  kMalformed,
  kInvalidFrame,
};

FilesystemV2CodecStatus EncodeFilesystemV2Request(
    const FilesystemV2Request& request, uint8_t* output, uint32_t capacity,
    uint32_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2Request(
    const uint8_t* input, uint32_t length, FilesystemV2Request* request);
FilesystemV2CodecStatus EncodeFilesystemV2Reply(
    const FilesystemV2Reply& reply, uint8_t* output, uint32_t capacity,
    uint32_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2Reply(
    const uint8_t* input, uint32_t length, FilesystemV2Reply* reply);
FilesystemV2CodecStatus ValidateFilesystemV2Request(
    const FilesystemV2Request& request);
FilesystemV2CodecStatus EncodeFilesystemV2GetPayload(
    const uint8_t* field_name, uint16_t field_name_length, uint8_t* output,
    uint32_t capacity, uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2GetPayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2FieldRequest* request);
FilesystemV2CodecStatus EncodeFilesystemV2SetPayload(
    const uint8_t* field_name, uint16_t field_name_length,
    const uint8_t* encoded_value, uint16_t encoded_value_length,
    uint8_t* output, uint32_t capacity, uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2SetPayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2FieldRequest* request);
FilesystemV2CodecStatus ValidateFilesystemV2ValuePayload(
    const uint8_t* payload, uint16_t length);
FilesystemV2CodecStatus ValidateFilesystemV2PatchPayload(
    const uint8_t* payload, uint16_t length);
FilesystemV2CodecStatus EncodeFilesystemV2ComponentPayload(
    const uint8_t* name, uint8_t name_length, uint8_t* output,
    uint32_t capacity, uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2ComponentPayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2ComponentRequest* request);
FilesystemV2CodecStatus EncodeFilesystemV2CreateObjectPayload(
    const uint8_t* name, uint8_t name_length, uint64_t owner_user_id,
    uint8_t* output, uint32_t capacity, uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2CreateObjectPayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2CreateObjectRequest* request);
FilesystemV2CodecStatus EncodeFilesystemV2EnumerationLimit(
    uint16_t maximum_entries, uint8_t* output, uint32_t capacity,
    uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2EnumerationLimit(
    const uint8_t* payload, uint16_t length, uint16_t* maximum_entries);
FilesystemV2CodecStatus EncodeFilesystemV2DirectoryPage(
    const FilesystemV2DirectoryEntryView* entries, uint16_t entry_count,
    uint8_t* output, uint32_t capacity, uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2DirectoryPage(
    const uint8_t* payload, uint16_t length,
    FilesystemV2DirectoryEntryView* entries, uint16_t entry_capacity,
    uint16_t* entry_count);
FilesystemV2CodecStatus EncodeFilesystemV2ReadRangeLength(
    uint32_t requested_length, uint8_t* output, uint32_t capacity,
    uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2ReadRangeLength(
    const uint8_t* payload, uint16_t length, uint32_t* requested_length);
FilesystemV2CodecStatus ValidateFilesystemV2WriteRangePayload(
    const uint8_t* payload, uint16_t length);
FilesystemV2CodecStatus EncodeFilesystemV2ResizeLength(
    uint64_t requested_size, uint8_t* output, uint32_t capacity,
    uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2ResizeLength(
    const uint8_t* payload, uint16_t length, uint64_t* requested_size);
FilesystemV2CodecStatus EncodeFilesystemV2MovePayload(
    const uint8_t* source_name, uint8_t source_name_length,
    uint64_t destination_parent_id, const uint8_t* destination_name,
    uint8_t destination_name_length, uint8_t* output, uint32_t capacity,
    uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2MovePayload(
    const uint8_t* payload, uint16_t length,
    FilesystemV2MoveRequest* request);
FilesystemV2CodecStatus EncodeFilesystemV2SaveId(
    const uint8_t save_id[kFilesystemV2SaveIdBytes], uint8_t* output,
    uint32_t capacity, uint16_t* length);
FilesystemV2CodecStatus DecodeFilesystemV2SaveId(
    const uint8_t* payload, uint16_t length,
    const uint8_t** save_id);
FilesystemV2CodecStatus ValidateFilesystemV2EmptyPayload(
    const uint8_t* payload, uint16_t length);
FilesystemV2CodecStatus EncodeOofsV2MountParameters(
    const OofsV2MountParameters& parameters, uint8_t* output,
    uint32_t capacity, uint16_t* length);
FilesystemV2CodecStatus DecodeOofsV2MountParameters(
    const uint8_t* payload, uint16_t length,
    OofsV2MountParameters* parameters);

}  // namespace ooos::module

#endif  // OOOS_MODULE_FILESYSTEM_V2_PROTOCOL_H_
