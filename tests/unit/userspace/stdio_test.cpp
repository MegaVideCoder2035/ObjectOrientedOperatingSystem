#include <cstddef>
#include <cstdint>

#include "errno.h"
#include "fcntl.h"
#include "stdio.h"
#include "unistd.h"

namespace {

constexpr char kContents[] = "ab\ncd";
constexpr size_t kContentsLength = sizeof(kContents) - 1;
size_t g_offset = 0;
bool g_open = false;
int g_errno = 0;

int ReadLineAndPosition() {
  g_offset = 0;
  FILE* stream = fopen("fixture", "r");
  if (stream == nullptr) return 1;
  if (fgetc(stream) != 'a' || ftell(stream) != 1) return 2;

  fpos_t position = -1;
  if (fgetpos(stream, &position) != 0 || position != 1) return 3;
  if (fgetc(stream) != 'b' || fgetpos(stream, &position) != 0 ||
      position != 2) {
    return 4;
  }

  char line[8]{};
  if (fgets(line, sizeof(line), stream) != line || line[0] != '\n' ||
      line[1] != '\0') {
    return 5;
  }
  if (fsetpos(stream, &position) != 0 ||
      fgets(line, sizeof(line), stream) != line || line[0] != '\n' ||
      line[1] != '\0') {
    return 6;
  }
  if (fclose(stream) != 0) return 7;
  return 0;
}

int PushbackAndEof() {
  g_offset = 0;
  FILE* stream = fopen("fixture", "r");
  if (stream == nullptr) return 11;
  char contents[sizeof(kContents)]{};
  if (fread(contents, 1, sizeof(contents), stream) != kContentsLength ||
      !feof(stream)) {
    return 12;
  }
  if (ungetc('!', stream) != '!' || feof(stream) ||
      ftell(stream) != static_cast<long>(kContentsLength - 1)) {
    return 13;
  }
  if (ungetc('?', stream) != EOF || ferror(stream)) return 14;
  if (fgetc(stream) != '!' ||
      ftell(stream) != static_cast<long>(kContentsLength))
    return 15;
  if (fgetc(stream) != EOF || !feof(stream)) return 16;
  if (fclose(stream) != 0) return 17;
  return 0;
}

int InvalidArguments() {
  g_offset = 0;
  FILE* stream = fopen("fixture", "r");
  if (stream == nullptr) return 21;
  fpos_t position = 0;
  if (fgetpos(stream, nullptr) != -1 || errno != EINVAL) return 22;
  if (fsetpos(stream, nullptr) != -1 || errno != EINVAL) return 23;
  if (fgets(nullptr, 2, stream) != nullptr || errno != EINVAL) return 24;
  if (fgets(nullptr, 0, stream) != nullptr || errno != EINVAL) return 25;
  if (fsetpos(stream, &position) != 0 || fgetc(stream) != 'a') return 26;
  if (fclose(stream) != 0) return 27;
  return 0;
}

}  // namespace

extern "C" int* __ooos_errno_location(void) { return &g_errno; }

extern "C" int open(const char*, int, ...) {
  if (g_open) return -1;
  g_open = true;
  return 3;
}

extern "C" int close(int descriptor) {
  if (descriptor != 3 || !g_open) return -1;
  g_open = false;
  return 0;
}

extern "C" ssize_t read(int descriptor, void* buffer, size_t count) {
  if (descriptor != 3 || !g_open) return -1;
  const size_t available = g_offset < kContentsLength
                               ? kContentsLength - g_offset
                               : 0;
  const size_t amount = count < available ? count : available;
  auto* destination = static_cast<char*>(buffer);
  for (size_t index = 0; index < amount; ++index)
    destination[index] = kContents[g_offset + index];
  g_offset += amount;
  return static_cast<ssize_t>(amount);
}

extern "C" ssize_t write(int, const void*, size_t) { return -1; }

extern "C" off_t lseek(int descriptor, off_t offset, int whence) {
  if (descriptor != 3 || !g_open) return -1;
  off_t base = 0;
  if (whence == SEEK_CUR) base = static_cast<off_t>(g_offset);
  else if (whence == SEEK_END) base = static_cast<off_t>(kContentsLength);
  else if (whence != SEEK_SET) return -1;
  if (base + offset < 0 || base + offset > static_cast<off_t>(kContentsLength))
    return -1;
  g_offset = static_cast<size_t>(base + offset);
  return static_cast<off_t>(g_offset);
}

int main() {
  int result = ReadLineAndPosition();
  if (result != 0) return result;
  result = PushbackAndEof();
  if (result != 0) return result;
  return InvalidArguments();
}
