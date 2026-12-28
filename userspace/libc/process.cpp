#include "ooos/process.h"

#include "ooos/native_syscall.h"
#include "ooos/process_create_protocol.h"
#include "ooos/user_syscall.h"

namespace ooos::userspace {

bool CreateProcess(const uint8_t* image, uint32_t image_bytes,
                   uint32_t argument_count, const char* const* arguments,
                   uint32_t environment_count,
                   const char* const* environment, uint64_t* out_process) {
  if (image == nullptr || out_process == nullptr ||
      argument_count > module::kProcessCreateMaximumArguments ||
      environment_count > module::kProcessCreateMaximumArguments ||
      (argument_count != 0 && arguments == nullptr) ||
      (environment_count != 0 && environment == nullptr)) {
    return false;
  }
  module::ProcessCreateRequest request{
      image_bytes,
      reinterpret_cast<uint64_t>(image),
      argument_count,
      environment_count,
      reinterpret_cast<uint64_t>(arguments),
      reinterpret_cast<uint64_t>(environment),
  };
  uint8_t encoded[module::kProcessCreateRequestBytes]{};
  if (!module::EncodeProcessCreateRequest(request, encoded)) return false;
  return NativeCall(module::NativeSyscall::kProcessCreate,
                    reinterpret_cast<uint64_t>(encoded),
                    reinterpret_cast<uint64_t>(out_process)) == 0;
}

}  // namespace ooos::userspace
