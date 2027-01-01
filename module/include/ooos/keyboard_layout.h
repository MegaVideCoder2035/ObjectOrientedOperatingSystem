#ifndef OOOS_MODULE_KEYBOARD_LAYOUT_H_
#define OOOS_MODULE_KEYBOARD_LAYOUT_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint32_t kKeyboardLayoutScancodeCount = 128;
constexpr uint32_t kKeyboardLayoutMaximumBytes = 4096;

struct KeyboardKeyMapping {
  uint32_t normal;
  uint32_t shifted;
  bool letter;
};

struct KeyboardLayout {
  char name[32];
  KeyboardKeyMapping keys[kKeyboardLayoutScancodeCount];
};

struct KeyboardKeyEvent {
  uint8_t scancode;
  bool extended;
  bool pressed;
  uint32_t codepoint;
};

struct Set1KeyboardState {
  bool extended_prefix;
  uint8_t pause_bytes_remaining;
  bool shift_left;
  bool shift_right;
  bool caps_lock;
  bool caps_lock_down;
};

// Layout text format: "OOOS-KBD 1", "name <ascii-name>", then one line per
// key: "key <set-1-scancode> <normal-codepoint> <shifted-codepoint> <letter>".
// Numbers are decimal; letter is 0 or 1. Lines use LF and are at most 64 bytes.
bool DecodeKeyboardLayout(const uint8_t* bytes, uint32_t length,
                          KeyboardLayout* layout);

// Consumes one byte from a PS/2 Set 1 stream. Prefix and modifier state are
// tracked here; unsupported extended keys still produce a physical event.
bool DecodeSet1KeyboardByte(Set1KeyboardState* state,
                            const KeyboardLayout& layout, uint8_t byte,
                            KeyboardKeyEvent* event);

}  // namespace ooos::module

#endif  // OOOS_MODULE_KEYBOARD_LAYOUT_H_
