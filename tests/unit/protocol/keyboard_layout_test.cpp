#include "ooos/keyboard_layout.h"

#include <cassert>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>

namespace {

constexpr uint8_t kLayout[] =
    "OOOS-KBD 1\n"
    "name test\n"
    "key 30 97 65 1\n"
    "key 2 49 33 0\n";

void TestLayoutDecodeAndModifiers() {
  ooos::module::KeyboardLayout layout{};
  assert(ooos::module::DecodeKeyboardLayout(kLayout, sizeof(kLayout) - 1,
                                             &layout));
  assert(layout.name[0] == 't');
  ooos::module::Set1KeyboardState state{};
  ooos::module::KeyboardKeyEvent event{};
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x1E, &event));
  assert(event.pressed && event.codepoint == 'a');
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0xAA, &event));
  assert(!event.pressed && event.codepoint == 0);
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x2A, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x1E, &event));
  assert(event.codepoint == 'A');
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0xAA, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x3A, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x1E, &event));
  assert(event.codepoint == 'A');
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x9E, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0xBA, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x3A, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x1E, &event));
  assert(event.codepoint == 'a');
}

void TestLayoutRejectsMalformedAndDuplicateEntries() {
  ooos::module::KeyboardLayout layout{};
  constexpr uint8_t duplicate[] =
      "OOOS-KBD 1\nname x\nkey 30 97 65 1\nkey 30 98 66 1\n";
  constexpr uint8_t invalid_number[] =
      "OOOS-KBD 1\nname x\nkey 30 97 65 9\n";
  constexpr uint8_t surrogate[] =
      "OOOS-KBD 1\nname x\nkey 30 55296 65 1\n";
  assert(!ooos::module::DecodeKeyboardLayout(duplicate,
                                               sizeof(duplicate) - 1, &layout));
  assert(!ooos::module::DecodeKeyboardLayout(invalid_number,
                                               sizeof(invalid_number) - 1,
                                               &layout));
  assert(!ooos::module::DecodeKeyboardLayout(surrogate, sizeof(surrogate) - 1,
                                               &layout));
  assert(!ooos::module::DecodeKeyboardLayout(kLayout,
                                               sizeof(kLayout) - 1, nullptr));
}

void TestSet1ExtendedPrefixAndRelease() {
  ooos::module::KeyboardLayout layout{};
  assert(ooos::module::DecodeKeyboardLayout(kLayout, sizeof(kLayout) - 1,
                                             &layout));
  ooos::module::Set1KeyboardState state{};
  ooos::module::KeyboardKeyEvent event{};
  assert(!ooos::module::DecodeSet1KeyboardByte(&state, layout, 0xE0, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x48, &event));
  assert(event.extended && event.pressed && event.codepoint == 0);
  assert(!ooos::module::DecodeSet1KeyboardByte(&state, layout, 0xE0, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0xC8, &event));
  assert(event.extended && !event.pressed);
  constexpr uint8_t kPauseSequence[] = {0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5};
  for (uint8_t byte : kPauseSequence)
    assert(!ooos::module::DecodeSet1KeyboardByte(&state, layout, byte, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x1E, &event));
  assert(event.codepoint == 'a');
}

void TestCapsLockTypematicDoesNotRetoggle() {
  ooos::module::KeyboardLayout layout{};
  assert(ooos::module::DecodeKeyboardLayout(kLayout, sizeof(kLayout) - 1,
                                             &layout));
  ooos::module::Set1KeyboardState state{};
  ooos::module::KeyboardKeyEvent event{};
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x3A, &event));
  assert(state.caps_lock);
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x3A, &event));
  assert(state.caps_lock);
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0xBA, &event));
  assert(!state.caps_lock_down && state.caps_lock);
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x3A, &event));
  assert(!state.caps_lock);
}

void TestEmbeddedQwertyLayoutFile() {
  std::ifstream input("../boot/etc/input/layouts/us-qwerty.kbd",
                      std::ios::binary);
  assert(input.good());
  const std::string bytes((std::istreambuf_iterator<char>(input)),
                          std::istreambuf_iterator<char>());
  ooos::module::KeyboardLayout layout{};
  assert(ooos::module::DecodeKeyboardLayout(
      reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), &layout));
  assert(layout.name[0] == 'u');
  ooos::module::Set1KeyboardState state{};
  ooos::module::KeyboardKeyEvent event{};
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x1E, &event));
  assert(event.codepoint == 'a');
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x3A, &event));
  assert(ooos::module::DecodeSet1KeyboardByte(&state, layout, 0x1E, &event));
  assert(event.codepoint == 'A');
}

}  // namespace

int main() {
  TestLayoutDecodeAndModifiers();
  TestLayoutRejectsMalformedAndDuplicateEntries();
  TestSet1ExtendedPrefixAndRelease();
  TestCapsLockTypematicDoesNotRetoggle();
  TestEmbeddedQwertyLayoutFile();
}
