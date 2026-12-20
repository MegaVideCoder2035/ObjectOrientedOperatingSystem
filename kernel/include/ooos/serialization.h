#ifndef OOOS_KERNEL_SERIALIZATION_H_
#define OOOS_KERNEL_SERIALIZATION_H_

#include <stdint.h>

namespace ooos {

constexpr uint32_t kMaximumValueBytes = 56;
constexpr uint32_t kMaximumSerializedValueSize = 64;

enum class ValueType : uint8_t { kNull, kBoolean, kInteger, kString, kBytes };

struct Value {
  ValueType type;
  bool boolean;
  int64_t integer;
  uint32_t length;
  uint8_t bytes[kMaximumValueBytes];
};

enum class SerializationStatus {
  kOk,
  kInvalidValue,
  kBufferTooSmall,
  kMalformed,
};

SerializationStatus SerializeValue(const Value& value, uint8_t* output,
                                    uint32_t capacity, uint32_t* length);
SerializationStatus DeserializeValue(const uint8_t* input, uint32_t length,
                                      Value* value);

}  // namespace ooos

#endif  // OOOS_KERNEL_SERIALIZATION_H_
