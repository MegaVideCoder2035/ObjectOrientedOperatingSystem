#include "ooos/sleep.h"

#include "ooos/native_syscall.h"
#include "ooos/user_syscall.h"

namespace ooos::userspace {

bool SleepForMilliseconds(uint64_t milliseconds) {
  return NativeCall(module::NativeSyscall::kSleepMilliseconds, milliseconds) ==
         0;
}

}  // namespace ooos::userspace
