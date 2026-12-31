#include "ooos/block_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {
namespace {

bool ValidOperation(BlockOperation operation) {
  const uint8_t value = static_cast<uint8_t>(operation);
  return value >= static_cast<uint8_t>(BlockOperation::kGeometry) &&
         value <= static_cast<uint8_t>(BlockOperation::kFlush);
}

bool ValidRequest(const BlockRequest& request) {
  if (request.version != kBlockProtocolVersion ||
      !ValidOperation(request.operation) || request.reply_endpoint == 0 ||
      request.data_length > kBlockMaximumTransferBytes) {
    return false;
  }
  switch (request.operation) {
    case BlockOperation::kGeometry:
    case BlockOperation::kFlush:
      return request.first_block == 0 && request.block_count == 0 &&
             request.data_length == 0;
    case BlockOperation::kRead:
      return request.block_count != 0 &&
             request.block_count <= kBlockMaximumBlocksPerRequest &&
             request.data_length == 0;
    case BlockOperation::kWrite:
      return request.block_count != 0 &&
             request.block_count <= kBlockMaximumBlocksPerRequest &&
             request.data_length != 0;
  }
  return false;
}

bool ValidStatus(BlockStatus status) {
  return static_cast<uint8_t>(status) <=
         static_cast<uint8_t>(BlockStatus::kPermissionDenied);
}

bool ValidReply(const BlockReply& reply) {
  if (reply.version != kBlockProtocolVersion || !ValidStatus(reply.status) ||
      reply.transferred_bytes > kBlockMaximumTransferBytes) {
    return false;
  }
  return reply.status == BlockStatus::kOk || reply.transferred_bytes == 0;
}

}  // namespace

BlockProtocolStatus EncodeBlockRequest(const BlockRequest& request,
                                       uint8_t* output, uint32_t capacity,
                                       uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidRequest(request))
    return BlockProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length = kBlockRequestHeaderBytes + request.data_length;
  if (capacity < encoded_length) return BlockProtocolStatus::kBufferTooSmall;
  output[0] = request.version;
  wire::Write32(output + 1, request.request_id);
  output[5] = static_cast<uint8_t>(request.operation);
  wire::Write32(output + 6, request.reply_endpoint);
  wire::Write64(output + 10, request.first_block);
  wire::Write32(output + 18, request.block_count);
  wire::Write16(output + 22, static_cast<uint16_t>(request.data_length));
  for (uint32_t index = 0; index < request.data_length; ++index)
    output[kBlockRequestHeaderBytes + index] = request.data[index];
  *length = encoded_length;
  return BlockProtocolStatus::kOk;
}

BlockProtocolStatus DecodeBlockRequest(const uint8_t* input, uint32_t length,
                                       BlockRequest* request) {
  if (input == nullptr || request == nullptr ||
      length < kBlockRequestHeaderBytes || length > kBlockMaximumMessageBytes ||
      input[0] != kBlockProtocolVersion || input[5] < 1 || input[5] > 4) {
    return BlockProtocolStatus::kMalformed;
  }
  const uint32_t data_length = wire::Read16(input + 22);
  if (data_length > kBlockMaximumTransferBytes ||
      length != kBlockRequestHeaderBytes + data_length) {
    return BlockProtocolStatus::kMalformed;
  }
  *request = BlockRequest{};
  request->version = input[0];
  request->request_id = wire::Read32(input + 1);
  request->operation = static_cast<BlockOperation>(input[5]);
  request->reply_endpoint = wire::Read32(input + 6);
  request->first_block = wire::Read64(input + 10);
  request->block_count = wire::Read32(input + 18);
  request->data_length = data_length;
  for (uint32_t index = 0; index < data_length; ++index)
    request->data[index] = input[kBlockRequestHeaderBytes + index];
  return ValidRequest(*request) ? BlockProtocolStatus::kOk
                               : BlockProtocolStatus::kMalformed;
}

BlockProtocolStatus EncodeBlockReply(const BlockReply& reply, uint8_t* output,
                                     uint32_t capacity, uint32_t* length) {
  if (output == nullptr || length == nullptr || !ValidReply(reply))
    return BlockProtocolStatus::kInvalidRequest;
  const uint32_t encoded_length =
      kBlockReplyHeaderBytes + reply.transferred_bytes;
  if (capacity < encoded_length) return BlockProtocolStatus::kBufferTooSmall;
  output[0] = reply.version;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  wire::Write32(output + 6, reply.block_size);
  wire::Write64(output + 10, reply.total_blocks);
  wire::Write16(output + 18, static_cast<uint16_t>(reply.transferred_bytes));
  wire::Write32(output + 20, 0);
  for (uint32_t index = 0; index < reply.transferred_bytes; ++index)
    output[kBlockReplyHeaderBytes + index] = reply.data[index];
  *length = encoded_length;
  return BlockProtocolStatus::kOk;
}

BlockProtocolStatus DecodeBlockReply(const uint8_t* input, uint32_t length,
                                     BlockReply* reply) {
  if (input == nullptr || reply == nullptr ||
      length < kBlockReplyHeaderBytes ||
      length > kBlockReplyHeaderBytes + kBlockMaximumTransferBytes ||
      input[0] != kBlockProtocolVersion ||
      input[5] > static_cast<uint8_t>(BlockStatus::kPermissionDenied) ||
      wire::Read32(input + 20) != 0) {
    return BlockProtocolStatus::kMalformed;
  }
  const uint32_t transferred = wire::Read16(input + 18);
  if (transferred > kBlockMaximumTransferBytes ||
      length != kBlockReplyHeaderBytes + transferred) {
    return BlockProtocolStatus::kMalformed;
  }
  *reply = BlockReply{};
  reply->version = input[0];
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<BlockStatus>(input[5]);
  reply->block_size = wire::Read32(input + 6);
  reply->total_blocks = wire::Read64(input + 10);
  reply->transferred_bytes = transferred;
  for (uint32_t index = 0; index < transferred; ++index)
    reply->data[index] = input[kBlockReplyHeaderBytes + index];
  return ValidReply(*reply) ? BlockProtocolStatus::kOk
                            : BlockProtocolStatus::kMalformed;
}

}  // namespace ooos::module
