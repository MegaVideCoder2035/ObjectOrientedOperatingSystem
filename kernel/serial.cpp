#include "ooos/serial.h"

#include <stdint.h>

namespace ooos {
namespace {

constexpr uint16_t kCom1 = 0x3F8;
bool g_serial_initialized = false;

inline void WritePort(uint16_t port, uint8_t value) {
  __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

}  // namespace

// Early COM1 diagnostics. This is the minimal boot/panic logging path; a later
// structured logging interface can layer on top of it once services exist.
void InitializeSerial() {
  WritePort(kCom1 + 1, 0x00);  // Disable interrupts.
  WritePort(kCom1 + 3, 0x80);  // Enable divisor-latch access.
  WritePort(kCom1, 0x03);      // 38400 baud, low divisor byte.
  WritePort(kCom1 + 1, 0x00);  // 38400 baud, high divisor byte.
  WritePort(kCom1 + 3, 0x03);  // 8 data bits, no parity, one stop bit.
  WritePort(kCom1 + 2, 0xC7);  // Enable and clear FIFOs.
  WritePort(kCom1 + 4, 0x0B);  // IRQs enabled, RTS and DTR set.
  g_serial_initialized = true;
}

void WriteSerial(const char* message) {
  if (!g_serial_initialized || message == nullptr) {
    return;
  }
  for (uint32_t index = 0; message[index] != '\0'; ++index) {
    WritePort(kCom1, static_cast<uint8_t>(message[index]));
  }
}

void WriteSerialLine(const char* message) {
  WriteSerial(message);
  if (g_serial_initialized) {
    WriteSerial("\r\n");
  }
}

}  // namespace ooos
