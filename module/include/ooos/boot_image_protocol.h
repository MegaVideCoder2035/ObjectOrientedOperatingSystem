#ifndef OOOS_MODULE_BOOT_IMAGE_PROTOCOL_H_
#define OOOS_MODULE_BOOT_IMAGE_PROTOCOL_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint8_t kBootImageProtocolVersion = 1;
constexpr uint8_t kBootImageReadOperation = 1;
constexpr uint32_t kBootImageRequestBytes = 16;
constexpr uint32_t kBootImageReplyHeaderBytes = 12;
constexpr uint32_t kBootImageMaximumReadBytes = 1024;
constexpr uint32_t kBootImageMaximumReplyBytes =
    kBootImageReplyHeaderBytes + kBootImageMaximumReadBytes;

enum class BootImageStatus : uint8_t { kOk = 0 };

struct BootImageReadRequest {
  uint32_t request_id;
  uint32_t reply_endpoint;
  uint32_t offset;
  uint16_t capacity;
};

struct BootImageReadReply {
  uint32_t request_id;
  BootImageStatus status;
  uint32_t image_size;
  const uint8_t* bytes;
  uint16_t length;
};

inline uint16_t ReadBootImageU16(const uint8_t* bytes) {
  return static_cast<uint16_t>(bytes[0]) |
         static_cast<uint16_t>(static_cast<uint16_t>(bytes[1]) << 8);
}

inline uint32_t ReadBootImageU32(const uint8_t* bytes) {
  return static_cast<uint32_t>(bytes[0]) |
         (static_cast<uint32_t>(bytes[1]) << 8) |
         (static_cast<uint32_t>(bytes[2]) << 16) |
         (static_cast<uint32_t>(bytes[3]) << 24);
}

inline void WriteBootImageU16(uint8_t* bytes, uint16_t value) {
  bytes[0] = static_cast<uint8_t>(value);
  bytes[1] = static_cast<uint8_t>(value >> 8);
}

inline void WriteBootImageU32(uint8_t* bytes, uint32_t value) {
  bytes[0] = static_cast<uint8_t>(value);
  bytes[1] = static_cast<uint8_t>(value >> 8);
  bytes[2] = static_cast<uint8_t>(value >> 16);
  bytes[3] = static_cast<uint8_t>(value >> 24);
}

inline bool DecodeBootImageReadRequest(const uint8_t* input, uint32_t length,
                                       BootImageReadRequest* request) {
  if (input == nullptr || request == nullptr || length != kBootImageRequestBytes ||
      input[0] != kBootImageProtocolVersion ||
      input[1] != kBootImageReadOperation) {
    return false;
  }
  const uint32_t reply_endpoint = ReadBootImageU32(input + 6);
  const uint16_t capacity = ReadBootImageU16(input + 14);
  if (reply_endpoint == 0 || capacity == 0 ||
      capacity > kBootImageMaximumReadBytes) {
    return false;
  }
  *request = BootImageReadRequest{ReadBootImageU32(input + 2), reply_endpoint,
                                  ReadBootImageU32(input + 10), capacity};
  return true;
}

inline bool EncodeBootImageReadRequest(const BootImageReadRequest& request,
                                       uint8_t* output, uint32_t capacity) {
  if (output == nullptr || capacity < kBootImageRequestBytes ||
      request.reply_endpoint == 0 || request.capacity == 0 ||
      request.capacity > kBootImageMaximumReadBytes) {
    return false;
  }
  output[0] = kBootImageProtocolVersion;
  output[1] = kBootImageReadOperation;
  WriteBootImageU32(output + 2, request.request_id);
  WriteBootImageU32(output + 6, request.reply_endpoint);
  WriteBootImageU32(output + 10, request.offset);
  WriteBootImageU16(output + 14, request.capacity);
  return true;
}

inline bool EncodeBootImageReadReply(uint32_t request_id,
                                     BootImageStatus status,
                                     uint32_t image_size, const uint8_t* bytes,
                                     uint16_t length, uint8_t* output,
                                     uint32_t capacity,
                                     uint32_t* output_length) {
  if (output == nullptr || output_length == nullptr ||
      (bytes == nullptr && length != 0) ||
      status != BootImageStatus::kOk ||
      length > kBootImageMaximumReadBytes ||
      capacity < kBootImageReplyHeaderBytes + length) {
    return false;
  }
  output[0] = kBootImageProtocolVersion;
  output[1] = static_cast<uint8_t>(status);
  WriteBootImageU32(output + 2, request_id);
  WriteBootImageU32(output + 6, image_size);
  WriteBootImageU16(output + 10, length);
  for (uint16_t index = 0; index < length; ++index)
    output[kBootImageReplyHeaderBytes + index] = bytes[index];
  *output_length = kBootImageReplyHeaderBytes + length;
  return true;
}

inline bool DecodeBootImageReadReply(const uint8_t* input, uint32_t length,
                                     BootImageReadReply* reply) {
  if (input == nullptr || reply == nullptr ||
      length < kBootImageReplyHeaderBytes ||
      input[0] != kBootImageProtocolVersion || input[1] != 0) {
    return false;
  }
  const uint16_t data_length = ReadBootImageU16(input + 10);
  if (data_length > kBootImageMaximumReadBytes ||
      length != kBootImageReplyHeaderBytes + data_length) {
    return false;
  }
  *reply = BootImageReadReply{
      ReadBootImageU32(input + 2), static_cast<BootImageStatus>(input[1]),
      ReadBootImageU32(input + 6), input + kBootImageReplyHeaderBytes,
      data_length};
  return true;
}

}  // namespace ooos::module

#endif  // OOOS_MODULE_BOOT_IMAGE_PROTOCOL_H_
