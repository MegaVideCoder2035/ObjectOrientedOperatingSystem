#ifndef OOOS_KERNEL_BOOT_INFO_H_
#define OOOS_KERNEL_BOOT_INFO_H_

#include <stdint.h>

namespace ooos {

constexpr uint32_t kMultibootBootloaderMagic = 0x2BADB002;
constexpr uint32_t kMultibootFlagMemoryInfo = 1U << 0;

enum class BootValidationStatus {
  kOk,
  kInvalidMagic,
  kMissingInfo,
  kMissingMemoryInfo,
};

// This is the part of the Multiboot information structure used during early
// boot. The remaining fields are intentionally left for the memory manager.
struct MultibootInfo {
  uint32_t flags;
  uint32_t memory_lower_kib;
  uint32_t memory_upper_kib;
};

struct BootInfo {
  uint32_t multiboot_magic;
  const MultibootInfo* multiboot_info;
};

// Validates the Multiboot hand-off before the kernel dereferences it. The
// kernel currently requires the memory-info flag because physical memory
// initialization uses memory_upper_kib.
BootValidationStatus ValidateBootInfoData(uint32_t multiboot_magic,
                                          const MultibootInfo* multiboot_info);
const char* BootValidationFailureReason(BootValidationStatus status);

}  // namespace ooos

#endif  // OOOS_KERNEL_BOOT_INFO_H_
