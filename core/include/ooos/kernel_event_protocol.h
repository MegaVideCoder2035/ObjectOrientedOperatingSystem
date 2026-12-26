#ifndef OOOS_KERNEL_EVENT_PROTOCOL_H_
#define OOOS_KERNEL_EVENT_PROTOCOL_H_

#include <stdint.h>

namespace ooos::core {

constexpr uint8_t kKernelEventVersion = 1;
constexpr uint32_t kKernelEventHeaderBytes = 12;
constexpr uint32_t kKernelEventMaximumPayloadBytes = 32;
constexpr uint32_t kKernelEventMaximumBytes =
    kKernelEventHeaderBytes + kKernelEventMaximumPayloadBytes;

enum class KernelEventKind : uint8_t {
  kProcessExited = 1,
  kFilesystemBindingAvailable = 2,
};

constexpr uint32_t KernelEventMask(KernelEventKind kind) {
  return static_cast<uint8_t>(kind) >= 1 &&
                 static_cast<uint8_t>(kind) <= 32
             ? 1u << (static_cast<uint8_t>(kind) - 1)
             : 0;
}

struct KernelEventView {
  KernelEventKind kind;
  uint64_t sequence;
  const uint8_t* payload;
  uint32_t payload_bytes;
};

struct ProcessExitedEvent {
  uint32_t process_id;
};

struct FilesystemBindingAvailableEvent {
  uint32_t endpoint_id;
  uint32_t owner_process_id;
  uint16_t protocol_version;
  uint16_t reserved;
  uint64_t binding_id;
};

inline bool EncodeKernelEvent(KernelEventKind kind, uint64_t sequence,
                              const uint8_t* payload, uint32_t payload_bytes,
                              uint8_t* output, uint32_t capacity,
                              uint32_t* output_bytes) {
  if (sequence == 0 || output == nullptr || output_bytes == nullptr ||
      payload_bytes > kKernelEventMaximumPayloadBytes ||
      (payload_bytes != 0 && payload == nullptr) ||
      capacity < kKernelEventHeaderBytes + payload_bytes) {
    return false;
  }
  const uint8_t event_kind = static_cast<uint8_t>(kind);
  if ((event_kind == static_cast<uint8_t>(KernelEventKind::kProcessExited) &&
       payload_bytes != 4) ||
      (event_kind == static_cast<uint8_t>(
                         KernelEventKind::kFilesystemBindingAvailable) &&
       payload_bytes != 20) ||
      (event_kind != static_cast<uint8_t>(KernelEventKind::kProcessExited) &&
       event_kind != static_cast<uint8_t>(
                         KernelEventKind::kFilesystemBindingAvailable))) {
    return false;
  }
  output[0] = kKernelEventVersion;
  output[1] = static_cast<uint8_t>(kind);
  output[2] = static_cast<uint8_t>(payload_bytes);
  output[3] = static_cast<uint8_t>(payload_bytes >> 8);
  for (uint32_t index = 0; index < 8; ++index)
    output[4 + index] = static_cast<uint8_t>(sequence >> (index * 8));
  for (uint32_t index = 0; index < payload_bytes; ++index)
    output[kKernelEventHeaderBytes + index] = payload[index];
  *output_bytes = kKernelEventHeaderBytes + payload_bytes;
  return true;
}

inline bool DecodeKernelEvent(const uint8_t* input, uint32_t length,
                              KernelEventView* event) {
  if (input == nullptr || event == nullptr ||
      length < kKernelEventHeaderBytes || input[0] != kKernelEventVersion ||
      input[1] < static_cast<uint8_t>(KernelEventKind::kProcessExited) ||
      input[1] > static_cast<uint8_t>(
                     KernelEventKind::kFilesystemBindingAvailable)) {
    return false;
  }
  const uint32_t payload_bytes = static_cast<uint32_t>(input[2]) |
                                (static_cast<uint32_t>(input[3]) << 8);
  if (payload_bytes > kKernelEventMaximumPayloadBytes ||
      length != kKernelEventHeaderBytes + payload_bytes) {
    return false;
  }
  if ((input[1] == static_cast<uint8_t>(KernelEventKind::kProcessExited) &&
       payload_bytes != 4) ||
      (input[1] == static_cast<uint8_t>(
                       KernelEventKind::kFilesystemBindingAvailable) &&
       payload_bytes != 20)) {
    return false;
  }
  uint64_t sequence = 0;
  for (uint32_t index = 0; index < 8; ++index)
    sequence |= static_cast<uint64_t>(input[4 + index]) << (index * 8);
  if (sequence == 0) return false;
  event->kind = static_cast<KernelEventKind>(input[1]);
  event->sequence = sequence;
  event->payload = input + kKernelEventHeaderBytes;
  event->payload_bytes = payload_bytes;
  return true;
}

inline bool EncodeProcessExitedPayload(uint32_t process_id, uint8_t* output,
                                       uint32_t capacity) {
  if (process_id == 0 || output == nullptr || capacity < 4) return false;
  for (uint32_t index = 0; index < 4; ++index)
    output[index] = static_cast<uint8_t>(process_id >> (index * 8));
  return true;
}

inline bool DecodeProcessExitedPayload(const uint8_t* input, uint32_t length,
                                       ProcessExitedEvent* event) {
  if (input == nullptr || event == nullptr || length != 4) return false;
  const uint32_t process_id = static_cast<uint32_t>(input[0]) |
                              (static_cast<uint32_t>(input[1]) << 8) |
                              (static_cast<uint32_t>(input[2]) << 16) |
                              (static_cast<uint32_t>(input[3]) << 24);
  if (process_id == 0) return false;
  event->process_id = process_id;
  return true;
}

inline bool DecodeFilesystemBindingPayload(
    const uint8_t* input, uint32_t length,
    FilesystemBindingAvailableEvent* event) {
  if (input == nullptr || event == nullptr || length != 20) return false;
  uint32_t endpoint = 0;
  uint32_t owner = 0;
  uint16_t protocol = 0;
  uint64_t binding = 0;
  for (uint32_t index = 0; index < 4; ++index) {
    endpoint |= static_cast<uint32_t>(input[index]) << (index * 8);
    owner |= static_cast<uint32_t>(input[4 + index]) << (index * 8);
  }
  protocol = static_cast<uint16_t>(input[8]) |
             (static_cast<uint16_t>(input[9]) << 8);
  const uint16_t reserved = static_cast<uint16_t>(input[10]) |
                            (static_cast<uint16_t>(input[11]) << 8);
  for (uint32_t index = 0; index < 8; ++index)
    binding |= static_cast<uint64_t>(input[12 + index]) << (index * 8);
  if (endpoint == 0 || owner == 0 || protocol == 0 || reserved != 0 ||
      binding == 0) {
    return false;
  }
  event->endpoint_id = endpoint;
  event->owner_process_id = owner;
  event->protocol_version = protocol;
  event->reserved = 0;
  event->binding_id = binding;
  return true;
}

inline bool EncodeFilesystemBindingPayload(
    const FilesystemBindingAvailableEvent& event, uint8_t* output,
    uint32_t capacity) {
  if (output == nullptr || capacity < 20 || event.endpoint_id == 0 ||
      event.owner_process_id == 0 || event.protocol_version == 0 ||
      event.reserved != 0 || event.binding_id == 0) {
    return false;
  }
  for (uint32_t index = 0; index < 4; ++index) {
    output[index] = static_cast<uint8_t>(event.endpoint_id >> (index * 8));
    output[4 + index] =
        static_cast<uint8_t>(event.owner_process_id >> (index * 8));
  }
  output[8] = static_cast<uint8_t>(event.protocol_version);
  output[9] = static_cast<uint8_t>(event.protocol_version >> 8);
  output[10] = 0;
  output[11] = 0;
  for (uint32_t index = 0; index < 8; ++index)
    output[12 + index] = static_cast<uint8_t>(event.binding_id >> (index * 8));
  return true;
}

}  // namespace ooos::core

#endif  // OOOS_KERNEL_EVENT_PROTOCOL_H_
