#ifndef OOOS_MODULE_SMOKE_PROTOCOL_H_
#define OOOS_MODULE_SMOKE_PROTOCOL_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint32_t kEchoRequestHeaderBytes = 8;
constexpr uint32_t kEchoReplyHeaderBytes = 4;
constexpr uint32_t kEchoMaximumPayloadBytes = 56;
constexpr uint32_t kEchoMaximumMessageBytes = 64;

struct EchoRequestView {
  uint32_t reply_endpoint;
  const uint8_t* payload;
  uint32_t payload_length;
};

inline uint32_t ReadLittleEndian32(const uint8_t* bytes) {
  return static_cast<uint32_t>(bytes[0]) |
         (static_cast<uint32_t>(bytes[1]) << 8) |
         (static_cast<uint32_t>(bytes[2]) << 16) |
         (static_cast<uint32_t>(bytes[3]) << 24);
}

inline void WriteLittleEndian32(uint8_t* bytes, uint32_t value) {
  bytes[0] = static_cast<uint8_t>(value);
  bytes[1] = static_cast<uint8_t>(value >> 8);
  bytes[2] = static_cast<uint8_t>(value >> 16);
  bytes[3] = static_cast<uint8_t>(value >> 24);
}

inline bool DecodeEchoRequest(const uint8_t* input, uint32_t length,
                              EchoRequestView* request) {
  if (input == nullptr || request == nullptr ||
      length < kEchoRequestHeaderBytes || length > kEchoMaximumMessageBytes) {
    return false;
  }
  const uint32_t reply_endpoint = ReadLittleEndian32(input);
  const uint32_t payload_length = ReadLittleEndian32(input + 4);
  if (reply_endpoint == 0 || payload_length > kEchoMaximumPayloadBytes ||
      length != kEchoRequestHeaderBytes + payload_length) {
    return false;
  }
  *request = EchoRequestView{reply_endpoint, input + kEchoRequestHeaderBytes,
                             payload_length};
  return true;
}

inline bool EncodeEchoReply(const uint8_t* payload, uint32_t payload_length,
                            uint8_t* output, uint32_t capacity,
                            uint32_t* output_length) {
  if (output == nullptr || output_length == nullptr ||
      (payload == nullptr && payload_length != 0) ||
      payload_length > kEchoMaximumPayloadBytes) {
    return false;
  }
  const uint32_t length = kEchoReplyHeaderBytes + payload_length;
  if (capacity < length) return false;
  WriteLittleEndian32(output, payload_length);
  for (uint32_t index = 0; index < payload_length; ++index)
    output[kEchoReplyHeaderBytes + index] = payload[index];
  *output_length = length;
  return true;
}

inline bool DecodeEchoReply(const uint8_t* input, uint32_t length,
                            const uint8_t** payload,
                            uint32_t* payload_length) {
  if (input == nullptr || payload == nullptr || payload_length == nullptr ||
      length < kEchoReplyHeaderBytes || length > kEchoMaximumMessageBytes) {
    return false;
  }
  const uint32_t decoded_length = ReadLittleEndian32(input);
  if (decoded_length > kEchoMaximumPayloadBytes ||
      length != kEchoReplyHeaderBytes + decoded_length) {
    return false;
  }
  *payload = input + kEchoReplyHeaderBytes;
  *payload_length = decoded_length;
  return true;
}

}  // namespace ooos::module

#endif  // OOOS_MODULE_SMOKE_PROTOCOL_H_
