#ifndef OOOS_MODULE_BLOCK_PROTOCOL_H_
#define OOOS_MODULE_BLOCK_PROTOCOL_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint8_t kBlockProtocolVersion = 1;
constexpr uint32_t kBlockRequestHeaderBytes = 24;
constexpr uint32_t kBlockReplyHeaderBytes = 24;
constexpr uint32_t kBlockMaximumTransferBytes = 4096;
constexpr uint32_t kBlockMaximumBlocksPerRequest = 8;
constexpr uint32_t kBlockMaximumMessageBytes =
    kBlockRequestHeaderBytes + kBlockMaximumTransferBytes;

enum class BlockOperation : uint8_t {
  kGeometry = 1,
  kRead = 2,
  kWrite = 3,
  kFlush = 4,
};

enum class BlockStatus : uint8_t {
  kOk = 0,
  kInvalidRequest = 1,
  kOutOfRange = 2,
  kReadOnly = 3,
  kIoError = 4,
  kUnsupported = 5,
  kPermissionDenied = 6,
};

struct BlockRequest {
  uint8_t version;
  uint32_t request_id;
  BlockOperation operation;
  uint32_t reply_endpoint;
  uint64_t first_block;
  uint32_t block_count;
  uint32_t data_length;
  uint8_t data[kBlockMaximumTransferBytes];
};

struct BlockReply {
  uint8_t version;
  uint32_t request_id;
  BlockStatus status;
  uint32_t block_size;
  uint64_t total_blocks;
  uint32_t transferred_bytes;
  uint8_t data[kBlockMaximumTransferBytes];
};

enum class BlockProtocolStatus { kOk, kBufferTooSmall, kMalformed, kInvalidRequest };

BlockProtocolStatus EncodeBlockRequest(const BlockRequest& request,
                                       uint8_t* output, uint32_t capacity,
                                       uint32_t* length);
BlockProtocolStatus DecodeBlockRequest(const uint8_t* input, uint32_t length,
                                       BlockRequest* request);
BlockProtocolStatus EncodeBlockReply(const BlockReply& reply, uint8_t* output,
                                     uint32_t capacity, uint32_t* length);
BlockProtocolStatus DecodeBlockReply(const uint8_t* input, uint32_t length,
                                     BlockReply* reply);

}  // namespace ooos::module

#endif  // OOOS_MODULE_BLOCK_PROTOCOL_H_
