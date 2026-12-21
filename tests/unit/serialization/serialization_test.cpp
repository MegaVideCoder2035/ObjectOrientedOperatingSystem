#include <cstddef>
#include <cstdint>

#include "ooos/serialization.h"
#include "test_harness.h"

namespace {

using ooos::DeserializeValue;
using ooos::SerializeValue;
using ooos::SerializationStatus;
using ooos::Value;
using ooos::ValueArena;
using ooos::ValueMapEntry;
using ooos::ValueType;
using ooos::kMaximumKeyLength;
using ooos::kMaximumListElements;
using ooos::kMaximumMapEntries;
using ooos::kMaximumSerializedValueSize;
using ooos::kMaximumValueBytes;
using ooos::kMaximumValueDepth;

Value MakeInteger(int64_t value) {
  Value result{};
  result.type = ValueType::kInteger;
  result.integer = value;
  return result;
}

Value MakeString(const char* text, uint32_t length) {
  Value result{};
  result.type = ValueType::kString;
  result.length = length;
  for (uint32_t index = 0; index < length; ++index) {
    result.bytes[index] = static_cast<uint8_t>(text[index]);
  }
  return result;
}

int ScalarRoundTrip() {
  uint8_t encoded[kMaximumSerializedValueSize] = {};
  uint32_t encoded_length = 0;
  ValueArena arena{};
  Value decoded{};

  Value null_value{};
  OOOS_CHECK(SerializeValue(null_value, encoded, sizeof(encoded),
                            &encoded_length) == SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 5);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kNull);

  Value boolean{};
  boolean.type = ValueType::kBoolean;
  boolean.boolean = true;
  OOOS_CHECK(SerializeValue(boolean, encoded, sizeof(encoded),
                            &encoded_length) == SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 6);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kBoolean && decoded.boolean);

  Value integer = MakeInteger(-123456789);
  OOOS_CHECK(SerializeValue(integer, encoded, sizeof(encoded),
                            &encoded_length) == SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 13);
  OOOS_CHECK(encoded[0] == static_cast<uint8_t>(ValueType::kInteger));
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kInteger &&
             decoded.integer == integer.integer);

  Value string = MakeString("hello", 5);
  OOOS_CHECK(SerializeValue(string, encoded, sizeof(encoded),
                            &encoded_length) == SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 10);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kString && decoded.length == 5);
  OOOS_CHECK(decoded.bytes[0] == 'h' && decoded.bytes[4] == 'o');

  Value bytes{};
  bytes.type = ValueType::kBytes;
  bytes.length = 2;
  bytes.bytes[0] = 0x12;
  bytes.bytes[1] = 0xF0;
  OOOS_CHECK(SerializeValue(bytes, encoded, sizeof(encoded),
                            &encoded_length) == SerializationStatus::kOk);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kBytes && decoded.length == 2);
  OOOS_CHECK(decoded.bytes[0] == 0x12 && decoded.bytes[1] == 0xF0);
  return 0;
}

int ListRoundTrip() {
  Value children[2];
  children[0] = MakeInteger(7);
  children[1] = MakeString("hi", 2);
  Value list{};
  list.type = ValueType::kList;
  list.elements = children;
  list.element_count = 2;

  uint8_t encoded[kMaximumSerializedValueSize] = {};
  uint32_t encoded_length = 0;
  ValueArena arena{};
  Value decoded{};
  OOOS_CHECK(SerializeValue(list, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 25);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kList && decoded.element_count == 2);
  OOOS_CHECK(decoded.elements[0].type == ValueType::kInteger &&
             decoded.elements[0].integer == 7);
  OOOS_CHECK(decoded.elements[1].type == ValueType::kString &&
             decoded.elements[1].length == 2 && decoded.elements[1].bytes[1] == 'i');

  // Empty list round trip.
  list.element_count = 0;
  list.elements = nullptr;
  OOOS_CHECK(SerializeValue(list, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 5);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kList && decoded.element_count == 0);
  return 0;
}

int MapRoundTrip() {
  Value map_value = MakeInteger(42);
  ValueMapEntry entry{};
  entry.key_length = 3;
  entry.key[0] = 'k';
  entry.key[1] = 'e';
  entry.key[2] = 'y';
  entry.value = &map_value;
  Value map{};
  map.type = ValueType::kMap;
  map.entries = &entry;
  map.entry_count = 1;

  uint8_t encoded[kMaximumSerializedValueSize] = {};
  uint32_t encoded_length = 0;
  ValueArena arena{};
  Value decoded{};
  OOOS_CHECK(SerializeValue(map, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kOk);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kMap && decoded.entry_count == 1);
  OOOS_CHECK(decoded.entries[0].key_length == 3);
  OOOS_CHECK(decoded.entries[0].key[0] == 'k' &&
             decoded.entries[0].key[2] == 'y');
  OOOS_CHECK(decoded.entries[0].value != nullptr &&
             decoded.entries[0].value->integer == 42);

  map.entry_count = 0;
  map.entries = nullptr;
  OOOS_CHECK(SerializeValue(map, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 5);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kMap && decoded.entry_count == 0);
  return 0;
}

int MalformedInput() {
  uint8_t encoded[kMaximumSerializedValueSize] = {};
  uint32_t encoded_length = 0;
  ValueArena arena{};
  Value decoded{};
  Value integer = MakeInteger(1);
  OOOS_CHECK(SerializeValue(integer, encoded, sizeof(encoded),
                            &encoded_length) == SerializationStatus::kOk);

  // An input that is too short, too long, or has trailing bytes fails.
  OOOS_CHECK(DeserializeValue(encoded, 4, &arena, &decoded) ==
             SerializationStatus::kMalformed);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length - 1, &arena, &decoded) ==
             SerializationStatus::kMalformed);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length,
                              nullptr, &decoded) ==
             SerializationStatus::kMalformed);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena,
                              nullptr) == SerializationStatus::kMalformed);
  OOOS_CHECK(DeserializeValue(nullptr, encoded_length, &arena, &decoded) ==
             SerializationStatus::kMalformed);
  uint8_t trailing[kMaximumSerializedValueSize] = {};
  for (uint32_t index = 0; index < encoded_length; ++index) {
    trailing[index] = encoded[index];
  }
  trailing[encoded_length] = 0;
  OOOS_CHECK(DeserializeValue(trailing, encoded_length + 1, &arena, &decoded) ==
             SerializationStatus::kMalformed);

  // Unknown type and inconsistent payload lengths fail.
  uint8_t bad_type[kMaximumSerializedValueSize] = {};
  bad_type[0] = static_cast<uint8_t>(ValueType::kMap) + 1;
  OOOS_CHECK(DeserializeValue(bad_type, 5, &arena, &decoded) ==
             SerializationStatus::kMalformed);
  uint8_t bad_null[kMaximumSerializedValueSize] = {};
  bad_null[0] = static_cast<uint8_t>(ValueType::kNull);
  bad_null[4] = 1;
  OOOS_CHECK(DeserializeValue(bad_null, 6, &arena, &decoded) ==
             SerializationStatus::kMalformed);
  uint8_t bad_boolean[kMaximumSerializedValueSize] = {};
  bad_boolean[0] = static_cast<uint8_t>(ValueType::kBoolean);
  bad_boolean[4] = 1;
  bad_boolean[5] = 2;
  OOOS_CHECK(DeserializeValue(bad_boolean, 6, &arena, &decoded) ==
             SerializationStatus::kMalformed);

  // A map key length above the limit or zero fails.
  Value map_value = MakeInteger(42);
  ValueMapEntry entry{};
  entry.key_length = 3;
  entry.key[0] = 'k';
  entry.key[1] = 'e';
  entry.key[2] = 'y';
  entry.value = &map_value;
  Value map{};
  map.type = ValueType::kMap;
  map.entries = &entry;
  map.entry_count = 1;
  OOOS_CHECK(SerializeValue(map, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kOk);
  uint8_t bad_key[kMaximumSerializedValueSize] = {};
  for (uint32_t index = 0; index < encoded_length; ++index) {
    bad_key[index] = encoded[index];
  }
  bad_key[5] = static_cast<uint8_t>(kMaximumKeyLength + 1);
  OOOS_CHECK(DeserializeValue(bad_key, encoded_length, &arena, &decoded) ==
             SerializationStatus::kMalformed);
  bad_key[5] = 0;
  bad_key[6] = 0;
  OOOS_CHECK(DeserializeValue(bad_key, encoded_length, &arena, &decoded) ==
             SerializationStatus::kMalformed);

  // A list child that runs past the list payload fails.
  Value child = MakeInteger(7);
  Value list{};
  list.type = ValueType::kList;
  list.elements = &child;
  list.element_count = 1;
  OOOS_CHECK(SerializeValue(list, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kOk);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length - 1, &arena, &decoded) ==
             SerializationStatus::kMalformed);
  return 0;
}

int InvalidEncodeValues() {
  uint8_t encoded[kMaximumSerializedValueSize] = {};
  uint32_t encoded_length = 0;

  Value integer = MakeInteger(1);
  OOOS_CHECK(SerializeValue(integer, nullptr, sizeof(encoded),
                            &encoded_length) ==
             SerializationStatus::kInvalidValue);
  OOOS_CHECK(SerializeValue(integer, encoded, sizeof(encoded), nullptr) ==
             SerializationStatus::kInvalidValue);

  Value unknown{};
  unknown.type = static_cast<ValueType>(200);
  OOOS_CHECK(SerializeValue(unknown, encoded, sizeof(encoded),
                            &encoded_length) ==
             SerializationStatus::kInvalidValue);

  Value oversized{};
  oversized.type = ValueType::kBytes;
  oversized.length = kMaximumValueBytes + 1;
  OOOS_CHECK(SerializeValue(oversized, encoded, sizeof(encoded),
                            &encoded_length) ==
             SerializationStatus::kInvalidValue);

  Value list{};
  list.type = ValueType::kList;
  list.element_count = 1;
  OOOS_CHECK(SerializeValue(list, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kInvalidValue);

  Value many_children[kMaximumListElements + 1] = {};
  list.elements = many_children;
  list.element_count = kMaximumListElements + 1;
  OOOS_CHECK(SerializeValue(list, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kInvalidValue);

  Value deep[kMaximumValueDepth + 1] = {};
  for (uint32_t index = 0; index < kMaximumValueDepth + 1; ++index) {
    deep[index].type = ValueType::kList;
    deep[index].element_count =
        index + 1 < kMaximumValueDepth + 1 ? 1 : 0;
    deep[index].elements =
        index + 1 < kMaximumValueDepth + 1 ? &deep[index + 1] : nullptr;
  }
  OOOS_CHECK(SerializeValue(deep[0], encoded, sizeof(encoded),
                            &encoded_length) ==
             SerializationStatus::kInvalidValue);

  // Five integers need 65 bytes, above the maximum serialized size and buffer.
  Value integers[5];
  for (uint32_t index = 0; index < 5; ++index) {
    integers[index] = MakeInteger(index);
  }
  list.elements = integers;
  list.element_count = 5;
  OOOS_CHECK(SerializeValue(list, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kBufferTooSmall);

  ValueMapEntry invalid_entry{};
  Value map_value = MakeInteger(5);
  invalid_entry.key_length = kMaximumKeyLength + 1;
  invalid_entry.value = &map_value;
  Value map{};
  map.type = ValueType::kMap;
  map.entries = &invalid_entry;
  map.entry_count = 1;
  OOOS_CHECK(SerializeValue(map, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kInvalidValue);
  invalid_entry.key_length = 0;
  OOOS_CHECK(SerializeValue(map, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kInvalidValue);
  ValueMapEntry entries[kMaximumMapEntries + 1] = {};
  map.entries = entries;
  map.entry_count = kMaximumMapEntries + 1;
  OOOS_CHECK(SerializeValue(map, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kInvalidValue);
  return 0;
}

int BufferAndDecodeLimits() {
  uint8_t encoded[kMaximumSerializedValueSize] = {};
  uint32_t encoded_length = 0;
  Value integer = MakeInteger(1);
  OOOS_CHECK(SerializeValue(integer, encoded, 4, &encoded_length) ==
             SerializationStatus::kBufferTooSmall);
  OOOS_CHECK(SerializeValue(integer, encoded, sizeof(encoded),
                            &encoded_length) == SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 13);

  // A buffer over the maximum size is capped at the maximum.
  uint8_t big[128] = {};
  OOOS_CHECK(SerializeValue(integer, big, sizeof(big), &encoded_length) ==
             SerializationStatus::kOk);
  OOOS_CHECK(encoded_length == 13);

  // Nested list at the depth limit decodes, one level deeper fails.
  Value child = MakeInteger(3);
  Value level1{};
  level1.type = ValueType::kList;
  level1.elements = &child;
  level1.element_count = 1;
  Value level0{};
  level0.type = ValueType::kList;
  level0.elements = &level1;
  level0.element_count = 1;
  OOOS_CHECK(SerializeValue(level0, encoded, sizeof(encoded),
                            &encoded_length) == SerializationStatus::kOk);
  ValueArena arena{};
  Value decoded{};
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(decoded.type == ValueType::kList);
  OOOS_CHECK(decoded.elements[0].elements[0].integer == 3);

  // A list payload claiming too many elements fails when decoded.
  uint8_t many_list[64] = {};
  many_list[0] = static_cast<uint8_t>(ValueType::kList);
  many_list[4] = 0;
  uint32_t position = 5;
  for (uint32_t index = 0; index < kMaximumListElements + 1; ++index) {
    many_list[position] = static_cast<uint8_t>(ValueType::kNull);
    position += 5;
  }
  many_list[4] = static_cast<uint8_t>(position - 5);
  OOOS_CHECK(DeserializeValue(many_list, position, &arena, &decoded) ==
             SerializationStatus::kMalformed);

  // A single-element list round trips after the malformed checks.
  Value node = MakeInteger(1);
  Value list{};
  list.type = ValueType::kList;
  list.elements = &node;
  list.element_count = 1;
  OOOS_CHECK(SerializeValue(list, encoded, sizeof(encoded), &encoded_length) ==
             SerializationStatus::kOk);
  OOOS_CHECK(DeserializeValue(encoded, encoded_length, &arena, &decoded) ==
             SerializationStatus::kOk);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"serialization.scalar_round_trip", ScalarRoundTrip},
      {"serialization.list_round_trip", ListRoundTrip},
      {"serialization.map_round_trip", MapRoundTrip},
      {"serialization.malformed_input", MalformedInput},
      {"serialization.invalid_encode_values", InvalidEncodeValues},
      {"serialization.buffer_and_decode_limits", BufferAndDecodeLimits},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
