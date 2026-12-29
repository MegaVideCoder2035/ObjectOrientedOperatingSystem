#include "ooos/timer.h"

#include <stdint.h>

#include "ooos/serial.h"

namespace ooos {
namespace {

constexpr uint16_t kPicMasterCommand = 0x20;
constexpr uint16_t kPicMasterData = 0x21;
constexpr uint16_t kPicSlaveCommand = 0xA0;
constexpr uint16_t kPicSlaveData = 0xA1;
constexpr uint16_t kPitCommand = 0x43;
constexpr uint16_t kPitChannel0 = 0x40;
constexpr uint8_t kPicMasterOffset = 0x20;
constexpr uint8_t kPicSlaveOffset = 0x28;

volatile uint64_t g_timer_ticks = 0;

inline void WritePort(uint16_t port, uint8_t value) {
  __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

void WaitForIo() { WritePort(0x80, 0); }

void RemapPic() {
  const uint8_t master_mask = 0xFC;  // Unmask timer IRQ0 and keyboard IRQ1.
  const uint8_t slave_mask = 0xFF;
  WritePort(kPicMasterCommand, 0x11);
  WaitForIo();
  WritePort(kPicSlaveCommand, 0x11);
  WaitForIo();
  WritePort(kPicMasterData, kPicMasterOffset);
  WaitForIo();
  WritePort(kPicSlaveData, kPicSlaveOffset);
  WaitForIo();
  WritePort(kPicMasterData, 0x04);
  WaitForIo();
  WritePort(kPicSlaveData, 0x02);
  WaitForIo();
  WritePort(kPicMasterData, 0x01);
  WaitForIo();
  WritePort(kPicSlaveData, 0x01);
  WritePort(kPicMasterData, master_mask);
  WritePort(kPicSlaveData, slave_mask);
}

void ProgramPit() {
  constexpr uint32_t kPitInputHz = 1193182;
  constexpr uint32_t kFrequencyHz = 100;
  const uint16_t divisor = kPitInputHz / kFrequencyHz;
  WritePort(kPitCommand, 0x36);  // Channel 0, low/high bytes, mode 3.
  WritePort(kPitChannel0, static_cast<uint8_t>(divisor));
  WritePort(kPitChannel0, static_cast<uint8_t>(divisor >> 8));
}

}  // namespace

void TimerTick() { g_timer_ticks = g_timer_ticks + 1; }

uint64_t TimerMilliseconds() {
  return g_timer_ticks * kTimerTickMilliseconds;
}

void InitializeTimer() {
  g_timer_ticks = 0;
  RemapPic();
  ProgramPit();
  __asm__ volatile("sti");
  WriteSerialLine("OOOS: PIT timer initialized at 100 Hz");
}

}  // namespace ooos
