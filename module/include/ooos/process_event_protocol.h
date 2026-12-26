#ifndef OOOS_PROCESS_EVENT_PROTOCOL_H_
#define OOOS_PROCESS_EVENT_PROTOCOL_H_

#include <stdint.h>

// Compatibility wire format. New kernel-originated events use the shared
// core KernelEvent envelope; these helpers remain for bootstrap consumers
// until they are migrated.
namespace ooos::module {

constexpr uint32_t kProcessExitEventBytes = 8;
constexpr uint8_t kProcessEventVersion = 1;
constexpr uint8_t kProcessExited = 1;

struct ProcessExitEvent {
  uint32_t process_id;
};

inline bool EncodeProcessExitEvent(uint32_t process_id, uint8_t* output,
                                   uint32_t capacity) {
  if (process_id == 0 || output == nullptr ||
      capacity < kProcessExitEventBytes) return false;
  output[0] = kProcessEventVersion;
  output[1] = kProcessExited;
  output[2] = 0;
  output[3] = 0;
  output[4] = static_cast<uint8_t>(process_id);
  output[5] = static_cast<uint8_t>(process_id >> 8);
  output[6] = static_cast<uint8_t>(process_id >> 16);
  output[7] = static_cast<uint8_t>(process_id >> 24);
  return true;
}

inline bool DecodeProcessExitEvent(const uint8_t* input, uint32_t length,
                                   ProcessExitEvent* event) {
  if (input == nullptr || event == nullptr ||
      length != kProcessExitEventBytes || input[0] != kProcessEventVersion ||
      input[1] != kProcessExited || input[2] != 0 || input[3] != 0) {
    return false;
  }
  const uint32_t process_id = static_cast<uint32_t>(input[4]) |
                              (static_cast<uint32_t>(input[5]) << 8) |
                              (static_cast<uint32_t>(input[6]) << 16) |
                              (static_cast<uint32_t>(input[7]) << 24);
  if (process_id == 0) return false;
  event->process_id = process_id;
  return true;
}

}  // namespace ooos::module

#endif  // OOOS_PROCESS_EVENT_PROTOCOL_H_
