#include "ooos/user_startup.h"

#include <stddef.h>

namespace ooos::userspace {
namespace {

constexpr uint32_t kVersion2 = 2;
constexpr uint32_t kVersion3 = 3;
constexpr uint32_t kVersion4 = 4;
constexpr uint32_t kHeaderBytes = 12;
constexpr uint32_t kTrustedPeerBytes = 8;
constexpr uint32_t kApplicationHeaderBytes = 24;
constexpr uint32_t kMaximumArguments = 32;
constexpr uint32_t kMaximumStartupBytes = 4096;

char* g_empty_vector[1] = {nullptr};

uint32_t Read32(const uint8_t* input) {
  return static_cast<uint32_t>(input[0]) |
         (static_cast<uint32_t>(input[1]) << 8) |
         (static_cast<uint32_t>(input[2]) << 16) |
         (static_cast<uint32_t>(input[3]) << 24);
}

uint64_t Read64(const uint8_t* input) {
  uint64_t value = 0;
  for (uint32_t index = 0; index < 8; ++index)
    value |= static_cast<uint64_t>(input[index]) << (index * 8);
  return value;
}

bool VectorFits(const uint8_t* startup, uintptr_t base, uint32_t vector_offset,
                uint32_t count, uint32_t strings_offset,
                uint32_t strings_bytes) {
  const uint64_t vector_bytes = static_cast<uint64_t>(count + 1) * 8;
  if ((vector_offset & 7) != 0 || vector_offset > kMaximumStartupBytes ||
      vector_bytes > kMaximumStartupBytes - vector_offset ||
      vector_offset + vector_bytes > strings_offset) {
    return false;
  }
  const uint64_t strings_begin = base + strings_offset;
  const uint64_t strings_end = strings_begin + strings_bytes;
  for (uint32_t index = 0; index < count; ++index) {
    const uint64_t pointer = Read64(startup + vector_offset + index * 8);
    if (pointer < strings_begin || pointer >= strings_end) return false;
    const auto* string = reinterpret_cast<const uint8_t*>(pointer);
    uint64_t cursor = pointer;
    while (cursor < strings_end && *string != 0) {
      ++cursor;
      ++string;
    }
    if (cursor == strings_end) return false;
  }
  return Read64(startup + vector_offset + count * 8) == 0;
}

}  // namespace

bool DecodeUserStartupInfo(const uint8_t* startup, UserStartupInfo* output) {
  if (startup == nullptr || output == nullptr) return false;
  const uintptr_t base = reinterpret_cast<uintptr_t>(startup);
  if (base > UINTPTR_MAX - kMaximumStartupBytes) return false;
  const uint32_t version = Read32(startup);
  if (version == kVersion2 || version == kVersion3) {
    output->argc = 0;
    output->argv = g_empty_vector;
    output->environment = g_empty_vector;
    output->discovery_endpoint = Read32(startup + 8);
    return true;
  }
  if (version != kVersion4) return false;

  const uint32_t handle_count = Read32(startup + 4);
  const uint64_t extension_offset64 =
      kHeaderBytes + static_cast<uint64_t>(handle_count) * 4 +
      kTrustedPeerBytes;
  if (extension_offset64 > kMaximumStartupBytes - kApplicationHeaderBytes)
    return false;
  const uint32_t extension_offset = static_cast<uint32_t>(extension_offset64);
  const uint32_t argc = Read32(startup + extension_offset);
  const uint32_t environment_count = Read32(startup + extension_offset + 4);
  const uint32_t argv_offset = Read32(startup + extension_offset + 8);
  const uint32_t environment_offset =
      Read32(startup + extension_offset + 12);
  const uint32_t strings_offset = Read32(startup + extension_offset + 16);
  const uint32_t strings_bytes = Read32(startup + extension_offset + 20);
  const uint64_t argv_end =
      static_cast<uint64_t>(argv_offset) +
      (static_cast<uint64_t>(argc) + 1) * sizeof(uint64_t);
  const uint64_t environment_end =
      static_cast<uint64_t>(environment_offset) +
      (static_cast<uint64_t>(environment_count) + 1) * sizeof(uint64_t);
  if (argc > kMaximumArguments || environment_count > kMaximumArguments ||
      strings_offset > kMaximumStartupBytes ||
      strings_bytes > kMaximumStartupBytes - strings_offset ||
      argv_offset < extension_offset + kApplicationHeaderBytes ||
      environment_offset < argv_end || strings_offset < environment_end) {
    return false;
  }
  if (!VectorFits(startup, base, argv_offset, argc, strings_offset,
                  strings_bytes) ||
      !VectorFits(startup, base, environment_offset, environment_count,
                  strings_offset, strings_bytes)) {
    return false;
  }

  output->argc = static_cast<int>(argc);
  output->argv = reinterpret_cast<char**>(
      const_cast<uint8_t*>(startup + argv_offset));
  output->environment = reinterpret_cast<char**>(
      const_cast<uint8_t*>(startup + environment_offset));
  output->discovery_endpoint = Read32(startup + 8);
  return true;
}

}  // namespace ooos::userspace
