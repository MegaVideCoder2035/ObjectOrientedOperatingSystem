#include <cstdint>
#include <cstdlib>
#include <fstream>

#include "ooos/serialization.h"

namespace {

void* Allocate(void*, uint64_t size, uint64_t) {
  return std::malloc(static_cast<size_t>(size));
}

void Release(void*, void* memory, uint64_t, uint64_t) {
  std::free(memory);
}

ooos::Value Integer(int64_t number) {
  ooos::Value value{};
  value.type = ooos::ValueType::kInteger;
  value.integer = number;
  return value;
}

bool WriteDefaultPolicy(const char* path) {
  const uint8_t version_key[] = "format_version";
  const uint8_t tokens_key[] = "tokens";
  const uint8_t dominance_key[] = "dominance";
  const uint8_t weakest_key[] = "weakest";
  const uint8_t strongest_key[] = "strongest";
  const uint8_t matrix[] = {1, 0, 1, 1};
  const ooos::Value token_values[] = {Integer(1), Integer(2)};
  ooos::Value version = Integer(1);
  ooos::Value weakest = Integer(1);
  ooos::Value strongest = Integer(2);
  ooos::Value tokens{};
  tokens.type = ooos::ValueType::kList;
  tokens.elements = token_values;
  tokens.element_count = 2;
  ooos::Value dominance{};
  dominance.type = ooos::ValueType::kBytes;
  dominance.bytes = matrix;
  dominance.length = sizeof(matrix);
  const ooos::ValueMapEntry fields[] = {
      {sizeof(version_key) - 1, version_key, &version},
      {sizeof(tokens_key) - 1, tokens_key, &tokens},
      {sizeof(dominance_key) - 1, dominance_key, &dominance},
      {sizeof(weakest_key) - 1, weakest_key, &weakest},
      {sizeof(strongest_key) - 1, strongest_key, &strongest},
  };
  ooos::Value root{};
  root.type = ooos::ValueType::kMap;
  root.entries = fields;
  root.entry_count = sizeof(fields) / sizeof(fields[0]);

  const ooos::ValueAllocator allocator{nullptr, Allocate, Release};
  ooos::SerializedValue encoded{};
  if (ooos::SerializeValue(root, allocator, &encoded) !=
      ooos::SerializationStatus::kOk) {
    return false;
  }
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  if (output.good()) {
    output.write(reinterpret_cast<const char*>(encoded.data),
                 static_cast<std::streamsize>(encoded.length));
  }
  const bool written = output.good();
  ooos::ReleaseSerializedValue(allocator, &encoded);
  return written;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2 || !WriteDefaultPolicy(argv[1])) return 1;
  return 0;
}
