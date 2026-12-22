#ifndef OOOS_KERNEL_CPU_H_
#define OOOS_KERNEL_CPU_H_

#include <stdint.h>

namespace ooos {

// Normalized interrupt/exception frame pushed by assembly stubs.
// For CPU exceptions without an error code, the stub pushes 0.
struct InterruptFrame {
  uint64_t r15;
  uint64_t r14;
  uint64_t r13;
  uint64_t r12;
  uint64_t r11;
  uint64_t r10;
  uint64_t r9;
  uint64_t r8;
  uint64_t rdi;
  uint64_t rsi;
  uint64_t rbp;
  uint64_t rbx;
  uint64_t rdx;
  uint64_t rcx;
  uint64_t rax;
  uint64_t vector;
  uint64_t error_code;
  uint64_t rip;
  uint64_t cs;
  uint64_t rflags;
  uint64_t rsp;
  uint64_t ss;
};

void InitializeCpuTables();
void ActivateAddressSpace(uint64_t address_space_root);
// Enters user mode with all general registers zero except rdi, which holds
// `initial_rdi` (the startup info block address).
extern "C" [[noreturn]] void EnterUserMode(uint64_t address_space_root,
                                             uint64_t entry_point,
                                             uint64_t stack_pointer,
                                             uint64_t initial_rdi);

}  // namespace ooos

#endif  // OOOS_KERNEL_CPU_H_
