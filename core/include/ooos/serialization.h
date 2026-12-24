#ifndef OOOS_KERNEL_SERIALIZATION_H_
#define OOOS_KERNEL_SERIALIZATION_H_

#include <stdint.h>

namespace ooos {

constexpr uint32_t kMaximumValueBytes = 56;
constexpr uint32_t kMaximumSerializedValueSize = 64;
constexpr uint32_t kMaximumListElements = 8;
constexpr uint32_t kMaximumMapEntries = 8;
constexpr uint32_t kMaximumKeyLength = 16;
constexpr uint32_t kMaximumValueDepth = 4;
constexpr uint32_t kMaximumValueNodes = 32;

enum class ValueType : uint8_t {
  kNull,
  kBoolean,
  kInteger,
  kString,
  kBytes,
  kList,
  kMap,
};

struct Value;

struct ValueMapEntry {
  uint32_t key_length;
  uint8_t key[kMaximumKeyLength];
  const Value* value;
};

struct Value {
  ValueType type;
  bool boolean;
  int64_t integer;
  uint32_t length;
  uint8_t bytes[kMaximumValueBytes];
  // List children. The array must hold element_count values.
  const Value* elements;
  uint32_t element_count;
  // Map entries. Each entry key is inline; its value points to a Value.
  const ValueMapEntry* entries;
  uint32_t entry_count;
};

// Backing storage for decoded list and map values. Pointers inside a decoded
// Value refer to this arena and stay valid until the arena is reused.
struct ValueArena {
  Value values[kMaximumValueNodes];
  ValueMapEntry entries[kMaximumValueNodes];
  uint32_t value_count;
  uint32_t entry_count;
};

enum class SerializationStatus {
  kOk,
  kInvalidValue,
  kBufferTooSmall,
  kMalformed,
};

// Wire format: one type byte, one little-endian u32 payload length, then the
// payload. List payloads hold encoded child values. Map payloads hold entries
// of a little-endian u16 key length, key bytes, and one encoded value.
SerializationStatus SerializeValue(const Value& value, uint8_t* output,
                                    uint32_t capacity, uint32_t* length);
SerializationStatus DeserializeValue(const uint8_t* input, uint32_t length,
                                      ValueArena* arena, Value* value);

}  // namespace ooos

#endif  // OOOS_KERNEL_SERIALIZATION_H_
