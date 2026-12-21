#ifndef OOOS_KERNEL_WIRE_H_
#define OOOS_KERNEL_WIRE_H_

#include <stdint.h>

namespace ooos {
namespace wire {

// Little-endian integer helpers for protocol and serialization payloads.
// Callers must check buffer lengths before reading or writing.

inline uint16_t Read16(const uint8_t* input) {
  return static_cast<uint16_t>(input[0]) |
         static_cast<uint16_t>(static_cast<uint16_t>(input[1]) << 8);
}

inline uint32_t Read32(const uint8_t* input) {
  return static_cast<uint32_t>(input[0]) |
         (static_cast<uint32_t>(input[1]) << 8) |
         (static_cast<uint32_t>(input[2]) << 16) |
         (static_cast<uint32_t>(input[3]) << 24);
}

inline uint64_t Read64(const uint8_t* input) {
  uint64_t bits = 0;
  for (uint32_t index = 0; index < 8; ++index)
    bits |= static_cast<uint64_t>(input[index]) << (index * 8);
  return bits;
}

inline void Write16(uint8_t* output, uint32_t value) {
  output[0] = static_cast<uint8_t>(value);
  output[1] = static_cast<uint8_t>(value >> 8);
}

inline void Write32(uint8_t* output, uint32_t value) {
  output[0] = static_cast<uint8_t>(value);
  output[1] = static_cast<uint8_t>(value >> 8);
  output[2] = static_cast<uint8_t>(value >> 16);
  output[3] = static_cast<uint8_t>(value >> 24);
}

inline void Write64(uint8_t* output, uint64_t value) {
  for (uint32_t index = 0; index < 8; ++index)
    output[index] = static_cast<uint8_t>(value >> (index * 8));
}

}  // namespace wire
}  // namespace ooos

#endif  // OOOS_KERNEL_WIRE_H_
