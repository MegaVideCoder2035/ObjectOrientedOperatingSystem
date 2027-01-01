#include "ooos/keyboard_layout.h"

namespace ooos::module {
namespace {

bool ReadNumber(const uint8_t* bytes, uint32_t length, uint32_t* cursor,
                uint32_t maximum, uint32_t* value) {
  if (*cursor >= length) return false;
  uint32_t result = 0;
  uint32_t digits = 0;
  while (*cursor < length && bytes[*cursor] >= '0' && bytes[*cursor] <= '9') {
    const uint32_t digit = bytes[(*cursor)++] - '0';
    if (digit > maximum || result > (maximum - digit) / 10) return false;
    result = result * 10 + digit;
    ++digits;
  }
  if (digits == 0 || (*cursor < length && bytes[*cursor] != ' ' &&
                      bytes[*cursor] != '\n'))
    return false;
  *value = result;
  return true;
}

bool Consume(const uint8_t* bytes, uint32_t length, uint32_t* cursor,
             const char* expected) {
  while (*expected != '\0') {
    if (*cursor >= length || bytes[(*cursor)++] !=
                                 static_cast<uint8_t>(*expected++))
      return false;
  }
  return *cursor < length && bytes[(*cursor)++] == ' ';
}

bool ReadName(const uint8_t* bytes, uint32_t length, uint32_t* cursor,
              char* output, uint32_t capacity) {
  uint32_t count = 0;
  while (*cursor < length && bytes[*cursor] != '\n') {
    const uint8_t value = bytes[(*cursor)++];
    if (count + 1 >= capacity ||
        !((value >= 'a' && value <= 'z') ||
          (value >= 'A' && value <= 'Z') ||
          (value >= '0' && value <= '9') || value == '-' || value == '_'))
      return false;
    output[count++] = static_cast<char>(value);
  }
  if (count == 0 || *cursor >= length || bytes[(*cursor)++] != '\n')
    return false;
  output[count] = '\0';
  return true;
}

}  // namespace

bool DecodeKeyboardLayout(const uint8_t* bytes, uint32_t length,
                          KeyboardLayout* layout) {
  if (bytes == nullptr || layout == nullptr || length == 0 ||
      length > kKeyboardLayoutMaximumBytes)
    return false;
  KeyboardLayout decoded{};
  uint32_t cursor = 0;
  constexpr char kHeader[] = "OOOS-KBD 1\n";
  for (uint32_t index = 0; index < sizeof(kHeader) - 1; ++index) {
    if (cursor >= length || bytes[cursor++] != kHeader[index]) return false;
  }
  if (!Consume(bytes, length, &cursor, "name") ||
      !ReadName(bytes, length, &cursor, decoded.name, sizeof(decoded.name)))
    return false;

  bool seen[kKeyboardLayoutScancodeCount]{};
  while (cursor < length) {
    if (!Consume(bytes, length, &cursor, "key")) return false;
    uint32_t scancode = 0;
    uint32_t normal = 0;
    uint32_t shifted = 0;
    uint32_t letter = 0;
    if (!ReadNumber(bytes, length, &cursor, 127, &scancode) ||
        cursor >= length || bytes[cursor++] != ' ' ||
        !ReadNumber(bytes, length, &cursor, 0x10FFFF, &normal) ||
        cursor >= length || bytes[cursor++] != ' ' ||
        !ReadNumber(bytes, length, &cursor, 0x10FFFF, &shifted) ||
        cursor >= length || bytes[cursor++] != ' ' ||
        !ReadNumber(bytes, length, &cursor, 1, &letter) ||
        cursor >= length || bytes[cursor++] != '\n' || seen[scancode] ||
        (normal >= 0xD800 && normal <= 0xDFFF) ||
        (shifted >= 0xD800 && shifted <= 0xDFFF))
      return false;
    seen[scancode] = true;
    decoded.keys[scancode] = KeyboardKeyMapping{
        normal, shifted, letter != 0};
  }
  *layout = decoded;
  return true;
}

bool DecodeSet1KeyboardByte(Set1KeyboardState* state,
                            const KeyboardLayout& layout, uint8_t byte,
                            KeyboardKeyEvent* event) {
  if (state == nullptr || event == nullptr) return false;
  if (state->pause_bytes_remaining != 0) {
    --state->pause_bytes_remaining;
    return false;
  }
  if (byte == 0xE1) {
    state->extended_prefix = false;
    state->pause_bytes_remaining = 5;
    return false;
  }
  if (byte == 0xE0) {
    state->extended_prefix = true;
    return false;
  }
  const bool extended = state->extended_prefix;
  state->extended_prefix = false;
  const bool pressed = (byte & 0x80) == 0;
  const uint8_t scancode = byte & 0x7F;
  if (!extended && (scancode == 0x2A || scancode == 0x36)) {
    if (scancode == 0x2A) state->shift_left = pressed;
    else state->shift_right = pressed;
  } else if (!extended && scancode == 0x3A) {
    if (pressed && !state->caps_lock_down) state->caps_lock = !state->caps_lock;
    state->caps_lock_down = pressed;
  }
  const bool shift = state->shift_left || state->shift_right;
  const KeyboardKeyMapping mapping = extended
      ? KeyboardKeyMapping{0, 0, false}
      : layout.keys[scancode];
  bool use_shift = shift;
  if (mapping.letter) use_shift = shift != state->caps_lock;
  const uint32_t codepoint = pressed
      ? (use_shift ? mapping.shifted : mapping.normal)
      : 0;
  *event = KeyboardKeyEvent{scancode, extended, pressed, codepoint};
  return true;
}

}  // namespace ooos::module
