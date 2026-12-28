#include "ooos/process_create_protocol.h"

#include "ooos/wire.h"

namespace ooos::module {

bool EncodeProcessCreateRequest(const ProcessCreateRequest& request,
                                uint8_t output[kProcessCreateRequestBytes]) {
  if (output == nullptr || request.image_bytes == 0 ||
      request.image_bytes > kProcessCreateMaximumImageBytes ||
      request.image_address == 0 ||
      request.argument_count > kProcessCreateMaximumArguments ||
      request.environment_count > kProcessCreateMaximumArguments ||
      (request.argument_count != 0 && request.arguments_address == 0) ||
      (request.environment_count != 0 && request.environment_address == 0)) {
    return false;
  }
  wire::Write16(output, kProcessCreateVersion);
  wire::Write16(output + 2, 0);
  wire::Write32(output + 4, request.image_bytes);
  wire::Write64(output + 8, request.image_address);
  wire::Write32(output + 16, request.argument_count);
  wire::Write32(output + 20, request.environment_count);
  wire::Write64(output + 24, request.arguments_address);
  wire::Write64(output + 32, request.environment_address);
  return true;
}

bool DecodeProcessCreateRequest(
    const uint8_t input[kProcessCreateRequestBytes],
    ProcessCreateRequest* request) {
  if (input == nullptr || request == nullptr ||
      wire::Read16(input) != kProcessCreateVersion ||
      wire::Read16(input + 2) != 0) {
    return false;
  }
  *request = ProcessCreateRequest{wire::Read32(input + 4),
                                  wire::Read64(input + 8),
                                  wire::Read32(input + 16),
                                  wire::Read32(input + 20),
                                  wire::Read64(input + 24),
                                  wire::Read64(input + 32)};
  return request->image_bytes != 0 &&
         request->image_bytes <= kProcessCreateMaximumImageBytes &&
         request->image_address != 0 &&
         request->argument_count <= kProcessCreateMaximumArguments &&
         request->environment_count <= kProcessCreateMaximumArguments &&
         (request->argument_count == 0 || request->arguments_address != 0) &&
         (request->environment_count == 0 ||
          request->environment_address != 0);
}

}  // namespace ooos::module
