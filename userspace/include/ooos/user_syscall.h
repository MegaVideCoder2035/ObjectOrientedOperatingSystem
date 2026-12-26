#ifndef OOOS_USERSPACE_USER_SYSCALL_H_
#define OOOS_USERSPACE_USER_SYSCALL_H_

#include <stdint.h>

#include "ooos/native_syscall.h"

namespace ooos::userspace {

// Calls the native ABI with arguments in RDI, RSI, RDX, R10, R8, and R9.
// The kernel returns one status value in RAX.
inline uint64_t NativeCall(module::NativeSyscall syscall, uint64_t first = 0,
                           uint64_t second = 0, uint64_t third = 0,
                           uint64_t fourth = 0, uint64_t fifth = 0,
                           uint64_t sixth = 0) {
  uint64_t number = static_cast<uint64_t>(syscall);
  register uint64_t r10 __asm__("r10") = fourth;
  register uint64_t r8 __asm__("r8") = fifth;
  register uint64_t r9 __asm__("r9") = sixth;
  __asm__ volatile("int $0x80"
                   : "+a"(number)
                   : "D"(first), "S"(second), "d"(third), "r"(r10),
                     "r"(r8), "r"(r9)
                   : "memory");
  return number;
}

}  // namespace ooos::userspace

#endif  // OOOS_USERSPACE_USER_SYSCALL_H_
