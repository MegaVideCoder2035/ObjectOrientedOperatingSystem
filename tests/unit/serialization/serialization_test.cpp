#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "ooos/serialization.h"
#include "test_harness.h"

namespace {

using namespace ooos;

struct TestMemory {
  bool fail_allocations = false;
  uint32_t allocations = 0;
  uint32_t releases = 0;
};

void* Allocate(void* context, uint64_t size, uint64_t alignment) {
  auto* memory = static_cast<TestMemory*>(context);
  if (memory == nullptr || memory->fail_allocations || size == 0 ||
      alignment > alignof(std::max_align_t)) {
    return nullptr;
  }
  void* result = std::malloc(static_cast<size_t>(size));
  if (result != nullptr) ++memory->allocations;
  return result;
}

void Release(void* context, void* pointer, uint64_t, uint64_t) {
  auto* memory = static_cast<TestMemory*>(context);
  if (memory != nullptr && pointer != nullptr) {
    ++memory->releases;
    std::free(pointer);
  }
}

ValueAllocator Allocator(TestMemory* memory) {
  return ValueAllocator{memory, Allocate, Release};
}

Value Integer(int64_t number) {
  Value value{};
  value.type = ValueType::kInteger;
  value.integer = number;
  return value;
}

int ScalarValuesAndWireCompatibility() {
  TestMemory memory{};
  const ValueAllocator allocator = Allocator(&memory);
  Value value{};
  value.type = ValueType::kInteger;
  value.integer = -123456789;

  SerializedValue encoded{};
  OOOS_CHECK(SerializeValue(value, allocator, &encoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(encoded.length == 13 &&
             encoded.data[0] == static_cast<uint8_t>(ValueType::kInteger));
  ValueDocument decoded{};
  OOOS_CHECK(DeserializeValue(encoded.data, encoded.length, allocator,
                              &decoded) == SerializationStatus::kOk);
  OOOS_CHECK(decoded.root.type == ValueType::kInteger &&
             decoded.root.integer == value.integer);
  ReleaseValueDocument(allocator, &decoded);
  ReleaseSerializedValue(allocator, &encoded);

  const uint8_t text[] = {'h', 'e', 'l', 'l', 'o'};
  value = Value{};
  value.type = ValueType::kString;
  value.length = sizeof(text);
  value.bytes = text;
  OOOS_CHECK(SerializeValue(value, allocator, &encoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(encoded.length == 10);
  OOOS_CHECK(DeserializeValue(encoded.data, encoded.length, allocator,
                              &decoded) == SerializationStatus::kOk);
  OOOS_CHECK(decoded.root.type == ValueType::kString &&
             decoded.root.length == sizeof(text) &&
             decoded.root.bytes[0] == 'h' && decoded.root.bytes[4] == 'o');
  ReleaseValueDocument(allocator, &decoded);
  ReleaseSerializedValue(allocator, &encoded);
  OOOS_CHECK(memory.allocations == memory.releases);
  return 0;
}

int LargeNestedObjectsUseAllocatorStorage() {
  TestMemory memory{};
  const ValueAllocator allocator = Allocator(&memory);
  constexpr uint32_t kLargeValueLength = 256 * 1024;
  constexpr uint32_t kLargeKeyLength = 70 * 1024;
  auto* large_bytes = static_cast<uint8_t*>(std::malloc(kLargeValueLength));
  auto* large_key = static_cast<uint8_t*>(std::malloc(kLargeKeyLength));
  OOOS_CHECK(large_bytes != nullptr && large_key != nullptr);
  for (uint32_t index = 0; index < kLargeValueLength; ++index)
    large_bytes[index] = static_cast<uint8_t>(index * 17);
  for (uint32_t index = 0; index < kLargeKeyLength; ++index)
    large_key[index] = static_cast<uint8_t>('a' + index % 26);

  Value children[2]{};
  children[0] = Integer(42);
  children[1].type = ValueType::kBytes;
  children[1].length = kLargeValueLength;
  children[1].bytes = large_bytes;
  Value list{};
  list.type = ValueType::kList;
  list.elements = children;
  list.element_count = 2;
  ValueMapEntry entry{};
  entry.key_length = kLargeKeyLength;
  entry.key = large_key;
  entry.value = &list;
  Value map{};
  map.type = ValueType::kMap;
  map.entries = &entry;
  map.entry_count = 1;

  SerializedValue encoded{};
  OOOS_CHECK(SerializeValue(map, allocator, &encoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(encoded.length > kLargeValueLength + kLargeKeyLength);
  uint8_t* encoded_data = encoded.data;
  OOOS_CHECK(SerializeValue(map, allocator, &encoded) ==
             SerializationStatus::kInvalidValue);
  OOOS_CHECK(encoded.data == encoded_data);
  ValueDocument decoded{};
  OOOS_CHECK(DeserializeValue(encoded.data, encoded.length, allocator,
                              &decoded) == SerializationStatus::kOk);
  void* decoded_allocation = decoded.allocation;
  OOOS_CHECK(DeserializeValue(encoded.data, encoded.length, allocator,
                              &decoded) == SerializationStatus::kInvalidValue);
  OOOS_CHECK(decoded.allocation == decoded_allocation);
  OOOS_CHECK(decoded.root.type == ValueType::kMap &&
             decoded.root.entry_count == 1 &&
             decoded.root.entries[0].key_length == kLargeKeyLength &&
             decoded.root.entries[0].key[kLargeKeyLength - 1] ==
                 large_key[kLargeKeyLength - 1]);
  const Value* decoded_list = decoded.root.entries[0].value;
  OOOS_CHECK(decoded_list->type == ValueType::kList &&
             decoded_list->element_count == 2 &&
             decoded_list->elements[0].integer == 42 &&
             decoded_list->elements[1].length == kLargeValueLength &&
             decoded_list->elements[1].bytes[kLargeValueLength - 1] ==
                 large_bytes[kLargeValueLength - 1]);

  // The document owns its decoded bytes independently of the encoded buffer
  // and original value storage.
  ReleaseSerializedValue(allocator, &encoded);
  std::free(large_bytes);
  std::free(large_key);
  OOOS_CHECK(decoded.root.entries[0].key[0] == 'a' &&
             decoded_list->elements[1].bytes[0] == 0);
  ReleaseValueDocument(allocator, &decoded);
  OOOS_CHECK(memory.allocations == memory.releases);
  return 0;
}

int ContainersHaveNoTinyFixedCount() {
  TestMemory memory{};
  const ValueAllocator allocator = Allocator(&memory);
  constexpr uint32_t kElementCount = 256;
  auto* values = static_cast<Value*>(std::malloc(sizeof(Value) * kElementCount));
  auto* entries = static_cast<ValueMapEntry*>(
      std::malloc(sizeof(ValueMapEntry) * kElementCount));
  uint8_t keys[kElementCount][2]{};
  OOOS_CHECK(values != nullptr && entries != nullptr);
  for (uint32_t index = 0; index < kElementCount; ++index) {
    values[index] = Integer(index);
    keys[index][0] = static_cast<uint8_t>(index);
    keys[index][1] = static_cast<uint8_t>(index >> 8);
    entries[index].key_length = 2;
    entries[index].key = keys[index];
    entries[index].value = &values[index];
  }

  Value list{};
  list.type = ValueType::kList;
  list.elements = values;
  list.element_count = kElementCount;
  SerializedValue encoded{};
  OOOS_CHECK(SerializeValue(list, allocator, &encoded) ==
             SerializationStatus::kOk);
  ValueDocument decoded{};
  OOOS_CHECK(DeserializeValue(encoded.data, encoded.length, allocator,
                              &decoded) == SerializationStatus::kOk);
  OOOS_CHECK(decoded.root.element_count == kElementCount &&
             decoded.root.elements[255].integer == 255);
  ReleaseValueDocument(allocator, &decoded);
  ReleaseSerializedValue(allocator, &encoded);

  Value map{};
  map.type = ValueType::kMap;
  map.entries = entries;
  map.entry_count = kElementCount;
  OOOS_CHECK(SerializeValue(map, allocator, &encoded) ==
             SerializationStatus::kOk);
  OOOS_CHECK(DeserializeValue(encoded.data, encoded.length, allocator,
                              &decoded) == SerializationStatus::kOk);
  OOOS_CHECK(decoded.root.entry_count == kElementCount &&
             decoded.root.entries[255].value->integer == 255 &&
             decoded.root.entries[255].key[0] == keys[255][0]);
  ReleaseValueDocument(allocator, &decoded);
  ReleaseSerializedValue(allocator, &encoded);
  std::free(entries);
  std::free(values);
  OOOS_CHECK(memory.allocations == memory.releases);
  return 0;
}

int MalformedAndLimitChecks() {
  TestMemory memory{};
  const ValueAllocator allocator = Allocator(&memory);
  const uint8_t unknown[] = {0xFF, 0, 0, 0, 0};
  ValueDocument decoded{};
  OOOS_CHECK(DeserializeValue(unknown, sizeof(unknown), allocator, &decoded) ==
             SerializationStatus::kMalformed);
  const uint8_t truncated[] = {static_cast<uint8_t>(ValueType::kBytes),
                               4, 0, 0, 0, 1, 2};
  OOOS_CHECK(DeserializeValue(truncated, sizeof(truncated), allocator,
                              &decoded) == SerializationStatus::kMalformed);

  Value children[2] = {Integer(1), Integer(2)};
  Value list{};
  list.type = ValueType::kList;
  list.elements = children;
  list.element_count = 2;
  SerializedValue encoded{};
  OOOS_CHECK(SerializeValue(list, allocator, &encoded) ==
             SerializationStatus::kOk);
  const SerializationLimits tiny_limits{64, 2};
  OOOS_CHECK(DeserializeValue(encoded.data, encoded.length, allocator, &decoded,
                              tiny_limits) ==
             SerializationStatus::kLimitExceeded);
  ReleaseSerializedValue(allocator, &encoded);

  memory.fail_allocations = true;
  OOOS_CHECK(SerializeValue(list, allocator, &encoded) ==
             SerializationStatus::kOutOfMemory);
  memory.fail_allocations = false;
  OOOS_CHECK(SerializeValue(list, allocator, &encoded) ==
             SerializationStatus::kOk);
  memory.fail_allocations = true;
  OOOS_CHECK(DeserializeValue(encoded.data, encoded.length, allocator, &decoded) ==
             SerializationStatus::kOutOfMemory);
  memory.fail_allocations = false;
  ReleaseSerializedValue(allocator, &encoded);
  OOOS_CHECK(memory.allocations == memory.releases);
  return 0;
}

int InvalidValuesAreRejected() {
  TestMemory memory{};
  const ValueAllocator allocator = Allocator(&memory);
  SerializedValue encoded{};
  Value bytes{};
  bytes.type = ValueType::kBytes;
  bytes.length = 1;
  OOOS_CHECK(SerializeValue(bytes, allocator, &encoded) ==
             SerializationStatus::kInvalidValue);

  ValueMapEntry entry{};
  Value child = Integer(1);
  entry.key_length = 1;
  entry.key = nullptr;
  entry.value = &child;
  Value map{};
  map.type = ValueType::kMap;
  map.entries = &entry;
  map.entry_count = 1;
  OOOS_CHECK(SerializeValue(map, allocator, &encoded) ==
             SerializationStatus::kInvalidValue);
  OOOS_CHECK(memory.allocations == memory.releases);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"serialization.scalar_values_and_compatibility",
       ScalarValuesAndWireCompatibility},
      {"serialization.large_nested_allocator_storage",
       LargeNestedObjectsUseAllocatorStorage},
      {"serialization.dynamic_container_counts",
       ContainersHaveNoTinyFixedCount},
      {"serialization.malformed_and_limits", MalformedAndLimitChecks},
      {"serialization.invalid_values", InvalidValuesAreRejected},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
