#ifndef OOOS_KERNEL_MODULE_ABI_H_
#define OOOS_KERNEL_MODULE_ABI_H_

#include <stdint.h>

namespace ooos {

// Modules are entered with one pointer in RDI. It addresses the same
// little-endian startup block used by ProcessLauncher (version 2); the block
// and every initial handle remain owned by the process. A module returns a
// u64 exit value through the normal process exit path and calls kernel
// services through syscalls only.
using ModuleEntry = uint64_t (*)(const uint8_t* startup_info);

constexpr uint32_t kModuleAbiVersion = 1;
constexpr uint64_t kModuleMinimumAddress = 0x00400000ULL;
constexpr uint64_t kModuleMaximumAddress = 0x40000000ULL;
constexpr uint32_t kModuleMaximumLoadSegments = 16;
constexpr uint32_t kModuleMaximumImageBytes = 4U * 1024U * 1024U;

}  // namespace ooos

#endif  // OOOS_KERNEL_MODULE_ABI_H_
