#include "ooos/vga_text_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {

bool EncodeVgaTextWriteRequest(uint32_t request_id, uint32_t reply_endpoint,
                               uint16_t row, uint16_t column,
                               uint16_t cell_count,
                               const uint8_t* cell_bytes, uint8_t* output,
                               uint32_t capacity, uint32_t* length) {
  if (reply_endpoint == 0 || row >= kVgaTextRows ||
      column >= kVgaTextColumns || cell_count == 0 ||
      cell_count > kVgaTextMaximumCells ||
      cell_count > kVgaTextColumns - column || cell_bytes == nullptr ||
      output == nullptr || length == nullptr) {
    return false;
  }
  const uint32_t request_length =
      kVgaTextCommandHeaderBytes + cell_count * sizeof(uint16_t);
  if (capacity < request_length) return false;
  output[0] = kVgaTextProtocolVersion;
  wire::Write32(output + 1, request_id);
  output[5] = static_cast<uint8_t>(VgaTextOperation::kWriteCells);
  wire::Write32(output + 6, reply_endpoint);
  output[10] = static_cast<uint8_t>(row);
  output[11] = static_cast<uint8_t>(column);
  output[12] = static_cast<uint8_t>(cell_count);
  output[13] = 0;
  for (uint16_t index = 0; index < cell_count * sizeof(uint16_t); ++index)
    output[kVgaTextCommandHeaderBytes + index] = cell_bytes[index];
  *length = request_length;
  return true;
}

bool EncodeVgaTextCursorRequest(uint32_t request_id, uint32_t reply_endpoint,
                                uint16_t row, uint16_t column, bool visible,
                                uint8_t* output, uint32_t capacity,
                                uint32_t* length) {
  if (reply_endpoint == 0 || row >= kVgaTextRows ||
      column >= kVgaTextColumns || output == nullptr || length == nullptr ||
      capacity < kVgaTextCommandHeaderBytes) {
    return false;
  }
  output[0] = kVgaTextProtocolVersion;
  wire::Write32(output + 1, request_id);
  output[5] = static_cast<uint8_t>(VgaTextOperation::kSetCursor);
  wire::Write32(output + 6, reply_endpoint);
  output[10] = static_cast<uint8_t>(row);
  output[11] = static_cast<uint8_t>(column);
  output[12] = visible ? 1 : 0;
  output[13] = 0;
  *length = kVgaTextCommandHeaderBytes;
  return true;
}

bool EncodeVgaTextModeRequest(uint32_t request_id, uint32_t reply_endpoint,
                              uint8_t mode, uint8_t* output,
                              uint32_t capacity, uint32_t* length) {
  if (reply_endpoint == 0 || mode != kVgaTextMode80x25 || output == nullptr ||
      length == nullptr || capacity < kVgaTextCommandHeaderBytes) {
    return false;
  }
  output[0] = kVgaTextProtocolVersion;
  wire::Write32(output + 1, request_id);
  output[5] = static_cast<uint8_t>(VgaTextOperation::kSetMode);
  wire::Write32(output + 6, reply_endpoint);
  output[10] = 0;
  output[11] = 0;
  output[12] = mode;
  output[13] = 0;
  *length = kVgaTextCommandHeaderBytes;
  return true;
}

bool DecodeVgaTextRequest(const uint8_t* input, uint32_t length,
                          VgaTextRequest* request) {
  if (input == nullptr || request == nullptr ||
      length < kVgaTextCommandHeaderBytes ||
      input[0] != kVgaTextProtocolVersion) {
    return false;
  }
  const auto operation = static_cast<VgaTextOperation>(input[5]);
  const uint32_t reply_endpoint = wire::Read32(input + 6);
  const uint16_t row = input[10];
  const uint16_t column = input[11];
  if (reply_endpoint == 0 || row >= kVgaTextRows ||
      column >= kVgaTextColumns) {
    return false;
  }
  VgaTextRequest decoded{};
  decoded.request_id = wire::Read32(input + 1);
  decoded.operation = operation;
  decoded.reply_endpoint = reply_endpoint;
  decoded.row = row;
  decoded.column = column;
  if (operation == VgaTextOperation::kWriteCells) {
    if (length < kVgaTextCommandHeaderBytes || input[13] != 0) {
      return false;
    }
    const uint16_t count = input[12];
    if (count == 0 || count > kVgaTextMaximumCells ||
        count > kVgaTextColumns - column ||
        length != kVgaTextCommandHeaderBytes + count * sizeof(uint16_t)) {
      return false;
    }
    decoded.cell_count = count;
    decoded.cell_bytes = input + kVgaTextCommandHeaderBytes;
  } else if (operation == VgaTextOperation::kSetCursor) {
    if (length != kVgaTextCommandHeaderBytes || input[12] > 1 ||
        input[13] != 0) {
      return false;
    }
    decoded.cursor_visible = input[12] != 0;
  } else if (operation == VgaTextOperation::kSetMode) {
    if (length != kVgaTextCommandHeaderBytes || input[10] != 0 ||
        input[11] != 0 || input[12] != kVgaTextMode80x25 || input[13] != 0) {
      return false;
    }
    decoded.mode = input[12];
  } else {
    return false;
  }
  *request = decoded;
  return true;
}

bool EncodeVgaTextReply(const VgaTextReply& reply, uint8_t* output,
                        uint32_t capacity, uint32_t* length) {
  if (output == nullptr || length == nullptr ||
      static_cast<uint8_t>(reply.status) >
          static_cast<uint8_t>(VgaTextStatus::kDeviceUnavailable) ||
      capacity < kVgaTextReplyBytes) {
    return false;
  }
  output[0] = kVgaTextProtocolVersion;
  wire::Write32(output + 1, reply.request_id);
  output[5] = static_cast<uint8_t>(reply.status);
  *length = kVgaTextReplyBytes;
  return true;
}

bool DecodeVgaTextReply(const uint8_t* input, uint32_t length,
                        VgaTextReply* reply) {
  if (input == nullptr || reply == nullptr || length != kVgaTextReplyBytes ||
      input[0] != kVgaTextProtocolVersion ||
      input[5] > static_cast<uint8_t>(VgaTextStatus::kDeviceUnavailable)) {
    return false;
  }
  reply->request_id = wire::Read32(input + 1);
  reply->status = static_cast<VgaTextStatus>(input[5]);
  return true;
}

}  // namespace ooos::module
