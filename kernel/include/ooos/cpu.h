#ifndef OOOS_KERNEL_CPU_H_
#define OOOS_KERNEL_CPU_H_

#include <stdint.h>

namespace ooos {

void InitializeCpuTables();
void ActivateAddressSpace(uint64_t address_space_root);
extern "C" [[noreturn]] void EnterUserMode(uint64_t address_space_root,
                                             uint64_t entry_point,
                                             uint64_t stack_pointer);

}  // namespace ooos

#endif  // OOOS_KERNEL_CPU_H_
