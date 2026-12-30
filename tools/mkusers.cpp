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

ooos::Value U64(uint64_t number, uint8_t bytes[8]) {
  for (uint32_t i = 0; i < 8; ++i)
    bytes[i] = static_cast<uint8_t>(number >> (i * 8));
  ooos::Value value{};
  value.type = ooos::ValueType::kBytes;
  value.bytes = bytes;
  value.length = 8;
  return value;
}

bool WriteDefaultDatabase(const char* path) {
  const uint8_t version_key[] = "format_version";
  const uint8_t next_id_key[] = "next_user_id";
  const uint8_t users_key[] = "users";
  const uint8_t id_key[] = "id";
  const uint8_t parent_key[] = "parent_id";
  const uint8_t tokens_key[] = "tokens";

  ooos::Value version = Integer(1);
  uint8_t next_user_id_bytes[8]{};
  uint8_t id_bytes[8]{};
  uint8_t parent_id_bytes[8]{};
  ooos::Value next_user_id = U64(2, next_user_id_bytes);
  ooos::Value id = U64(1, id_bytes);
  ooos::Value parent_id = U64(0, parent_id_bytes);
  ooos::Value superuser_token = Integer(2);
  const ooos::Value token_values[] = {superuser_token};
  ooos::Value tokens{};
  tokens.type = ooos::ValueType::kList;
  tokens.elements = token_values;
  tokens.element_count = 1;
  const ooos::ValueMapEntry root_fields[] = {
      {sizeof(id_key) - 1, id_key, &id},
      {sizeof(parent_key) - 1, parent_key, &parent_id},
      {sizeof(tokens_key) - 1, tokens_key, &tokens},
  };
  ooos::Value root_user{};
  root_user.type = ooos::ValueType::kMap;
  root_user.entries = root_fields;
  root_user.entry_count = sizeof(root_fields) / sizeof(root_fields[0]);
  const ooos::Value account_values[] = {root_user};
  ooos::Value users{};
  users.type = ooos::ValueType::kList;
  users.elements = account_values;
  users.element_count = 1;
  const ooos::ValueMapEntry fields[] = {
      {sizeof(version_key) - 1, version_key, &version},
      {sizeof(next_id_key) - 1, next_id_key, &next_user_id},
      {sizeof(users_key) - 1, users_key, &users},
  };
  ooos::Value database{};
  database.type = ooos::ValueType::kMap;
  database.entries = fields;
  database.entry_count = sizeof(fields) / sizeof(fields[0]);

  const ooos::ValueAllocator allocator{nullptr, Allocate, Release};
  ooos::SerializedValue encoded{};
  if (ooos::SerializeValue(database, allocator, &encoded) !=
      ooos::SerializationStatus::kOk)
    return false;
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
  if (argc != 2 || !WriteDefaultDatabase(argv[1])) return 1;
  return 0;
}
