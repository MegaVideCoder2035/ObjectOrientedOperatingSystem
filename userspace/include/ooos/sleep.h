#ifndef OOOS_USERSPACE_SLEEP_H_
#define OOOS_USERSPACE_SLEEP_H_

#include <stdint.h>

namespace ooos::userspace {

// Blocks the calling process for at least the requested milliseconds.
// Durations above one day are rejected by the kernel.
bool SleepForMilliseconds(uint64_t milliseconds);

}  // namespace ooos::userspace

#endif  // OOOS_USERSPACE_SLEEP_H_
