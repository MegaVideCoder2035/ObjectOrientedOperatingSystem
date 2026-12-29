#ifndef OOOS_MODULE_VIRTUAL_TERMINAL_PROTOCOL_H_
#define OOOS_MODULE_VIRTUAL_TERMINAL_PROTOCOL_H_

#include <stdint.h>

namespace ooos::module {

constexpr char kVirtualTerminalServiceName[] = "vterm";
constexpr uint32_t kVirtualTerminalServiceNameBytes =
    sizeof(kVirtualTerminalServiceName) - 1;
constexpr uint8_t kVirtualTerminalProtocolVersion = 1;
constexpr uint32_t kVirtualTerminalRequestHeaderBytes = 12;
constexpr uint32_t kVirtualTerminalReplyBytes = 6;
constexpr uint32_t kVirtualTerminalMaximumWriteBytes = 1024;
constexpr uint32_t kVirtualTerminalMaximumReadBytes = 256;

enum class VirtualTerminalOperation : uint8_t {
  kWrite = 1,
  kClear = 2,
  kReadLine = 3,
};
enum class VirtualTerminalStatus : uint8_t {
  kOk = 0,
  kInvalidRequest = 1,
  kPermissionDenied = 2,
  kDisplayUnavailable = 3,
  kIoError = 4,
  kNoInput = 5,
};

struct VirtualTerminalRequest {
  uint32_t request_id;
  VirtualTerminalOperation operation;
  uint32_t reply_endpoint;
  uint16_t payload_length;
  const uint8_t* payload;
};

struct VirtualTerminalReply {
  uint32_t request_id;
  VirtualTerminalStatus status;
  uint16_t payload_length = 0;
  const uint8_t* payload = nullptr;
};

constexpr uint32_t kVirtualTerminalMaximumReplyBytes =
    kVirtualTerminalReplyBytes + kVirtualTerminalMaximumReadBytes;

bool EncodeVirtualTerminalRequest(const VirtualTerminalRequest& request,
                                  uint8_t* output, uint32_t capacity,
                                  uint32_t* length);
bool DecodeVirtualTerminalRequest(const uint8_t* input, uint32_t length,
                                  VirtualTerminalRequest* request);
bool EncodeVirtualTerminalReply(const VirtualTerminalReply& reply,
                                uint8_t* output, uint32_t capacity,
                                uint32_t* length);
bool DecodeVirtualTerminalReply(const uint8_t* input, uint32_t length,
                                VirtualTerminalReply* reply);

}  // namespace ooos::module

#endif  // OOOS_MODULE_VIRTUAL_TERMINAL_PROTOCOL_H_
