#include "ooos/serialization.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

constexpr uint64_t kValueAlignment = alignof(Value);
constexpr uint64_t kEntryAlignment = alignof(ValueMapEntry);

uint32_t EffectiveMaximumDepth(const SerializationLimits& limits) {
  return limits.maximum_depth < kHardMaximumValueDepth
             ? limits.maximum_depth
             : kHardMaximumValueDepth;
}

bool ValidAllocator(const ValueAllocator& allocator) {
  return allocator.allocate != nullptr && allocator.release != nullptr;
}

bool IsSizedType(ValueType type) {
  return type == ValueType::kString || type == ValueType::kBytes;
}

bool IsKnownType(uint8_t type) {
  return type <= static_cast<uint8_t>(ValueType::kMap);
}

bool AddSize(uint64_t amount, uint64_t* total) {
  if (total == nullptr || amount > UINT64_MAX - *total) return false;
  *total += amount;
  return true;
}

uint64_t AlignUp(uint64_t value, uint64_t alignment) {
  const uint64_t mask = alignment - 1;
  if (value > UINT64_MAX - mask) return UINT64_MAX;
  return (value + mask) & ~mask;
}

struct Measure {
  uint64_t encoded_size;
  uint64_t node_count;
};

SerializationStatus MeasureValue(const Value& value, uint32_t depth,
                                 const SerializationLimits& limits,
                                 Measure* measure) {
  if (measure == nullptr || !IsKnownType(static_cast<uint8_t>(value.type)))
    return SerializationStatus::kInvalidValue;
  if (depth > EffectiveMaximumDepth(limits))
    return SerializationStatus::kLimitExceeded;
  measure->encoded_size = kValueHeaderBytes;
  measure->node_count = 1;

  if (value.type == ValueType::kBoolean) {
    if (!AddSize(1, &measure->encoded_size))
      return SerializationStatus::kInvalidValue;
  } else if (value.type == ValueType::kInteger) {
    if (!AddSize(8, &measure->encoded_size))
      return SerializationStatus::kInvalidValue;
  } else if (IsSizedType(value.type)) {
    if (value.length != 0 && value.bytes == nullptr)
      return SerializationStatus::kInvalidValue;
    if (!AddSize(value.length, &measure->encoded_size))
      return SerializationStatus::kInvalidValue;
  } else if (value.type == ValueType::kList) {
    if (value.element_count != 0 && value.elements == nullptr)
      return SerializationStatus::kInvalidValue;
    for (uint32_t index = 0; index < value.element_count; ++index) {
      Measure child{};
      const SerializationStatus status =
          MeasureValue(value.elements[index], depth + 1, limits, &child);
      if (status != SerializationStatus::kOk) return status;
      if (!AddSize(child.encoded_size, &measure->encoded_size) ||
          !AddSize(child.node_count, &measure->node_count)) {
        return SerializationStatus::kInvalidValue;
      }
    }
  } else if (value.type == ValueType::kMap) {
    if (value.entry_count != 0 && value.entries == nullptr)
      return SerializationStatus::kInvalidValue;
    for (uint32_t index = 0; index < value.entry_count; ++index) {
      const ValueMapEntry& entry = value.entries[index];
      if (entry.key_length == 0 || entry.key == nullptr ||
          entry.value == nullptr) {
        return SerializationStatus::kInvalidValue;
      }
      Measure child{};
      const SerializationStatus status =
          MeasureValue(*entry.value, depth + 1, limits, &child);
      if (status != SerializationStatus::kOk) return status;
      if (!AddSize(sizeof(uint32_t), &measure->encoded_size) ||
          !AddSize(entry.key_length, &measure->encoded_size) ||
          !AddSize(child.encoded_size, &measure->encoded_size) ||
          !AddSize(child.node_count, &measure->node_count)) {
        return SerializationStatus::kInvalidValue;
      }
    }
  }

  if (measure->node_count > limits.maximum_nodes ||
      measure->encoded_size - kValueHeaderBytes > UINT32_MAX) {
    return SerializationStatus::kLimitExceeded;
  }
  return SerializationStatus::kOk;
}

struct Writer {
  uint8_t* output;
  uint64_t capacity;
  uint64_t position;
};

bool Reserve(const Writer& writer, uint64_t count) {
  return writer.position <= writer.capacity &&
         count <= writer.capacity - writer.position;
}

SerializationStatus EncodeValue(const Value& value, Writer* writer) {
  if (writer == nullptr || !Reserve(*writer, kValueHeaderBytes))
    return SerializationStatus::kInvalidValue;
  const uint64_t header = writer->position;
  writer->position += kValueHeaderBytes;
  const uint64_t payload_start = writer->position;

  if (value.type == ValueType::kBoolean) {
    if (!Reserve(*writer, 1)) return SerializationStatus::kInvalidValue;
    writer->output[writer->position++] = value.boolean ? 1 : 0;
  } else if (value.type == ValueType::kInteger) {
    if (!Reserve(*writer, 8)) return SerializationStatus::kInvalidValue;
    wire::Write64(writer->output + writer->position,
                  static_cast<uint64_t>(value.integer));
    writer->position += 8;
  } else if (IsSizedType(value.type)) {
    if (!Reserve(*writer, value.length))
      return SerializationStatus::kInvalidValue;
    for (uint32_t index = 0; index < value.length; ++index)
      writer->output[writer->position + index] = value.bytes[index];
    writer->position += value.length;
  } else if (value.type == ValueType::kList) {
    for (uint32_t index = 0; index < value.element_count; ++index) {
      const SerializationStatus status =
          EncodeValue(value.elements[index], writer);
      if (status != SerializationStatus::kOk) return status;
    }
  } else if (value.type == ValueType::kMap) {
    for (uint32_t index = 0; index < value.entry_count; ++index) {
      const ValueMapEntry& entry = value.entries[index];
      if (!Reserve(*writer, sizeof(uint32_t) + entry.key_length))
        return SerializationStatus::kInvalidValue;
      wire::Write32(writer->output + writer->position, entry.key_length);
      writer->position += sizeof(uint32_t);
      for (uint32_t key_index = 0; key_index < entry.key_length; ++key_index)
        writer->output[writer->position + key_index] = entry.key[key_index];
      writer->position += entry.key_length;
      const SerializationStatus status = EncodeValue(*entry.value, writer);
      if (status != SerializationStatus::kOk) return status;
    }
  }

  const uint64_t payload_size = writer->position - payload_start;
  if (payload_size > UINT32_MAX) return SerializationStatus::kLimitExceeded;
  writer->output[header] = static_cast<uint8_t>(value.type);
  wire::Write32(writer->output + header + 1,
                static_cast<uint32_t>(payload_size));
  return SerializationStatus::kOk;
}

struct ScanStats {
  uint64_t node_count;
  uint64_t entry_count;
  uint64_t byte_count;
};

SerializationStatus ScanValue(const uint8_t* input, uint64_t end,
                              uint64_t* offset, uint32_t depth,
                              const SerializationLimits& limits,
                              ScanStats* stats);

SerializationStatus ScanValuePayload(const uint8_t* input, uint64_t start,
                                     uint64_t end, ValueType type,
                                     uint32_t depth,
                                     const SerializationLimits& limits,
                                     ScanStats* stats) {
  uint64_t position = start;
  if (type == ValueType::kList) {
    while (position < end) {
      const SerializationStatus status =
          ScanValue(input, end, &position, depth + 1, limits, stats);
      if (status != SerializationStatus::kOk) return status;
    }
  } else if (type == ValueType::kMap) {
    while (position < end) {
      if (end - position < sizeof(uint32_t))
        return SerializationStatus::kMalformed;
      const uint32_t key_length = wire::Read32(input + position);
      position += sizeof(uint32_t);
      if (key_length == 0 || key_length > end - position)
        return SerializationStatus::kMalformed;
      if (!AddSize(key_length, &stats->byte_count) ||
          stats->entry_count == UINT32_MAX) {
        return SerializationStatus::kLimitExceeded;
      }
      ++stats->entry_count;
      position += key_length;
      const SerializationStatus status =
          ScanValue(input, end, &position, depth + 1, limits, stats);
      if (status != SerializationStatus::kOk) return status;
    }
  }
  return position == end ? SerializationStatus::kOk
                         : SerializationStatus::kMalformed;
}

SerializationStatus ScanValue(const uint8_t* input, uint64_t end,
                              uint64_t* offset, uint32_t depth,
                              const SerializationLimits& limits,
                              ScanStats* stats) {
  if (offset == nullptr || stats == nullptr || end < *offset ||
      end - *offset < kValueHeaderBytes) {
    return SerializationStatus::kMalformed;
  }
  if (depth > EffectiveMaximumDepth(limits) ||
      stats->node_count >= limits.maximum_nodes)
    return SerializationStatus::kLimitExceeded;
  ++stats->node_count;

  const uint64_t header = *offset;
  const uint8_t raw_type = input[header];
  if (!IsKnownType(raw_type)) return SerializationStatus::kMalformed;
  const ValueType type = static_cast<ValueType>(raw_type);
  const uint32_t payload_length = wire::Read32(input + header + 1);
  const uint64_t payload_start = header + kValueHeaderBytes;
  if (payload_length > end - payload_start)
    return SerializationStatus::kMalformed;
  const uint64_t payload_end = payload_start + payload_length;

  if ((type == ValueType::kNull && payload_length != 0) ||
      (type == ValueType::kBoolean && payload_length != 1) ||
      (type == ValueType::kInteger && payload_length != 8)) {
    return SerializationStatus::kMalformed;
  }
  if (type == ValueType::kBoolean && input[payload_start] > 1)
    return SerializationStatus::kMalformed;
  if (IsSizedType(type) && !AddSize(payload_length, &stats->byte_count))
    return SerializationStatus::kLimitExceeded;
  if (type == ValueType::kList || type == ValueType::kMap) {
    const SerializationStatus status = ScanValuePayload(
        input, payload_start, payload_end, type, depth, limits, stats);
    if (status != SerializationStatus::kOk) return status;
  }
  *offset = payload_end;
  return SerializationStatus::kOk;
}

bool AlignAndAccumulate(uint64_t size, uint64_t alignment, uint64_t* total) {
  if (total == nullptr) return false;
  const uint64_t aligned = AlignUp(*total, alignment);
  if (aligned == UINT64_MAX || size > UINT64_MAX - aligned) return false;
  *total = aligned + size;
  return true;
}

struct Decoder {
  const uint8_t* input;
  Value* values;
  uint64_t value_capacity;
  uint64_t value_count;
  ValueMapEntry* entries;
  uint64_t entry_capacity;
  uint64_t entry_count;
  uint8_t* bytes;
  uint64_t byte_capacity;
  uint64_t byte_count;
};

bool ReserveValues(Decoder* decoder, uint32_t count, Value** values) {
  if (decoder == nullptr || values == nullptr ||
      count > decoder->value_capacity - decoder->value_count) {
    return false;
  }
  *values = decoder->values + decoder->value_count;
  decoder->value_count += count;
  return true;
}

bool ReserveEntries(Decoder* decoder, uint32_t count,
                    ValueMapEntry** entries) {
  if (decoder == nullptr || entries == nullptr ||
      count > decoder->entry_capacity - decoder->entry_count) {
    return false;
  }
  *entries = decoder->entries + decoder->entry_count;
  decoder->entry_count += count;
  return true;
}

bool CopyBytes(Decoder* decoder, const uint8_t* input, uint32_t length,
               const uint8_t** copied) {
  if (decoder == nullptr || copied == nullptr ||
      length > decoder->byte_capacity - decoder->byte_count) {
    return false;
  }
  *copied = decoder->bytes + decoder->byte_count;
  for (uint32_t index = 0; index < length; ++index)
    decoder->bytes[decoder->byte_count + index] = input[index];
  decoder->byte_count += length;
  return true;
}

uint32_t CountListChildren(const uint8_t* input, uint64_t start,
                           uint64_t end) {
  uint32_t count = 0;
  for (uint64_t position = start; position < end;) {
    const uint32_t payload_length = wire::Read32(input + position + 1);
    position += kValueHeaderBytes + payload_length;
    ++count;
  }
  return count;
}

uint32_t CountMapEntries(const uint8_t* input, uint64_t start,
                         uint64_t end) {
  uint32_t count = 0;
  for (uint64_t position = start; position < end;) {
    const uint32_t key_length = wire::Read32(input + position);
    position += sizeof(uint32_t) + key_length;
    const uint32_t payload_length = wire::Read32(input + position + 1);
    position += kValueHeaderBytes + payload_length;
    ++count;
  }
  return count;
}

SerializationStatus DecodeAt(Decoder* decoder, uint64_t end,
                             uint64_t* offset, uint32_t depth, Value* value);

SerializationStatus DecodeList(Decoder* decoder, uint64_t start,
                               uint64_t end, uint32_t depth, Value* value) {
  const uint32_t count = CountListChildren(decoder->input, start, end);
  Value* children = nullptr;
  if (count != 0 && !ReserveValues(decoder, count, &children))
    return SerializationStatus::kMalformed;
  value->elements = children;
  value->element_count = count;
  uint64_t position = start;
  for (uint32_t index = 0; index < count; ++index) {
    const SerializationStatus status =
        DecodeAt(decoder, end, &position, depth + 1, &children[index]);
    if (status != SerializationStatus::kOk) return status;
  }
  return SerializationStatus::kOk;
}

SerializationStatus DecodeMap(Decoder* decoder, uint64_t start,
                              uint64_t end, uint32_t depth, Value* value) {
  const uint32_t count = CountMapEntries(decoder->input, start, end);
  ValueMapEntry* entries = nullptr;
  if (count != 0 && !ReserveEntries(decoder, count, &entries))
    return SerializationStatus::kMalformed;
  value->entries = entries;
  value->entry_count = count;

  uint64_t position = start;
  for (uint32_t index = 0; index < count; ++index) {
    const uint32_t key_length = wire::Read32(decoder->input + position);
    position += sizeof(uint32_t);
    if (!CopyBytes(decoder, decoder->input + position, key_length,
                   &entries[index].key)) {
      return SerializationStatus::kMalformed;
    }
    entries[index].key_length = key_length;
    position += key_length;

    Value* child = nullptr;
    if (!ReserveValues(decoder, 1, &child))
      return SerializationStatus::kMalformed;
    entries[index].value = child;
    const SerializationStatus status =
        DecodeAt(decoder, end, &position, depth + 1, child);
    if (status != SerializationStatus::kOk) return status;
  }
  return position == end ? SerializationStatus::kOk
                         : SerializationStatus::kMalformed;
}

SerializationStatus DecodeAt(Decoder* decoder, uint64_t end,
                             uint64_t* offset, uint32_t depth, Value* value) {
  if (decoder == nullptr || offset == nullptr || value == nullptr ||
      end < *offset || end - *offset < kValueHeaderBytes) {
    return SerializationStatus::kMalformed;
  }
  const uint64_t header = *offset;
  const ValueType type = static_cast<ValueType>(decoder->input[header]);
  const uint32_t payload_length = wire::Read32(decoder->input + header + 1);
  const uint64_t payload_start = header + kValueHeaderBytes;
  const uint64_t payload_end = payload_start + payload_length;
  *value = Value{};
  value->type = type;
  if (type == ValueType::kBoolean) {
    value->boolean = decoder->input[payload_start] != 0;
  } else if (type == ValueType::kInteger) {
    value->integer =
        static_cast<int64_t>(wire::Read64(decoder->input + payload_start));
  } else if (IsSizedType(type)) {
    value->length = payload_length;
    if (!CopyBytes(decoder, decoder->input + payload_start, payload_length,
                   &value->bytes)) {
      return SerializationStatus::kMalformed;
    }
  } else if (type == ValueType::kList) {
    const SerializationStatus status =
        DecodeList(decoder, payload_start, payload_end, depth, value);
    if (status != SerializationStatus::kOk) return status;
  } else if (type == ValueType::kMap) {
    const SerializationStatus status =
        DecodeMap(decoder, payload_start, payload_end, depth, value);
    if (status != SerializationStatus::kOk) return status;
  }
  *offset = payload_end;
  return SerializationStatus::kOk;
}

}  // namespace

SerializationStatus SerializeValue(
    const Value& value, const ValueAllocator& allocator,
    SerializedValue* output, const SerializationLimits& limits) {
  if (output == nullptr || !ValidAllocator(allocator) ||
      limits.maximum_nodes == 0) {
    return SerializationStatus::kInvalidValue;
  }
  if (output->data != nullptr) return SerializationStatus::kInvalidValue;
  *output = SerializedValue{};
  Measure measure{};
  const SerializationStatus measured =
      MeasureValue(value, 0, limits, &measure);
  if (measured != SerializationStatus::kOk) return measured;

  const uint64_t allocation_size = measure.encoded_size;
  auto* data = static_cast<uint8_t*>(
      allocator.allocate(allocator.context, allocation_size, 1));
  if (data == nullptr) return SerializationStatus::kOutOfMemory;
  Writer writer{data, allocation_size, 0};
  const SerializationStatus encoded = EncodeValue(value, &writer);
  if (encoded != SerializationStatus::kOk || writer.position != allocation_size) {
    allocator.release(allocator.context, data, allocation_size, 1);
    return encoded == SerializationStatus::kOk ? SerializationStatus::kInvalidValue
                                                : encoded;
  }
  output->data = data;
  output->length = allocation_size;
  output->allocation_size = allocation_size;
  return SerializationStatus::kOk;
}

SerializationStatus DeserializeValue(
    const uint8_t* input, uint64_t length, const ValueAllocator& allocator,
    ValueDocument* output, const SerializationLimits& limits) {
  if (output == nullptr || !ValidAllocator(allocator) || input == nullptr ||
      length < kValueHeaderBytes || limits.maximum_nodes == 0) {
    return SerializationStatus::kMalformed;
  }
  if (output->allocation != nullptr) return SerializationStatus::kInvalidValue;
  *output = ValueDocument{};

  ScanStats stats{};
  uint64_t scan_offset = 0;
  const SerializationStatus scanned =
      ScanValue(input, length, &scan_offset, 0, limits, &stats);
  if (scanned != SerializationStatus::kOk) return scanned;
  if (scan_offset != length || stats.node_count == 0 ||
      stats.node_count > UINT32_MAX || stats.entry_count > UINT32_MAX) {
    return SerializationStatus::kMalformed;
  }

  uint64_t allocation_size = 0;
  if (!AlignAndAccumulate(stats.node_count * sizeof(Value), kValueAlignment,
                          &allocation_size) ||
      !AlignAndAccumulate(stats.entry_count * sizeof(ValueMapEntry),
                          kEntryAlignment, &allocation_size) ||
      !AddSize(stats.byte_count, &allocation_size)) {
    return SerializationStatus::kLimitExceeded;
  }
  void* allocation = allocator.allocate(allocator.context, allocation_size,
                                        kValueAlignment > kEntryAlignment
                                            ? kValueAlignment
                                            : kEntryAlignment);
  if (allocation == nullptr) return SerializationStatus::kOutOfMemory;

  auto* base = static_cast<uint8_t*>(allocation);
  Value* values = reinterpret_cast<Value*>(base);
  const uint64_t values_size = stats.node_count * sizeof(Value);
  const uint64_t entries_offset = AlignUp(values_size, kEntryAlignment);
  auto* entries = reinterpret_cast<ValueMapEntry*>(base + entries_offset);
  const uint64_t entries_end =
      entries_offset + stats.entry_count * sizeof(ValueMapEntry);
  const uint64_t bytes_offset = entries_end;
  auto* bytes = base + bytes_offset;
  Decoder decoder{input, values, stats.node_count, 1, entries,
                  stats.entry_count, 0, bytes, stats.byte_count, 0};
  uint64_t decode_offset = 0;
  const SerializationStatus decoded =
      DecodeAt(&decoder, length, &decode_offset, 0, &values[0]);
  if (decoded != SerializationStatus::kOk || decode_offset != length ||
      decoder.value_count != stats.node_count ||
      decoder.entry_count != stats.entry_count ||
      decoder.byte_count != stats.byte_count) {
    allocator.release(allocator.context, allocation, allocation_size,
                      kValueAlignment > kEntryAlignment ? kValueAlignment
                                                        : kEntryAlignment);
    return decoded == SerializationStatus::kOk ? SerializationStatus::kMalformed
                                               : decoded;
  }
  output->root = values[0];
  output->allocation = allocation;
  output->allocation_size = allocation_size;
  return SerializationStatus::kOk;
}

void ReleaseSerializedValue(const ValueAllocator& allocator,
                           SerializedValue* value) {
  if (value == nullptr) return;
  if (value->data != nullptr && !ValidAllocator(allocator)) return;
  if (value->data != nullptr)
    allocator.release(allocator.context, value->data, value->allocation_size,
                      1);
  *value = SerializedValue{};
}

void ReleaseValueDocument(const ValueAllocator& allocator,
                          ValueDocument* document) {
  if (document == nullptr) return;
  if (document->allocation != nullptr && !ValidAllocator(allocator)) return;
  if (document->allocation != nullptr) {
    allocator.release(allocator.context, document->allocation,
                      document->allocation_size,
                      kValueAlignment > kEntryAlignment ? kValueAlignment
                                                        : kEntryAlignment);
  }
  *document = ValueDocument{};
}

}  // namespace ooos
