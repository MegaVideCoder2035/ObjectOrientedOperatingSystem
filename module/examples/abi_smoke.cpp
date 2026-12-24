#include <stdint.h>

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  const uint64_t exit_value = startup_info == nullptr ? 1 : 0;
  register uint64_t syscall_number __asm__("rax") = 7;
  register uint64_t result __asm__("rdi") = exit_value;
  __asm__ volatile("int $0x80" : "+a"(syscall_number) : "D"(result)
                   : "memory");
  for (;;) __asm__ volatile("pause");
}
