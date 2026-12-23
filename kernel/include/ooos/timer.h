#ifndef OOOS_KERNEL_TIMER_H_
#define OOOS_KERNEL_TIMER_H_

#include <stdint.h>

namespace ooos {

// Timer interrupt period in milliseconds. The PIT runs at 100 Hz.
constexpr uint64_t kTimerTickMilliseconds = 10;

void InitializeTimer();
// Records one timer interrupt. TimerInterrupt calls this on every tick.
void TimerTick();
// Monotonic milliseconds since the timer started.
uint64_t TimerMilliseconds();

}  // namespace ooos

#endif  // OOOS_KERNEL_TIMER_H_
