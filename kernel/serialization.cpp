#include "ooos/serialization.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

constexpr uint32_t kHeaderSize = 5;
constexpr uint32_t kMapKeyLengthSize = 2;

bool IsSizedType(ValueType type) {
  return type == ValueType::kString || type == ValueType::kBytes;
}

bool IsKnownType(uint8_t type) {
  return type <= static_cast<uint8_t>(ValueType::kMap);
}

struct Writer {
  uint8_t* output;
  uint32_t capacity;
  uint32_t position;
};

bool Reserve(Writer* writer, uint32_t count) {
  if (writer->position > writer->capacity) return false;
  if (count > writer->capacity - writer->position) return false;
  return true;
}

SerializationStatus EncodeValue(const Value& value, Writer* writer,
                                 uint32_t depth, uint32_t* node_count);

SerializationStatus EncodeList(const Value& value, Writer* writer,
                                uint32_t depth, uint32_t* node_count) {
  if (value.element_count > kMaximumListElements)
    return SerializationStatus::kInvalidValue;
  if (value.element_count > 0 && value.elements == nullptr)
    return SerializationStatus::kInvalidValue;
  for (uint32_t index = 0; index < value.element_count; ++index) {
    const SerializationStatus status =
        EncodeValue(value.elements[index], writer, depth + 1, node_count);
    if (status != SerializationStatus::kOk) return status;
  }
  return SerializationStatus::kOk;
}

SerializationStatus EncodeMap(const Value& value, Writer* writer,
                               uint32_t depth, uint32_t* node_count) {
  if (value.entry_count > kMaximumMapEntries)
    return SerializationStatus::kInvalidValue;
  if (value.entry_count > 0 && value.entries == nullptr)
    return SerializationStatus::kInvalidValue;
  for (uint32_t index = 0; index < value.entry_count; ++index) {
    const ValueMapEntry& entry = value.entries[index];
    if (entry.key_length == 0 || entry.key_length > kMaximumKeyLength ||
        entry.value == nullptr) {
      return SerializationStatus::kInvalidValue;
    }
    if (!Reserve(writer, kMapKeyLengthSize)) return SerializationStatus::kBufferTooSmall;
    wire::Write16(writer->output + writer->position, entry.key_length);
    writer->position += kMapKeyLengthSize;
    if (!Reserve(writer, entry.key_length)) return SerializationStatus::kBufferTooSmall;
    for (uint32_t key_index = 0; key_index < entry.key_length; ++key_index)
      writer->output[writer->position + key_index] = entry.key[key_index];
    writer->position += entry.key_length;
    const SerializationStatus status =
        EncodeValue(*entry.value, writer, depth + 1, node_count);
    if (status != SerializationStatus::kOk) return status;
  }
  return SerializationStatus::kOk;
}

SerializationStatus EncodeValue(const Value& value, Writer* writer,
                                 uint32_t depth, uint32_t* node_count) {
  if (!IsKnownType(static_cast<uint8_t>(value.type)))
    return SerializationStatus::kInvalidValue;
  ++(*node_count);
  if (*node_count > kMaximumValueNodes)
    return SerializationStatus::kInvalidValue;
  if ((value.type == ValueType::kList || value.type == ValueType::kMap) &&
      depth >= kMaximumValueDepth) {
    return SerializationStatus::kInvalidValue;
  }
  if (IsSizedType(value.type) && value.length > kMaximumValueBytes)
    return SerializationStatus::kInvalidValue;

  const uint32_t header_position = writer->position;
  if (!Reserve(writer, kHeaderSize)) return SerializationStatus::kBufferTooSmall;
  writer->position += kHeaderSize;

  SerializationStatus status = SerializationStatus::kOk;
  if (value.type == ValueType::kBoolean) {
    if (!Reserve(writer, 1)) return SerializationStatus::kBufferTooSmall;
    writer->output[writer->position++] = value.boolean ? 1 : 0;
  } else if (value.type == ValueType::kInteger) {
    if (!Reserve(writer, 8)) return SerializationStatus::kBufferTooSmall;
    wire::Write64(writer->output + writer->position,
                  static_cast<uint64_t>(value.integer));
    writer->position += 8;
  } else if (IsSizedType(value.type)) {
    if (!Reserve(writer, value.length))
      return SerializationStatus::kBufferTooSmall;
    for (uint32_t index = 0; index < value.length; ++index)
      writer->output[writer->position + index] = value.bytes[index];
    writer->position += value.length;
  } else if (value.type == ValueType::kList) {
    status = EncodeList(value, writer, depth, node_count);
  } else if (value.type == ValueType::kMap) {
    status = EncodeMap(value, writer, depth, node_count);
  }
  if (status != SerializationStatus::kOk) return status;

  writer->output[header_position] = static_cast<uint8_t>(value.type);
  wire::Write32(writer->output + header_position + 1,
                writer->position - header_position - kHeaderSize);
  return SerializationStatus::kOk;
}

bool AllocateValues(ValueArena* arena, uint32_t count, uint32_t* start) {
  if (count > kMaximumValueNodes - arena->value_count) return false;
  *start = arena->value_count;
  arena->value_count += count;
  return true;
}

SerializationStatus DecodeValueAt(const uint8_t* input, uint32_t end,
                                   uint32_t* offset, uint32_t depth,
                                   ValueArena* arena, Value* value);

SerializationStatus DecodeList(const uint8_t* input, uint32_t payload_start,
                                uint32_t payload_end, uint32_t depth,
                                ValueArena* arena, Value* value) {
  Value children[kMaximumListElements];
  uint32_t count = 0;
  uint32_t position = payload_start;
  while (position < payload_end) {
    if (count == kMaximumListElements) return SerializationStatus::kMalformed;
    const SerializationStatus status =
        DecodeValueAt(input, payload_end, &position, depth + 1, arena,
                      &children[count]);
    if (status != SerializationStatus::kOk) return status;
    ++count;
  }
  uint32_t start = 0;
  if (count > 0) {
    if (!AllocateValues(arena, count, &start))
      return SerializationStatus::kMalformed;
    for (uint32_t index = 0; index < count; ++index)
      arena->values[start + index] = children[index];
    value->elements = &arena->values[start];
  }
  value->element_count = count;
  return SerializationStatus::kOk;
}

SerializationStatus DecodeMap(const uint8_t* input, uint32_t payload_start,
                               uint32_t payload_end, uint32_t depth,
                               ValueArena* arena, Value* value) {
  ValueMapEntry entries[kMaximumMapEntries];
  uint32_t count = 0;
  uint32_t position = payload_start;
  while (position < payload_end) {
    if (count == kMaximumMapEntries) return SerializationStatus::kMalformed;
    if (payload_end - position < kMapKeyLengthSize)
      return SerializationStatus::kMalformed;
    const uint32_t key_length = wire::Read16(input + position);
    position += kMapKeyLengthSize;
    if (key_length == 0 || key_length > kMaximumKeyLength ||
        key_length > payload_end - position) {
      return SerializationStatus::kMalformed;
    }
    entries[count].key_length = key_length;
    for (uint32_t index = 0; index < key_length; ++index)
      entries[count].key[index] = input[position + index];
    entries[count].value = nullptr;
    position += key_length;

    Value child{};
    const SerializationStatus status =
        DecodeValueAt(input, payload_end, &position, depth + 1, arena, &child);
    if (status != SerializationStatus::kOk) return status;
    uint32_t child_slot = 0;
    if (!AllocateValues(arena, 1, &child_slot))
      return SerializationStatus::kMalformed;
    arena->values[child_slot] = child;
    entries[count].value = &arena->values[child_slot];
    ++count;
  }
  if (count > 0) {
    if (count > kMaximumValueNodes - arena->entry_count)
      return SerializationStatus::kMalformed;
    const uint32_t start = arena->entry_count;
    arena->entry_count += count;
    for (uint32_t index = 0; index < count; ++index)
      arena->entries[start + index] = entries[index];
    value->entries = &arena->entries[start];
  }
  value->entry_count = count;
  return SerializationStatus::kOk;
}

SerializationStatus DecodeValueAt(const uint8_t* input, uint32_t end,
                                   uint32_t* offset, uint32_t depth,
                                   ValueArena* arena, Value* value) {
  if (end < *offset || end - *offset < kHeaderSize)
    return SerializationStatus::kMalformed;
  const uint32_t header_position = *offset;
  if (!IsKnownType(input[header_position]))
    return SerializationStatus::kMalformed;
  const uint32_t payload_length = wire::Read32(input + header_position + 1);
  const uint32_t payload_start = header_position + kHeaderSize;
  if (payload_length > end - payload_start)
    return SerializationStatus::kMalformed;
  const uint32_t payload_end = payload_start + payload_length;
  const ValueType type = static_cast<ValueType>(input[header_position]);

  if ((type == ValueType::kNull && payload_length != 0) ||
      (type == ValueType::kBoolean && payload_length != 1) ||
      (type == ValueType::kInteger && payload_length != 8) ||
      (IsSizedType(type) && payload_length > kMaximumValueBytes)) {
    return SerializationStatus::kMalformed;
  }
  if (type == ValueType::kBoolean && input[payload_start] > 1)
    return SerializationStatus::kMalformed;

  *value = Value{};
  value->type = type;
  value->length = IsSizedType(type) ? payload_length : 0;
  if (type == ValueType::kBoolean)
    value->boolean = input[payload_start] != 0;
  if (type == ValueType::kInteger)
    value->integer = static_cast<int64_t>(wire::Read64(input + payload_start));
  if (IsSizedType(type)) {
    for (uint32_t index = 0; index < payload_length; ++index)
      value->bytes[index] = input[payload_start + index];
  }
  if (type == ValueType::kList || type == ValueType::kMap) {
    if (depth >= kMaximumValueDepth)
      return SerializationStatus::kMalformed;
    const SerializationStatus status =
        type == ValueType::kList
            ? DecodeList(input, payload_start, payload_end, depth, arena, value)
            : DecodeMap(input, payload_start, payload_end, depth, arena, value);
    if (status != SerializationStatus::kOk) return status;
  }
  *offset = payload_end;
  return SerializationStatus::kOk;
}

}  // namespace

SerializationStatus SerializeValue(const Value& value, uint8_t* output,
                                    uint32_t capacity, uint32_t* length) {
  if (output == nullptr || length == nullptr)
    return SerializationStatus::kInvalidValue;
  Writer writer{output, capacity < kMaximumSerializedValueSize
                            ? capacity
                            : kMaximumSerializedValueSize,
                0};
  uint32_t node_count = 0;
  const SerializationStatus status =
      EncodeValue(value, &writer, 0, &node_count);
  if (status != SerializationStatus::kOk) return status;
  *length = writer.position;
  return SerializationStatus::kOk;
}

SerializationStatus DeserializeValue(const uint8_t* input, uint32_t length,
                                      ValueArena* arena, Value* value) {
  if (input == nullptr || arena == nullptr || value == nullptr ||
      length < kHeaderSize || length > kMaximumSerializedValueSize) {
    return SerializationStatus::kMalformed;
  }
  arena->value_count = 0;
  arena->entry_count = 0;
  uint32_t offset = 0;
  Value decoded{};
  const SerializationStatus status =
      DecodeValueAt(input, length, &offset, 0, arena, &decoded);
  if (status != SerializationStatus::kOk) return status;
  if (offset != length) return SerializationStatus::kMalformed;
  *value = decoded;
  return SerializationStatus::kOk;
}

}  // namespace ooos
