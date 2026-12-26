#ifndef OOOS_KERNEL_SERIALIZATION_H_
#define OOOS_KERNEL_SERIALIZATION_H_

#include <stdint.h>

namespace ooos {

constexpr uint32_t kValueHeaderBytes = 5;
constexpr uint32_t kDefaultMaximumValueDepth = 64;
constexpr uint32_t kHardMaximumValueDepth = 128;

struct ValueAllocator {
  void* context;
  void* (*allocate)(void* context, uint64_t size, uint64_t alignment);
  void (*release)(void* context, void* memory, uint64_t size,
                  uint64_t alignment);
};

struct SerializationLimits {
  uint32_t maximum_depth;
  uint32_t maximum_nodes;
};

constexpr SerializationLimits kDefaultSerializationLimits = {
    kDefaultMaximumValueDepth, UINT32_MAX};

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
  const uint8_t* key;
  const Value* value;
};

// Byte and key pointers are borrowed by Value. A decoded ValueDocument owns
// those bytes and all nested nodes until it is released.
struct Value {
  ValueType type;
  bool boolean;
  int64_t integer;
  uint32_t length;
  const uint8_t* bytes;
  const Value* elements;
  uint32_t element_count;
  const ValueMapEntry* entries;
  uint32_t entry_count;
};

struct SerializedValue {
  uint8_t* data;
  uint64_t length;
  uint64_t allocation_size;
};

struct ValueDocument {
  Value root;
  void* allocation;
  uint64_t allocation_size;
};

enum class SerializationStatus {
  kOk,
  kInvalidValue,
  kMalformed,
  kLimitExceeded,
  kOutOfMemory,
};

// Wire format: type u8, payload length u32, payload. All integers are
// little-endian. Lists concatenate encoded child values. Maps contain entries
// of key length u32, key bytes, and one encoded child value. Value payload and
// container sizes are bounded by the format's u32 lengths, allocator capacity,
// and caller-selected decode limits rather than fixed arrays in this API.
// Nesting depth is at most kHardMaximumValueDepth to bound recursion.
SerializationStatus SerializeValue(
    const Value& value, const ValueAllocator& allocator,
    SerializedValue* output,
    const SerializationLimits& limits = kDefaultSerializationLimits);
SerializationStatus DeserializeValue(
    const uint8_t* input, uint64_t length, const ValueAllocator& allocator,
    ValueDocument* output,
    const SerializationLimits& limits = kDefaultSerializationLimits);

void ReleaseSerializedValue(const ValueAllocator& allocator,
                           SerializedValue* value);
void ReleaseValueDocument(const ValueAllocator& allocator,
                          ValueDocument* document);

}  // namespace ooos

#endif  // OOOS_KERNEL_SERIALIZATION_H_
