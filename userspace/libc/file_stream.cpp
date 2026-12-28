#include <stddef.h>
#include <stdint.h>
#include <limits.h>

#include "errno.h"
#include "fcntl.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "unistd.h"

struct ooos_FILE {
  int descriptor = -1;
  int flags = 0;
  char* buffer = nullptr;
  size_t buffer_length = 0;
  size_t buffer_offset = 0;
  unsigned char pushback_character = 0;
  uint8_t direction = 0;
  bool eof = false;
  bool error = false;
  bool has_pushback = false;
  bool owns_buffer = false;
  bool static_storage = false;
  uint8_t buffering = 0;
  ooos_FILE* next = nullptr;
};

namespace {

constexpr size_t kFileBufferBytes = 4096;
constexpr uint8_t kNoDirection = 0;
constexpr uint8_t kReadDirection = 1;
constexpr uint8_t kWriteDirection = 2;
constexpr int kStreamReadable = 1;
constexpr int kStreamWritable = 2;
constexpr uint8_t kLineBuffering = 1;
constexpr uint8_t kNoBuffering = 2;

FILE* g_streams = nullptr;
char g_stdin_buffer[kFileBufferBytes]{};
char g_stdout_buffer[kFileBufferBytes]{};
char g_stderr_buffer[kFileBufferBytes]{};
FILE g_stdin_stream{};
FILE g_stdout_stream{};
FILE g_stderr_stream{};
bool g_standard_streams_initialized = false;

bool IsStream(FILE* candidate) {
  for (FILE* stream = g_streams; stream != nullptr; stream = stream->next)
    if (stream == candidate) return true;
  return false;
}

int FlushOutput(FILE* stream) {
  while (stream->buffer_length != 0) {
    const ssize_t written =
        write(stream->descriptor, stream->buffer, stream->buffer_length);
    if (written < 0) {
      stream->error = true;
      return EOF;
    }
    if (written == 0) {
      stream->error = true;
      errno = EIO;
      return EOF;
    }
    const size_t amount = static_cast<size_t>(written);
    if (amount < stream->buffer_length) {
      memmove(stream->buffer, stream->buffer + amount,
              stream->buffer_length - amount);
    }
    stream->buffer_length -= amount;
  }
  stream->buffer_offset = 0;
  return 0;
}

int DiscardInput(FILE* stream) {
  if (stream->direction != kReadDirection) return 0;
  const size_t unread = stream->buffer_length - stream->buffer_offset;
  if (unread != 0 &&
      lseek(stream->descriptor, -static_cast<off_t>(unread), SEEK_CUR) < 0) {
    stream->error = true;
    return EOF;
  }
  stream->buffer_length = 0;
  stream->buffer_offset = 0;
  stream->has_pushback = false;
  stream->direction = kNoDirection;
  return 0;
}

bool ParseMode(const char* mode, int* flags, bool* readable, bool* writable) {
  if (mode == nullptr || flags == nullptr || readable == nullptr ||
      writable == nullptr || mode[0] == '\0') {
    return false;
  }
  const char initial = mode[0];
  if (initial != 'r' && initial != 'w' && initial != 'a') return false;
  bool plus = false;
  bool binary = false;
  uint32_t index = 1;
  for (; index < 3 && mode[index] != '\0'; ++index) {
    if (mode[index] == '+' && !plus) plus = true;
    else if (mode[index] == 'b' && !binary) binary = true;
    else return false;
  }
  if (mode[index] != '\0') return false;
  *readable = initial == 'r' || plus;
  *writable = initial != 'r' || plus;
  if (initial == 'r') {
    *flags = plus ? O_RDWR : O_RDONLY;
  } else if (initial == 'w') {
    *flags = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC;
  } else {
    *flags = (plus ? O_RDWR : O_WRONLY) | O_APPEND | O_CREAT;
  }
  (void)binary;
  return true;
}

void UnlinkStream(FILE* target) {
  FILE** link = &g_streams;
  while (*link != nullptr) {
    if (*link == target) {
      *link = target->next;
      return;
    }
    link = &(*link)->next;
  }
}

}  // namespace

extern "C" FILE* fopen(const char* path, const char* mode) {
  int flags = 0;
  bool readable = false;
  bool writable = false;
  if (!ParseMode(mode, &flags, &readable, &writable)) {
    errno = EINVAL;
    return nullptr;
  }
  const int descriptor = open(path, flags);
  if (descriptor < 0) return nullptr;

  auto* stream = static_cast<FILE*>(malloc(sizeof(FILE)));
  if (stream == nullptr) {
    (void)close(descriptor);
    errno = ENOMEM;
    return nullptr;
  }
  *stream = FILE{};
  stream->buffer = static_cast<char*>(malloc(kFileBufferBytes));
  if (stream->buffer == nullptr) {
    (void)close(descriptor);
    free(stream);
    errno = ENOMEM;
    return nullptr;
  }
  stream->descriptor = descriptor;
  stream->owns_buffer = true;
  stream->flags = (readable ? kStreamReadable : 0) |
                  (writable ? kStreamWritable : 0);
  stream->next = g_streams;
  g_streams = stream;
  return stream;
}

extern "C" int fflush(FILE* stream) {
  if (stream == nullptr) {
    int result = 0;
    for (FILE* current = g_streams; current != nullptr;
         current = current->next) {
      if (current->direction == kWriteDirection && FlushOutput(current) != 0)
        result = EOF;
    }
    return result;
  }
  if (!IsStream(stream)) {
    errno = EBADF;
    return EOF;
  }
  if (stream->direction == kWriteDirection) return FlushOutput(stream);
  if (stream->direction == kReadDirection) return DiscardInput(stream);
  return 0;
}

extern "C" int fclose(FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return EOF;
  }
  int result = fflush(stream);
  int saved_errno = errno;
  if (close(stream->descriptor) != 0) {
    result = EOF;
    saved_errno = errno;
  }
  UnlinkStream(stream);
  if (stream->owns_buffer) free(stream->buffer);
  if (!stream->static_storage) free(stream);
  if (result == EOF) errno = saved_errno;
  return result;
}

extern "C" size_t fread(void* buffer, size_t size, size_t count,
                        FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return 0;
  }
  if ((stream->flags & kStreamReadable) == 0) {
    errno = EBADF;
    stream->error = true;
    return 0;
  }
  if (size == 0 || count == 0) return 0;
  if (count > SIZE_MAX / size || buffer == nullptr) {
    errno = EINVAL;
    stream->error = true;
    return 0;
  }
  if (stream->direction == kWriteDirection && fflush(stream) != 0) return 0;
  stream->direction = kReadDirection;
  const size_t requested = size * count;
  size_t copied = 0;
  auto* destination = static_cast<uint8_t*>(buffer);
  if (stream->has_pushback) {
    destination[copied++] = stream->pushback_character;
    stream->has_pushback = false;
  }
  while (copied < requested) {
    if (stream->buffer_offset == stream->buffer_length) {
      const ssize_t received =
          read(stream->descriptor, stream->buffer, kFileBufferBytes);
      if (received < 0) {
        stream->error = true;
        break;
      }
      if (received == 0) {
        stream->eof = true;
        break;
      }
      stream->buffer_offset = 0;
      stream->buffer_length = static_cast<size_t>(received);
    }
    const size_t available = stream->buffer_length - stream->buffer_offset;
    const size_t remaining = requested - copied;
    const size_t amount = available < remaining ? available : remaining;
    memcpy(destination + copied, stream->buffer + stream->buffer_offset,
           amount);
    stream->buffer_offset += amount;
    copied += amount;
  }
  return copied / size;
}

extern "C" size_t fwrite(const void* buffer, size_t size, size_t count,
                         FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return 0;
  }
  if ((stream->flags & kStreamWritable) == 0) {
    errno = EBADF;
    stream->error = true;
    return 0;
  }
  if (size == 0 || count == 0) return 0;
  if (count > SIZE_MAX / size || buffer == nullptr) {
    errno = EINVAL;
    stream->error = true;
    return 0;
  }
  if (stream->direction == kReadDirection && DiscardInput(stream) != 0)
    return 0;
  stream->direction = kWriteDirection;
  const size_t requested = size * count;
  size_t copied = 0;
  const auto* source = static_cast<const uint8_t*>(buffer);
  if (stream->buffering == kNoBuffering) {
    while (copied < requested) {
      const ssize_t written = write(stream->descriptor, source + copied,
                                    requested - copied);
      if (written <= 0) {
        stream->error = true;
        if (written == 0) errno = EIO;
        break;
      }
      copied += static_cast<size_t>(written);
    }
    return copied / size;
  }
  while (copied < requested) {
    const size_t available = kFileBufferBytes - stream->buffer_length;
    if (available == 0 && FlushOutput(stream) != 0) break;
    const size_t space = kFileBufferBytes - stream->buffer_length;
    size_t amount =
        requested - copied < space ? requested - copied : space;
    bool flush_line = false;
    if (stream->buffering == kLineBuffering) {
      for (size_t index = 0; index < amount; ++index) {
        if (source[copied + index] == '\n') {
          amount = index + 1;
          flush_line = true;
          break;
        }
      }
    }
    memcpy(stream->buffer + stream->buffer_length, source + copied, amount);
    stream->buffer_length += amount;
    copied += amount;
    if (flush_line && FlushOutput(stream) != 0) break;
    if (stream->buffer_length == kFileBufferBytes && FlushOutput(stream) != 0)
      break;
  }
  return copied / size;
}

extern "C" int fseek(FILE* stream, long offset, int whence) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return -1;
  }
  if (fflush(stream) != 0) return -1;
  if (lseek(stream->descriptor, offset, whence) < 0) {
    stream->error = true;
    return -1;
  }
  stream->eof = false;
  stream->has_pushback = false;
  stream->direction = kNoDirection;
  return 0;
}

extern "C" long ftell(FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return -1;
  }
  const off_t current = lseek(stream->descriptor, 0, SEEK_CUR);
  if (current < 0) {
    stream->error = true;
    return -1;
  }
  if (stream->direction == kReadDirection) {
    const size_t unread = stream->buffer_length - stream->buffer_offset;
    const off_t pending = static_cast<off_t>(unread) +
                          (stream->has_pushback ? 1 : 0);
    if (current < pending) {
      errno = EIO;
      stream->error = true;
      return -1;
    }
    return current - pending;
  }
  if (stream->direction == kWriteDirection) {
    const size_t buffered = stream->buffer_length;
    if (current > LONG_MAX - static_cast<off_t>(buffered)) {
      errno = EOVERFLOW;
      return -1;
    }
    return current + static_cast<off_t>(buffered);
  }
  return current;
}

extern "C" int fgetpos(FILE* stream, fpos_t* position) {
  if (position == nullptr) {
    errno = EINVAL;
    return -1;
  }
  const long current = ftell(stream);
  if (current < 0) return -1;
  *position = current;
  return 0;
}

extern "C" int fsetpos(FILE* stream, const fpos_t* position) {
  if (position == nullptr) {
    errno = EINVAL;
    return -1;
  }
  return fseek(stream, *position, SEEK_SET);
}

extern "C" void rewind(FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return;
  }
  (void)fseek(stream, 0, SEEK_SET);
  stream->error = false;
}

extern "C" int feof(FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return 0;
  }
  return stream->eof ? 1 : 0;
}

extern "C" int ferror(FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return 0;
  }
  return stream->error ? 1 : 0;
}

extern "C" void clearerr(FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return;
  }
  stream->eof = false;
  stream->error = false;
}

extern "C" int vfprintf(FILE* stream, const char* format,
                         va_list arguments) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return -1;
  }
  va_list measure_arguments;
  va_copy(measure_arguments, arguments);
  const int length = vsnprintf(nullptr, 0, format, measure_arguments);
  va_end(measure_arguments);
  if (length < 0) {
    stream->error = true;
    return -1;
  }
  if (length == 0) return 0;
  auto* text = static_cast<char*>(malloc(static_cast<size_t>(length) + 1));
  if (text == nullptr) {
    errno = ENOMEM;
    stream->error = true;
    return -1;
  }
  va_list format_arguments;
  va_copy(format_arguments, arguments);
  const int formatted_length =
      vsnprintf(text, static_cast<size_t>(length) + 1, format,
                format_arguments);
  va_end(format_arguments);
  if (formatted_length != length) {
    free(text);
    stream->error = true;
    return -1;
  }
  const size_t written = fwrite(text, 1, static_cast<size_t>(length), stream);
  free(text);
  return written == static_cast<size_t>(length) ? length : -1;
}

extern "C" int fprintf(FILE* stream, const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int result = vfprintf(stream, format, arguments);
  va_end(arguments);
  return result;
}

extern "C" {
FILE* stdin = nullptr;
FILE* stdout = nullptr;
FILE* stderr = nullptr;
}

namespace ooos::userspace {

void InitializeStandardStreams() {
  if (g_standard_streams_initialized) return;
  g_stdin_stream = FILE{};
  g_stdin_stream.descriptor = 0;
  g_stdin_stream.flags = kStreamReadable;
  g_stdin_stream.buffer = g_stdin_buffer;
  g_stdin_stream.static_storage = true;
  g_stdin_stream.next = &g_stdout_stream;

  g_stdout_stream = FILE{};
  g_stdout_stream.descriptor = 1;
  g_stdout_stream.flags = kStreamWritable;
  g_stdout_stream.buffer = g_stdout_buffer;
  g_stdout_stream.static_storage = true;
  g_stdout_stream.buffering = kLineBuffering;
  g_stdout_stream.next = &g_stderr_stream;

  g_stderr_stream = FILE{};
  g_stderr_stream.descriptor = 2;
  g_stderr_stream.flags = kStreamWritable;
  g_stderr_stream.buffer = g_stderr_buffer;
  g_stderr_stream.static_storage = true;
  g_stderr_stream.buffering = kNoBuffering;
  g_stderr_stream.next = nullptr;

  g_streams = &g_stdin_stream;
  stdin = &g_stdin_stream;
  stdout = &g_stdout_stream;
  stderr = &g_stderr_stream;
  g_standard_streams_initialized = true;
}

}  // namespace ooos::userspace

extern "C" int vprintf(const char* format, va_list arguments) {
  return vfprintf(stdout, format, arguments);
}

extern "C" int printf(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int result = vprintf(format, arguments);
  va_end(arguments);
  return result;
}

extern "C" int fputc(int character, FILE* stream) {
  const unsigned char byte = static_cast<unsigned char>(character);
  return fwrite(&byte, 1, 1, stream) == 1 ? byte : EOF;
}

extern "C" int putchar(int character) { return fputc(character, stdout); }

extern "C" int fgetc(FILE* stream) {
  unsigned char character = 0;
  return fread(&character, 1, 1, stream) == 1 ? character : EOF;
}

extern "C" int getc(FILE* stream) { return fgetc(stream); }

extern "C" int getchar(void) { return fgetc(stdin); }

extern "C" int ungetc(int character, FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return EOF;
  }
  if (character == EOF) return EOF;
  if ((stream->flags & kStreamReadable) == 0) {
    errno = EBADF;
    stream->error = true;
    return EOF;
  }
  if (stream->has_pushback) return EOF;
  if (stream->direction == kWriteDirection && fflush(stream) != 0) return EOF;
  stream->pushback_character = static_cast<unsigned char>(character);
  stream->has_pushback = true;
  stream->direction = kReadDirection;
  stream->eof = false;
  return stream->pushback_character;
}

extern "C" char* fgets(char* buffer, int size, FILE* stream) {
  if (!IsStream(stream)) {
    errno = EBADF;
    return nullptr;
  }
  if ((stream->flags & kStreamReadable) == 0) {
    errno = EBADF;
    stream->error = true;
    return nullptr;
  }
  if (buffer == nullptr || size <= 0) {
    errno = EINVAL;
    return nullptr;
  }
  if (size == 1) {
    buffer[0] = '\0';
    return buffer;
  }
  int length = 0;
  while (length + 1 < size) {
    const int character = fgetc(stream);
    if (character == EOF) {
      if (length == 0) return nullptr;
      break;
    }
    buffer[length++] = static_cast<char>(character);
    if (character == '\n') break;
  }
  buffer[length] = '\0';
  return buffer;
}

extern "C" int fputs(const char* text, FILE* stream) {
  if (text == nullptr) {
    errno = EINVAL;
    return EOF;
  }
  size_t length = 0;
  while (text[length] != '\0') ++length;
  if (fwrite(text, 1, length, stream) != length) return EOF;
  return 0;
}

extern "C" int puts(const char* text) {
  if (fputs(text, stdout) == EOF || fputc('\n', stdout) == EOF) return EOF;
  return 0;
}
