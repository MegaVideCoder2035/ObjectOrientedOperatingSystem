#ifndef OOOS_USERSPACE_PROCESS_H_
#define OOOS_USERSPACE_PROCESS_H_

#include <stdint.h>

namespace ooos::userspace {

// Creates a ring-3 child from an ELF image already read into the caller's
// memory. argv and environment are copied before the syscall returns.
bool CreateProcess(const uint8_t* image, uint32_t image_bytes,
                   uint32_t argument_count, const char* const* arguments,
                   uint32_t environment_count,
                   const char* const* environment, uint64_t* out_process);

}  // namespace ooos::userspace

#endif  // OOOS_USERSPACE_PROCESS_H_
