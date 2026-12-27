#include "core/runtime.h"

#include <stddef.h>
#include <stdint.h>

extern "C" {

void* memcpy(void* destination, const void* source, size_t count) {
  uint8_t* output = static_cast<uint8_t*>(destination);
  const uint8_t* input = static_cast<const uint8_t*>(source);
  for (size_t index = 0; index < count; ++index) {
    output[index] = input[index];
  }
  return destination;
}

void* memmove(void* destination, const void* source, size_t count) {
  uint8_t* output = static_cast<uint8_t*>(destination);
  const uint8_t* input = static_cast<const uint8_t*>(source);
  if (output == input || count == 0) return destination;
  if (reinterpret_cast<uintptr_t>(output) <
      reinterpret_cast<uintptr_t>(input)) {
    for (size_t index = 0; index < count; ++index) {
      output[index] = input[index];
    }
  } else {
    for (size_t index = count; index > 0; --index) {
      output[index - 1] = input[index - 1];
    }
  }
  return destination;
}

void* memset(void* destination, int value, size_t count) {
  uint8_t* output = static_cast<uint8_t*>(destination);
  const uint8_t byte = static_cast<uint8_t>(value);
  for (size_t index = 0; index < count; ++index) {
    output[index] = byte;
  }
  return destination;
}

int memcmp(const void* left, const void* right, size_t count) {
  const uint8_t* first = static_cast<const uint8_t*>(left);
  const uint8_t* second = static_cast<const uint8_t*>(right);
  for (size_t index = 0; index < count; ++index) {
    if (first[index] != second[index]) {
      return static_cast<int>(first[index]) - static_cast<int>(second[index]);
    }
  }
  return 0;
}

void* memchr(const void* memory, int value, size_t count) {
  const uint8_t* bytes = static_cast<const uint8_t*>(memory);
  const uint8_t byte = static_cast<uint8_t>(value);
  for (size_t index = 0; index < count; ++index) {
    if (bytes[index] == byte) {
      return const_cast<uint8_t*>(bytes + index);
    }
  }
  return nullptr;
}

size_t strlen(const char* string) {
  size_t length = 0;
  while (string[length] != '\0') ++length;
  return length;
}

size_t strnlen(const char* string, size_t maximum) {
  size_t length = 0;
  while (length < maximum && string[length] != '\0') ++length;
  return length;
}

int strcmp(const char* left, const char* right) {
  size_t index = 0;
  while (left[index] != '\0' && left[index] == right[index]) ++index;
  return static_cast<int>(static_cast<unsigned char>(left[index])) -
         static_cast<int>(static_cast<unsigned char>(right[index]));
}

int strncmp(const char* left, const char* right, size_t count) {
  for (size_t index = 0; index < count; ++index) {
    const unsigned char first = static_cast<unsigned char>(left[index]);
    const unsigned char second = static_cast<unsigned char>(right[index]);
    if (first != second || first == '\0') {
      return static_cast<int>(first) - static_cast<int>(second);
    }
  }
  return 0;
}

char* strcpy(char* destination, const char* source) {
  size_t index = 0;
  do {
    destination[index] = source[index];
  } while (source[index++] != '\0');
  return destination;
}

char* strncpy(char* destination, const char* source, size_t count) {
  size_t index = 0;
  for (; index < count && source[index] != '\0'; ++index) {
    destination[index] = source[index];
  }
  for (; index < count; ++index) {
    destination[index] = '\0';
  }
  return destination;
}

char* strcat(char* destination, const char* source) {
  char* end = destination + strlen(destination);
  strcpy(end, source);
  return destination;
}

char* strncat(char* destination, const char* source, size_t count) {
  char* end = destination + strlen(destination);
  size_t index = 0;
  while (index < count && source[index] != '\0') {
    end[index] = source[index];
    ++index;
  }
  end[index] = '\0';
  return destination;
}

char* strchr(const char* string, int character) {
  const char byte = static_cast<char>(character);
  size_t index = 0;
  do {
    if (string[index] == byte) {
      return const_cast<char*>(string + index);
    }
  } while (string[index++] != '\0');
  return nullptr;
}

char* strrchr(const char* string, int character) {
  const char byte = static_cast<char>(character);
  const char* result = nullptr;
  size_t index = 0;
  do {
    if (string[index] == byte) result = string + index;
  } while (string[index++] != '\0');
  return const_cast<char*>(result);
}

char* strstr(const char* haystack, const char* needle) {
  const size_t needle_length = strlen(needle);
  if (needle_length == 0) return const_cast<char*>(haystack);
  const size_t haystack_length = strlen(haystack);
  if (needle_length > haystack_length) return nullptr;
  for (size_t start = 0; start + needle_length <= haystack_length; ++start) {
    if (memcmp(haystack + start, needle, needle_length) == 0) {
      return const_cast<char*>(haystack + start);
    }
  }
  return nullptr;
}

size_t strspn(const char* string, const char* accept) {
  size_t length = 0;
  while (string[length] != '\0') {
    bool found = false;
    for (size_t index = 0; accept[index] != '\0'; ++index) {
      if (static_cast<unsigned char>(string[length]) ==
          static_cast<unsigned char>(accept[index])) {
        found = true;
        break;
      }
    }
    if (!found) break;
    ++length;
  }
  return length;
}

size_t strcspn(const char* string, const char* reject) {
  size_t length = 0;
  while (string[length] != '\0') {
    for (size_t index = 0; reject[index] != '\0'; ++index) {
      if (static_cast<unsigned char>(string[length]) ==
          static_cast<unsigned char>(reject[index])) {
        return length;
      }
    }
    ++length;
  }
  return length;
}

char* strpbrk(const char* string, const char* accept) {
  for (size_t string_index = 0; string[string_index] != '\0'; ++string_index) {
    for (size_t accept_index = 0; accept[accept_index] != '\0';
         ++accept_index) {
      if (static_cast<unsigned char>(string[string_index]) ==
          static_cast<unsigned char>(accept[accept_index])) {
        return const_cast<char*>(string + string_index);
      }
    }
  }
  return nullptr;
}

}  // extern "C"
