#ifndef OOOS_MODULE_PROCESS_CREATE_PROTOCOL_H_
#define OOOS_MODULE_PROCESS_CREATE_PROTOCOL_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint16_t kProcessCreateVersion = 1;
constexpr uint32_t kProcessCreateRequestBytes = 40;
constexpr uint32_t kProcessCreateMaximumImageBytes = 4 * 1024 * 1024;
constexpr uint32_t kProcessCreateMaximumArguments = 32;

// All pointers are virtual addresses in the calling process. The kernel
// copies and validates their contents before mapping the new process.
struct ProcessCreateRequest {
  uint32_t image_bytes;
  uint64_t image_address;
  uint32_t argument_count;
  uint32_t environment_count;
  uint64_t arguments_address;
  uint64_t environment_address;
};

bool EncodeProcessCreateRequest(const ProcessCreateRequest& request,
                                uint8_t output[kProcessCreateRequestBytes]);
bool DecodeProcessCreateRequest(
    const uint8_t input[kProcessCreateRequestBytes],
    ProcessCreateRequest* request);

}  // namespace ooos::module

#endif  // OOOS_MODULE_PROCESS_CREATE_PROTOCOL_H_
