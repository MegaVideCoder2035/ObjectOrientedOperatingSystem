#include <stddef.h>
#include <stdint.h>

#include "ooos/serialization.h"
#include "errno.h"
#include "fcntl.h"
#include "ooos/file_descriptor.h"
#include "ooos/process.h"
#include "ooos/process_create_protocol.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "sys/stat.h"
#include "unistd.h"
#include "ooos/wire.h"

extern "C" char** environ;

namespace {

int CompareIntegers(const void* left, const void* right) {
  const int first = *static_cast<const int*>(left);
  const int second = *static_cast<const int*>(right);
  return (first > second) - (first < second);
}

int SmokePathRemoval() {
  constexpr char kPath[] = "/storage/libc-remove.smoke";
  int descriptor = open(kPath, O_CREAT | O_EXCL | O_WRONLY);
  if (descriptor < 0) return 25;
  if (close(descriptor) != 0) return 26;
  if (rmdir(kPath) == 0 || errno != ENOTDIR) return 27;
  if (unlink(kPath) != 0) return 28;
  struct stat information{};
  if (stat(kPath, &information) == 0 || errno != ENOENT) return 29;

  descriptor = open(kPath, O_CREAT | O_EXCL | O_WRONLY);
  if (descriptor < 0) return 30;
  if (close(descriptor) != 0 || remove(kPath) != 0) return 31;
  if (stat(kPath, &information) == 0 || errno != ENOENT) return 32;
  return 0;
}

uint16_t EncodeSmokePermissions(bool allow_weakest, uint8_t* output,
                                uint32_t capacity) {
  constexpr char kNames[][8] = {"read", "write", "execute"};
  constexpr uint8_t kNameLengths[] = {4, 5, 7};
  constexpr uint32_t kEntryCount = 3;
  constexpr uint32_t kGrantValueBytes = 13;
  const uint32_t list_payload_bytes = allow_weakest ? kGrantValueBytes : 0;
  const uint32_t value_bytes = sizeof(uint8_t) + sizeof(uint32_t) +
                               list_payload_bytes;
  uint32_t map_payload_bytes = 0;
  for (uint8_t name_length : kNameLengths)
    map_payload_bytes += sizeof(uint32_t) + name_length + value_bytes;
  const uint32_t total_bytes = sizeof(uint8_t) + sizeof(uint32_t) +
                               map_payload_bytes;
  if (output == nullptr || capacity < total_bytes ||
      total_bytes > UINT16_MAX) {
    return 0;
  }
  output[0] = static_cast<uint8_t>(ooos::ValueType::kMap);
  ooos::wire::Write32(output + 1, map_payload_bytes);
  uint32_t cursor = sizeof(uint8_t) + sizeof(uint32_t);
  for (uint32_t index = 0; index < kEntryCount; ++index) {
    ooos::wire::Write32(output + cursor, kNameLengths[index]);
    cursor += sizeof(uint32_t);
    for (uint32_t byte = 0; byte < kNameLengths[index]; ++byte)
      output[cursor++] = static_cast<uint8_t>(kNames[index][byte]);
    output[cursor++] = static_cast<uint8_t>(ooos::ValueType::kList);
    ooos::wire::Write32(output + cursor, list_payload_bytes);
    cursor += sizeof(uint32_t);
    if (allow_weakest) {
      output[cursor++] = static_cast<uint8_t>(ooos::ValueType::kInteger);
      ooos::wire::Write32(output + cursor, sizeof(uint64_t));
      cursor += sizeof(uint32_t);
      ooos::wire::Write64(output + cursor, 1);
      cursor += sizeof(uint64_t);
    }
  }
  return cursor == total_bytes ? static_cast<uint16_t>(total_bytes) : 0;
}

int SmokePermissionOwnership() {
  constexpr char kPath[] = "/storage/libc-permissions.smoke";
  const int descriptor = open(kPath, O_CREAT | O_EXCL | O_RDWR);
  if (descriptor < 0) return 33;
  uint8_t permissions[96]{};
  uint16_t permissions_length =
      EncodeSmokePermissions(false, permissions, sizeof(permissions));
  if (permissions_length == 0 ||
      ooos::userspace::SetObjectPermissions(descriptor, permissions,
                                            permissions_length) != 0) {
    (void)close(descriptor);
    return 34;
  }
  struct stat information{};
  if (fstat(descriptor, &information) == 0 || errno != EACCES) {
    (void)close(descriptor);
    return 35;
  }
  permissions_length =
      EncodeSmokePermissions(true, permissions, sizeof(permissions));
  if (permissions_length == 0 ||
      ooos::userspace::SetObjectPermissions(descriptor, permissions,
                                            permissions_length) != 0 ||
      fstat(descriptor, &information) != 0) {
    (void)close(descriptor);
    return 36;
  }
  return close(descriptor) == 0 && unlink(kPath) == 0 ? 0 : 37;
}

int LaunchConsoleDemoWhenMounted() {
  const int descriptor = open("/storage/console.elf", O_RDONLY);
  if (descriptor < 0) return errno == ENOENT ? 0 : 20;
  const int remove_status = SmokePathRemoval();
  if (remove_status != 0) {
    (void)close(descriptor);
    return remove_status;
  }
  const int permission_status = SmokePermissionOwnership();
  if (permission_status != 0) {
    (void)close(descriptor);
    return permission_status;
  }
  struct stat information{};
  if (fstat(descriptor, &information) != 0 || information.st_size <= 0 ||
      static_cast<uint64_t>(information.st_size) >
          ooos::module::kProcessCreateMaximumImageBytes) {
    (void)close(descriptor);
    return 21;
  }
  const uint32_t image_bytes = static_cast<uint32_t>(information.st_size);
  auto* image = static_cast<uint8_t*>(malloc(image_bytes));
  if (image == nullptr) {
    (void)close(descriptor);
    return 22;
  }
  uint32_t total = 0;
  while (total < image_bytes) {
    const ssize_t amount = pread(descriptor, image + total, image_bytes - total,
                                 static_cast<off_t>(total));
    if (amount <= 0) {
      free(image);
      (void)close(descriptor);
      return 23;
    }
    total += static_cast<uint32_t>(amount);
  }
  (void)close(descriptor);

  const char* arguments[] = {"console-demo"};
  uint64_t child = 0;
  const bool launched = ooos::userspace::CreateProcess(
      image, image_bytes, 1, arguments, 0, nullptr, &child);
  free(image);
  return launched && child != 0 ? 0 : 24;
}

}  // namespace

extern "C" int main(int argc, char** argv) {
  if (argc != 2 || strcmp(argv[0], "libc-smoke") != 0 ||
      strcmp(argv[1], "accepted") != 0) {
    return 11;
  }
  if (environ == nullptr || strcmp(environ[0], "OOOS_TEST=ready") != 0 ||
      environ[1] != nullptr) {
    return 12;
  }

  char* text = static_cast<char*>(malloc(8));
  if (text == nullptr) return 13;
  strcpy(text, "hello");
  char* resized = static_cast<char*>(realloc(text, 24));
  if (resized == nullptr) {
    free(text);
    return 14;
  }
  if (strcmp(resized, "hello") != 0) {
    free(resized);
    return 15;
  }
  free(resized);

  char formatted[32]{};
  if (snprintf(formatted, sizeof(formatted), "%s:%d:%x", "value", -17, 42) !=
          12 ||
      strcmp(formatted, "value:-17:2a") != 0) {
    return 17;
  }

  int values[] = {9, -4, 3, 1};
  qsort(values, sizeof(values) / sizeof(values[0]), sizeof(values[0]),
        CompareIntegers);
  for (size_t index = 1; index < sizeof(values) / sizeof(values[0]); ++index) {
    if (values[index - 1] > values[index]) return 16;
  }
  const int disk_demo_status = LaunchConsoleDemoWhenMounted();
  if (disk_demo_status != 0) return disk_demo_status;
  return 0;
}
