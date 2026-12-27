#ifndef OOOS_KERNEL_MODULE_ABI_H_
#define OOOS_KERNEL_MODULE_ABI_H_

#include <stdint.h>

namespace ooos {

// Ring-3 modules are entered with one pointer in RDI. It addresses the same
// little-endian startup block used by ProcessLauncher (versions 2-4); the
// block and every initial handle remain owned by the process. A module exits
// through the process exit syscall and requests kernel services through
// syscalls.
using ModuleEntry = void (*)(const uint8_t* startup_info);

constexpr uint32_t kModuleAbiVersion = 1;
// PML4 entry 0 is reserved for the shared kernel identity mapping.
constexpr uint64_t kModuleMinimumAddress = 0x0000008000000000ULL;
constexpr uint64_t kModuleMaximumAddress = 0x0000008040000000ULL;
constexpr uint64_t kModulePageSize = 4096;
constexpr uint32_t kModuleUserStackPages = 8;
constexpr uint32_t kModuleDeviceDmaPages = 7;
constexpr uint32_t kModuleTopStackGuardPages = 1;
constexpr uint32_t kModuleStackStartupGapPages = 1;
constexpr uint32_t kModuleStartupPages = 1;
constexpr uint32_t kModuleTopReservedPages =
    kModuleDeviceDmaPages + kModuleTopStackGuardPages +
    kModuleUserStackPages + kModuleStackStartupGapPages + kModuleStartupPages;
constexpr uint32_t kModuleMaximumLoadSegments = 16;
constexpr uint32_t kModuleMaximumImageBytes = 4U * 1024U * 1024U;
constexpr uint64_t kModuleMaximumMemoryBytes = 16ULL * 1024 * 1024;
constexpr uint32_t kModuleMaximumMappedPages =
    kModuleMaximumMemoryBytes / kModulePageSize +
    kModuleMaximumLoadSegments;

}  // namespace ooos

#endif  // OOOS_KERNEL_MODULE_ABI_H_
