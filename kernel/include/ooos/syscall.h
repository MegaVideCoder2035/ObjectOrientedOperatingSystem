#ifndef OOOS_KERNEL_SYSCALL_H_
#define OOOS_KERNEL_SYSCALL_H_

#include <stdint.h>

namespace ooos {

// Native syscall ABI: rax selects the operation, followed by rdi/rsi/rdx.
enum class NativeSyscall : uint64_t {
  kYield = 1,
  kSend = 2,
  kReceive = 3,
  kPoll = 4,
  kWait = 5,
  kClose = 6,
  kExit = 7,
};

}  // namespace ooos

#endif  // OOOS_KERNEL_SYSCALL_H_
