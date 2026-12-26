#ifndef OOOS_KERNEL_ELF_LOADER_H_
#define OOOS_KERNEL_ELF_LOADER_H_

#include <stdint.h>

#include "ooos/module_abi.h"

namespace ooos {

enum class ElfLoadStatus {
  kOk,
  kInvalidArgument,
  kMalformed,
  kUnsupported,
  kOutOfRange,
  kTargetFailure,
};

struct ElfLoadTarget {
  void* context;
  bool (*begin)(void* context);
  bool (*load_segment)(void* context, uint64_t address, uint64_t memory_size,
                       const uint8_t* file_data, uint64_t file_size,
                       uint32_t flags);
  bool (*commit)(void* context);
  void (*rollback)(void* context);
};

struct LoadedElf {
  uint64_t entry_point;
  uint64_t maximum_address;
  uint32_t segment_count;
};

// Loads a statically linked, little-endian x86-64 ELF64 ET_EXEC image.
// Dynamic linking, interpreters, and relocations are intentionally unsupported.
// The target callbacks form a transaction: rollback is called after any
// failure following begin, including a failed commit.
ElfLoadStatus LoadElf64Module(const uint8_t* image, uint32_t image_size,
                              const ElfLoadTarget& target, LoadedElf* loaded);

}  // namespace ooos

#endif  // OOOS_KERNEL_ELF_LOADER_H_
