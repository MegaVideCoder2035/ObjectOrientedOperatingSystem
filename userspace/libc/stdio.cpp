#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "errno.h"
#include "stdio.h"
#include "unistd.h"

namespace {

enum class Length : uint8_t { kDefault, kChar, kShort, kLong, kLongLong, kSize,
                              kPtrdiff, kIntmax };

struct Writer {
  char* buffer;
  size_t capacity;
  uint64_t count;
  bool overflow;

  void Put(char value) {
    if (count == UINT64_MAX) {
      overflow = true;
      return;
    }
    if (capacity != 0 && count < capacity - 1)
      buffer[static_cast<size_t>(count)] = value;
    ++count;
  }

  void Repeat(char value, uint64_t amount) {
    if (amount > UINT64_MAX - count) {
      overflow = true;
      return;
    }
    if (capacity != 0 && count < capacity - 1) {
      const uint64_t writable =
          amount < capacity - 1 - static_cast<size_t>(count)
              ? amount
              : capacity - 1 - static_cast<size_t>(count);
      for (uint64_t index = 0; index < writable; ++index)
        buffer[static_cast<size_t>(count + index)] = value;
    }
    count += amount;
  }

  void Write(const char* text, uint64_t length) {
    if (text == nullptr || length > UINT64_MAX - count) {
      overflow = true;
      return;
    }
    if (capacity != 0 && count < capacity - 1) {
      const uint64_t writable =
          length < capacity - 1 - static_cast<size_t>(count)
              ? length
              : capacity - 1 - static_cast<size_t>(count);
      for (uint64_t index = 0; index < writable; ++index)
        buffer[static_cast<size_t>(count + index)] = text[index];
    }
    count += length;
  }

  void Finish() {
    if (capacity != 0) {
      const size_t terminator = count < capacity ? static_cast<size_t>(count)
                                                 : capacity - 1;
      buffer[terminator] = '\0';
    }
  }
};

bool ParseNumber(const char** format, int* output) {
  int value = 0;
  while (**format >= '0' && **format <= '9') {
    const int digit = **format - '0';
    if (value > (INT_MAX - digit) / 10) return false;
    value = value * 10 + digit;
    ++*format;
  }
  *output = value;
  return true;
}

uintmax_t UnsignedArgument(va_list arguments, Length length) {
  switch (length) {
    case Length::kChar:
      return static_cast<unsigned char>(va_arg(arguments, int));
    case Length::kShort:
      return static_cast<unsigned short>(va_arg(arguments, int));
    case Length::kLong: return va_arg(arguments, unsigned long);
    case Length::kLongLong: return va_arg(arguments, unsigned long long);
    case Length::kSize: return va_arg(arguments, size_t);
    case Length::kPtrdiff: return va_arg(arguments, uintptr_t);
    case Length::kIntmax: return va_arg(arguments, uintmax_t);
    case Length::kDefault: return va_arg(arguments, unsigned int);
  }
  return 0;
}

intmax_t SignedArgument(va_list arguments, Length length) {
  switch (length) {
    case Length::kChar: return static_cast<signed char>(va_arg(arguments, int));
    case Length::kShort: return static_cast<short>(va_arg(arguments, int));
    case Length::kLong: return va_arg(arguments, long);
    case Length::kLongLong: return va_arg(arguments, long long);
    case Length::kSize: return va_arg(arguments, ssize_t);
    case Length::kPtrdiff: return va_arg(arguments, ptrdiff_t);
    case Length::kIntmax: return va_arg(arguments, intmax_t);
    case Length::kDefault: return va_arg(arguments, int);
  }
  return 0;
}

uint32_t ConvertDigits(uintmax_t value, uint32_t base, bool uppercase,
                       char* output) {
  char reversed[sizeof(uintmax_t) * 8];
  uint32_t length = 0;
  do {
    const uint32_t digit = static_cast<uint32_t>(value % base);
    reversed[length++] = static_cast<char>(
        digit < 10 ? '0' + digit : (uppercase ? 'A' : 'a') + digit - 10);
    value /= base;
  } while (value != 0);
  for (uint32_t index = 0; index < length; ++index)
    output[index] = reversed[length - index - 1];
  return length;
}

void WriteNumber(Writer* writer, uintmax_t value, bool negative,
                 uint32_t base, bool uppercase, bool alternate,
                 bool plus, bool space, bool left, bool zero, int width,
                 int precision, bool pointer) {
  char digits[sizeof(uintmax_t) * 8];
  uint32_t digits_length = 0;
  if (!(precision == 0 && value == 0))
    digits_length = ConvertDigits(value, base, uppercase, digits);
  uint64_t precision_zeroes = 0;
  if (precision > static_cast<int>(digits_length))
    precision_zeroes = static_cast<uint64_t>(precision) - digits_length;

  char prefix[3];
  uint32_t prefix_length = 0;
  if (negative) prefix[prefix_length++] = '-';
  else if (plus) prefix[prefix_length++] = '+';
  else if (space) prefix[prefix_length++] = ' ';
  if (pointer || (alternate && base == 16 && value != 0)) {
    prefix[prefix_length++] = '0';
    prefix[prefix_length++] = uppercase ? 'X' : 'x';
  } else if (alternate && base == 8 &&
             (digits_length == 0 ||
              (digits[0] != '0' && precision_zeroes == 0))) {
    prefix[prefix_length++] = '0';
  }

  uint64_t total = prefix_length + precision_zeroes + digits_length;
  uint64_t width_padding = width > 0 && static_cast<uint64_t>(width) > total
                               ? static_cast<uint64_t>(width) - total
                               : 0;
  if (!left && (!zero || precision >= 0)) writer->Repeat(' ', width_padding);
  writer->Write(prefix, prefix_length);
  if (!left && zero && precision < 0) writer->Repeat('0', width_padding);
  writer->Repeat('0', precision_zeroes);
  writer->Write(digits, digits_length);
  if (left) writer->Repeat(' ', width_padding);
}

bool Format(Writer* writer, const char* format, va_list arguments) {
  while (*format != '\0') {
    if (*format != '%') {
      writer->Put(*format++);
      continue;
    }
    ++format;
    bool left = false;
    bool plus = false;
    bool space = false;
    bool alternate = false;
    bool zero = false;
    bool flags = true;
    while (flags) {
      switch (*format) {
        case '-': left = true; ++format; break;
        case '+': plus = true; ++format; break;
        case ' ': space = true; ++format; break;
        case '#': alternate = true; ++format; break;
        case '0': zero = true; ++format; break;
        default: flags = false; break;
      }
    }

    int width = 0;
    if (*format == '*') {
      width = va_arg(arguments, int);
      ++format;
      if (width < 0) {
        left = true;
        if (width == INT_MIN) return false;
        width = -width;
      }
    } else if (!ParseNumber(&format, &width)) {
      return false;
    }

    int precision = -1;
    if (*format == '.') {
      ++format;
      precision = 0;
      if (*format == '*') {
        precision = va_arg(arguments, int);
        ++format;
        if (precision < 0) precision = -1;
      } else if (!ParseNumber(&format, &precision)) {
        return false;
      }
    }

    Length length = Length::kDefault;
    if (*format == 'h') {
      ++format;
      length = *format == 'h' ? (++format, Length::kChar) : Length::kShort;
    } else if (*format == 'l') {
      ++format;
      length = *format == 'l' ? (++format, Length::kLongLong) : Length::kLong;
    } else if (*format == 'z') {
      ++format;
      length = Length::kSize;
    } else if (*format == 't') {
      ++format;
      length = Length::kPtrdiff;
    } else if (*format == 'j') {
      ++format;
      length = Length::kIntmax;
    }

    const char conversion = *format++;
    if (conversion == '\0') return false;
    if (conversion == '%') {
      writer->Put('%');
      continue;
    }
    if (conversion == 'c') {
      const char value = static_cast<char>(va_arg(arguments, int));
      const uint64_t padding = width > 1 ? static_cast<uint64_t>(width - 1) : 0;
      if (!left) writer->Repeat(' ', padding);
      writer->Put(value);
      if (left) writer->Repeat(' ', padding);
      continue;
    }
    if (conversion == 's') {
      const char* value = va_arg(arguments, const char*);
      if (value == nullptr) value = "(null)";
      uint64_t string_length = 0;
      while (value[string_length] != '\0' &&
             (precision < 0 || string_length <
                                  static_cast<uint64_t>(precision))) {
        ++string_length;
      }
      const uint64_t padding = width > 0 &&
                                       static_cast<uint64_t>(width) > string_length
                                   ? static_cast<uint64_t>(width) - string_length
                                   : 0;
      if (!left) writer->Repeat(' ', padding);
      writer->Write(value, string_length);
      if (left) writer->Repeat(' ', padding);
      continue;
    }

    if (conversion == 'd' || conversion == 'i') {
      const intmax_t signed_value = SignedArgument(arguments, length);
      const bool negative = signed_value < 0;
      const uintmax_t magnitude = negative
          ? uintmax_t{0} - static_cast<uintmax_t>(signed_value)
          : static_cast<uintmax_t>(signed_value);
      WriteNumber(writer, magnitude, negative, 10, false, false, plus, space,
                  left, zero, width, precision, false);
      continue;
    }
    if (conversion == 'u' || conversion == 'o' || conversion == 'x' ||
        conversion == 'X') {
      const uint32_t base = conversion == 'o' ? 8 :
                            (conversion == 'x' || conversion == 'X') ? 16 : 10;
      WriteNumber(writer, UnsignedArgument(arguments, length), false, base,
                  conversion == 'X', alternate, false, false, left, zero,
                  width, precision, false);
      continue;
    }
    if (conversion == 'p') {
      const uintptr_t pointer =
          reinterpret_cast<uintptr_t>(va_arg(arguments, void*));
      WriteNumber(writer, pointer, false, 16, false, true, false, false, left,
                  zero, width, precision, true);
      continue;
    }
    return false;
  }
  return true;
}

int FormatToBuffer(char* buffer, size_t size, const char* format,
                   va_list arguments) {
  if (format == nullptr || (size != 0 && buffer == nullptr)) {
    errno = EINVAL;
    return -1;
  }
  Writer writer{buffer, size, 0, false};
  const bool valid = Format(&writer, format, arguments);
  writer.Finish();
  if (!valid) {
    errno = EINVAL;
    return -1;
  }
  if (writer.overflow || writer.count > INT_MAX) {
    errno = EOVERFLOW;
    return -1;
  }
  return static_cast<int>(writer.count);
}

}  // namespace

extern "C" int vsnprintf(char* buffer, size_t size, const char* format,
                          va_list arguments) {
  va_list copy;
  va_copy(copy, arguments);
  const int result = FormatToBuffer(buffer, size, format, copy);
  va_end(copy);
  return result;
}

extern "C" int snprintf(char* buffer, size_t size, const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  const int result = FormatToBuffer(buffer, size, format, arguments);
  va_end(arguments);
  return result;
}
