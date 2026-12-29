#ifndef OOOS_MODULE_KEYBOARD_PROTOCOL_H_
#define OOOS_MODULE_KEYBOARD_PROTOCOL_H_

#include <stdint.h>

#include "ooos/keyboard_layout.h"

namespace ooos::module {

constexpr uint8_t kKeyboardProtocolVersion = 1;
constexpr uint32_t kKeyboardRequestHeaderBytes = 12;
constexpr uint32_t kKeyboardReplyHeaderBytes = 9;
constexpr uint32_t kKeyboardEventBytes = 7;
constexpr uint32_t kKeyboardMaximumMessageBytes =
    kKeyboardRequestHeaderBytes + kKeyboardEventBytes;
constexpr uint32_t kKeyboardServiceNameBytes = 8;
constexpr char kKeyboardServiceName[] = "keyboard";

enum class KeyboardOperation : uint8_t { kSubmitSet1Byte = 1, kReadEvent = 2 };
enum class KeyboardStatus : uint8_t {
  kOk = 0,
  kNoEvent = 1,
  kInvalidRequest = 2,
  kPermissionDenied = 3,
  kUnavailable = 4,
};

struct KeyboardRequest {
  uint32_t request_id;
  KeyboardOperation operation;
  uint32_t reply_endpoint;
  uint8_t byte;
};

struct KeyboardReply {
  uint32_t request_id;
  KeyboardStatus status;
  bool has_event;
  KeyboardKeyEvent event;
};

bool EncodeKeyboardRequest(const KeyboardRequest& request, uint8_t* output,
                           uint32_t capacity, uint32_t* length);
bool DecodeKeyboardRequest(const uint8_t* input, uint32_t length,
                           KeyboardRequest* request);
bool EncodeKeyboardReply(const KeyboardReply& reply, uint8_t* output,
                         uint32_t capacity, uint32_t* length);
bool DecodeKeyboardReply(const uint8_t* input, uint32_t length,
                         KeyboardReply* reply);

}  // namespace ooos::module

#endif  // OOOS_MODULE_KEYBOARD_PROTOCOL_H_
