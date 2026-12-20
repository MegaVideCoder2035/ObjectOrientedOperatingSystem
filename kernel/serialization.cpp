#include "ooos/serialization.h"

namespace ooos {
namespace {

constexpr uint32_t kHeaderSize = 5;

bool IsSizedType(ValueType type) {
  return type == ValueType::kString || type == ValueType::kBytes;
}

bool IsKnownType(uint8_t type) { return type <= static_cast<uint8_t>(ValueType::kBytes); }

void Write32(uint8_t* output, uint32_t value) {
  output[0] = static_cast<uint8_t>(value);
  output[1] = static_cast<uint8_t>(value >> 8);
  output[2] = static_cast<uint8_t>(value >> 16);
  output[3] = static_cast<uint8_t>(value >> 24);
}

uint32_t Read32(const uint8_t* input) {
  return static_cast<uint32_t>(input[0]) |
         (static_cast<uint32_t>(input[1]) << 8) |
         (static_cast<uint32_t>(input[2]) << 16) |
         (static_cast<uint32_t>(input[3]) << 24);
}

void Write64(uint8_t* output, int64_t value) {
  const uint64_t bits = static_cast<uint64_t>(value);
  for (uint32_t index = 0; index < 8; ++index)
    output[index] = static_cast<uint8_t>(bits >> (index * 8));
}

int64_t Read64(const uint8_t* input) {
  uint64_t bits = 0;
  for (uint32_t index = 0; index < 8; ++index)
    bits |= static_cast<uint64_t>(input[index]) << (index * 8);
  return static_cast<int64_t>(bits);
}

}  // namespace

SerializationStatus SerializeValue(const Value& value, uint8_t* output,
                                    uint32_t capacity, uint32_t* length) {
  if (output == nullptr || length == nullptr) return SerializationStatus::kInvalidValue;
  if (!IsKnownType(static_cast<uint8_t>(value.type)))
    return SerializationStatus::kInvalidValue;
  uint32_t payload_length = 0;
  if (value.type == ValueType::kBoolean) {
    payload_length = 1;
  } else if (value.type == ValueType::kInteger) {
    payload_length = 8;
  } else if (IsSizedType(value.type)) {
    if (value.length > kMaximumValueBytes) return SerializationStatus::kInvalidValue;
    payload_length = value.length;
  }
  const uint32_t encoded_length = kHeaderSize + payload_length;
  if (encoded_length > kMaximumSerializedValueSize || capacity < encoded_length)
    return SerializationStatus::kBufferTooSmall;
  output[0] = static_cast<uint8_t>(value.type);
  Write32(output + 1, payload_length);
  if (value.type == ValueType::kBoolean) {
    output[kHeaderSize] = value.boolean ? 1 : 0;
  } else if (value.type == ValueType::kInteger) {
    Write64(output + kHeaderSize, value.integer);
  } else if (IsSizedType(value.type)) {
    for (uint32_t index = 0; index < value.length; ++index)
      output[kHeaderSize + index] = value.bytes[index];
  }
  *length = encoded_length;
  return SerializationStatus::kOk;
}

SerializationStatus DeserializeValue(const uint8_t* input, uint32_t length,
                                      Value* value) {
  if (input == nullptr || value == nullptr || length < kHeaderSize ||
      length > kMaximumSerializedValueSize || !IsKnownType(input[0]))
    return SerializationStatus::kMalformed;
  const ValueType type = static_cast<ValueType>(input[0]);
  const uint32_t payload_length = Read32(input + 1);
  if (payload_length != length - kHeaderSize) return SerializationStatus::kMalformed;
  if ((type == ValueType::kNull && payload_length != 0) ||
      (type == ValueType::kBoolean && payload_length != 1) ||
      (type == ValueType::kInteger && payload_length != 8) ||
      (IsSizedType(type) && payload_length > kMaximumValueBytes))
    return SerializationStatus::kMalformed;
  if (type == ValueType::kBoolean && input[kHeaderSize] > 1)
    return SerializationStatus::kMalformed;
  *value = Value{};
  value->type = type;
  value->length = IsSizedType(type) ? payload_length : 0;
  if (type == ValueType::kBoolean) value->boolean = input[kHeaderSize] != 0;
  if (type == ValueType::kInteger) value->integer = Read64(input + kHeaderSize);
  if (IsSizedType(type)) {
    for (uint32_t index = 0; index < payload_length; ++index)
      value->bytes[index] = input[kHeaderSize + index];
  }
  return SerializationStatus::kOk;
}

}  // namespace ooos
