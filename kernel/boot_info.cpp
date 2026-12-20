#include "ooos/boot_info.h"

namespace ooos {

BootValidationStatus ValidateBootInfoData(uint32_t multiboot_magic,
                                          const MultibootInfo* multiboot_info) {
  if (multiboot_magic != kMultibootBootloaderMagic) {
    return BootValidationStatus::kInvalidMagic;
  }
  if (multiboot_info == nullptr) {
    return BootValidationStatus::kMissingInfo;
  }
  if ((multiboot_info->flags & kMultibootFlagMemoryInfo) == 0) {
    return BootValidationStatus::kMissingMemoryInfo;
  }
  // memory_upper_kib is KB above 1 MiB. A value of 0 means no conventional
  // memory above 1 MiB was reported, which is not usable for this kernel.
  if (multiboot_info->memory_upper_kib == 0) {
    return BootValidationStatus::kMissingMemoryInfo;
  }
  return BootValidationStatus::kOk;
}

const char* BootValidationFailureReason(BootValidationStatus status) {
  switch (status) {
    case BootValidationStatus::kOk:
      return "boot information valid";
    case BootValidationStatus::kInvalidMagic:
      return "invalid Multiboot magic";
    case BootValidationStatus::kMissingInfo:
      return "missing Multiboot information";
    case BootValidationStatus::kMissingMemoryInfo:
      return "missing or malformed Multiboot memory information";
  }
  return "unknown boot validation failure";
}

}  // namespace ooos
