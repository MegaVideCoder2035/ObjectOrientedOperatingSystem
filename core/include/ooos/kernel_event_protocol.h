#ifndef OOOS_KERNEL_EVENT_PROTOCOL_H_
#define OOOS_KERNEL_EVENT_PROTOCOL_H_

#include <stdint.h>

namespace ooos::core {

constexpr uint8_t kKernelEventVersion = 1;
constexpr uint32_t kKernelEventHeaderBytes = 12;
constexpr uint32_t kKernelEventMaximumTokenCount = 128;
constexpr uint32_t kProcessCredentialSnapshotHeaderBytes = 20;
constexpr uint32_t kKernelEventMaximumPayloadBytes =
    kProcessCredentialSnapshotHeaderBytes +
    2 * kKernelEventMaximumTokenCount * sizeof(uint32_t);
constexpr uint32_t kKernelEventMaximumBytes =
    kKernelEventHeaderBytes + kKernelEventMaximumPayloadBytes;

enum class KernelEventKind : uint8_t {
  kProcessExited = 1,
  kFilesystemBindingAvailable = 2,
  kBlockServiceBindingAvailable = 3,
  kDeviceInterrupt = 4,
  kProcessCredentialsAvailable = 5,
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
  uint64_t process_id;
  uint32_t exit_status;
};

struct FilesystemBindingAvailableEvent {
  uint32_t endpoint_id;
  uint64_t owner_process_id;
  uint16_t protocol_version;
  uint16_t reserved;
  uint64_t binding_id;
};

struct BlockServiceBindingAvailableEvent {
  uint32_t endpoint_id;
  uint64_t owner_process_id;
  uint16_t protocol_version;
  uint16_t reserved;
  uint64_t device_identity;
  uint64_t binding_id;
};

struct DeviceInterruptEvent {
  uint32_t device_identity;
  uint8_t irq_line;
  uint8_t reserved[3];
};

struct ProcessCredentialsAvailableEvent {
  uint64_t process_id = 0;
  uint64_t user_id = 0;
  uint32_t user_token_count = 0;
  uint32_t process_token_count = 0;
  uint32_t user_tokens[kKernelEventMaximumTokenCount]{};
  uint32_t process_tokens[kKernelEventMaximumTokenCount]{};
};

inline bool EncodeProcessCredentialsPayload(
    const ProcessCredentialsAvailableEvent& event, uint8_t* output,
    uint32_t capacity, uint32_t* output_bytes) {
  if (output == nullptr || output_bytes == nullptr || event.process_id == 0 ||
      event.user_id == 0 || event.user_token_count == 0 ||
      event.user_token_count > kKernelEventMaximumTokenCount ||
      event.process_token_count == 0 ||
      event.process_token_count > kKernelEventMaximumTokenCount) {
    return false;
  }
  const uint32_t length = kProcessCredentialSnapshotHeaderBytes +
                          (event.user_token_count +
                           event.process_token_count) * sizeof(uint32_t);
  if (capacity < length) return false;
  for (uint32_t index = 0; index < 8; ++index) {
    output[index] = static_cast<uint8_t>(event.process_id >> (index * 8));
    output[8 + index] = static_cast<uint8_t>(event.user_id >> (index * 8));
  }
  output[16] = static_cast<uint8_t>(event.user_token_count);
  output[17] = static_cast<uint8_t>(event.user_token_count >> 8);
  output[18] = static_cast<uint8_t>(event.process_token_count);
  output[19] = static_cast<uint8_t>(event.process_token_count >> 8);
  uint32_t offset = kProcessCredentialSnapshotHeaderBytes;
  for (uint32_t index = 0; index < event.user_token_count; ++index) {
    if (event.user_tokens[index] == 0) return false;
    for (uint32_t byte = 0; byte < 4; ++byte)
      output[offset + byte] =
          static_cast<uint8_t>(event.user_tokens[index] >> (byte * 8));
    offset += 4;
  }
  for (uint32_t index = 0; index < event.process_token_count; ++index) {
    if (event.process_tokens[index] == 0) return false;
    for (uint32_t byte = 0; byte < 4; ++byte)
      output[offset + byte] =
          static_cast<uint8_t>(event.process_tokens[index] >> (byte * 8));
    offset += 4;
  }
  *output_bytes = length;
  return true;
}

inline bool ValidateProcessCredentialsPayload(const uint8_t* input,
                                             uint32_t length) {
  if (input == nullptr ||
      length < kProcessCredentialSnapshotHeaderBytes) {
    return false;
  }
  uint64_t process_id = 0;
  uint64_t user_id = 0;
  for (uint32_t index = 0; index < 8; ++index) {
    process_id |= static_cast<uint64_t>(input[index]) << (index * 8);
    user_id |= static_cast<uint64_t>(input[8 + index]) << (index * 8);
  }
  const uint32_t user_token_count = static_cast<uint32_t>(input[16]) |
                                    (static_cast<uint32_t>(input[17]) << 8);
  const uint32_t process_token_count = static_cast<uint32_t>(input[18]) |
                                       (static_cast<uint32_t>(input[19]) << 8);
  if (process_id == 0 || user_id == 0 || user_token_count == 0 ||
      user_token_count > kKernelEventMaximumTokenCount ||
      process_token_count == 0 ||
      process_token_count > kKernelEventMaximumTokenCount ||
      length != kProcessCredentialSnapshotHeaderBytes +
                    (user_token_count + process_token_count) *
                        sizeof(uint32_t)) {
    return false;
  }
  uint32_t offset = kProcessCredentialSnapshotHeaderBytes;
  for (uint32_t index = 0; index < user_token_count; ++index) {
    uint32_t token = 0;
    for (uint32_t byte = 0; byte < 4; ++byte)
      token |= static_cast<uint32_t>(input[offset + byte]) << (byte * 8);
    if (token == 0) return false;
    offset += 4;
  }
  for (uint32_t index = 0; index < process_token_count; ++index) {
    uint32_t token = 0;
    for (uint32_t byte = 0; byte < 4; ++byte)
      token |= static_cast<uint32_t>(input[offset + byte]) << (byte * 8);
    if (token == 0) return false;
    offset += 4;
  }
  return true;
}

inline bool DecodeProcessCredentialsPayload(
    const uint8_t* input, uint32_t length,
    ProcessCredentialsAvailableEvent* event) {
  if (event == nullptr || !ValidateProcessCredentialsPayload(input, length))
    return false;
  uint64_t process_id = 0;
  uint64_t user_id = 0;
  for (uint32_t index = 0; index < 8; ++index) {
    process_id |= static_cast<uint64_t>(input[index]) << (index * 8);
    user_id |= static_cast<uint64_t>(input[8 + index]) << (index * 8);
  }
  const uint32_t user_token_count = static_cast<uint32_t>(input[16]) |
                                    (static_cast<uint32_t>(input[17]) << 8);
  const uint32_t process_token_count = static_cast<uint32_t>(input[18]) |
                                       (static_cast<uint32_t>(input[19]) << 8);
  event->process_id = process_id;
  event->user_id = user_id;
  event->user_token_count = user_token_count;
  event->process_token_count = process_token_count;
  uint32_t offset = kProcessCredentialSnapshotHeaderBytes;
  for (uint32_t index = 0; index < user_token_count; ++index) {
    event->user_tokens[index] = 0;
    for (uint32_t byte = 0; byte < 4; ++byte)
      event->user_tokens[index] |=
          static_cast<uint32_t>(input[offset + byte]) << (byte * 8);
    offset += 4;
  }
  for (uint32_t index = 0; index < process_token_count; ++index) {
    event->process_tokens[index] = 0;
    for (uint32_t byte = 0; byte < 4; ++byte)
      event->process_tokens[index] |=
          static_cast<uint32_t>(input[offset + byte]) << (byte * 8);
    offset += 4;
  }
  return true;
}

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
       payload_bytes != 12) ||
      (event_kind == static_cast<uint8_t>(
                         KernelEventKind::kFilesystemBindingAvailable) &&
       payload_bytes != 24) ||
      (event_kind == static_cast<uint8_t>(
                         KernelEventKind::kBlockServiceBindingAvailable) &&
       payload_bytes != 32) ||
      (event_kind == static_cast<uint8_t>(KernelEventKind::kDeviceInterrupt) &&
       payload_bytes != 8) ||
      (event_kind == static_cast<uint8_t>(
                         KernelEventKind::kProcessCredentialsAvailable) &&
       payload_bytes < kProcessCredentialSnapshotHeaderBytes) ||
      (event_kind != static_cast<uint8_t>(KernelEventKind::kProcessExited) &&
       event_kind != static_cast<uint8_t>(
                         KernelEventKind::kFilesystemBindingAvailable) &&
       event_kind != static_cast<uint8_t>(
                         KernelEventKind::kBlockServiceBindingAvailable) &&
       event_kind != static_cast<uint8_t>(KernelEventKind::kDeviceInterrupt) &&
       event_kind != static_cast<uint8_t>(
                         KernelEventKind::kProcessCredentialsAvailable))) {
    return false;
  }
  if (kind == KernelEventKind::kProcessCredentialsAvailable) {
    if (!ValidateProcessCredentialsPayload(payload, payload_bytes))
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
                     KernelEventKind::kProcessCredentialsAvailable)) {
    return false;
  }
  const uint32_t payload_bytes = static_cast<uint32_t>(input[2]) |
                                (static_cast<uint32_t>(input[3]) << 8);
  if (payload_bytes > kKernelEventMaximumPayloadBytes ||
      length != kKernelEventHeaderBytes + payload_bytes) {
    return false;
  }
  if ((input[1] == static_cast<uint8_t>(KernelEventKind::kProcessExited) &&
       payload_bytes != 12) ||
      (input[1] == static_cast<uint8_t>(
                       KernelEventKind::kFilesystemBindingAvailable) &&
       payload_bytes != 24) ||
      (input[1] == static_cast<uint8_t>(
                       KernelEventKind::kBlockServiceBindingAvailable) &&
       payload_bytes != 32) ||
      (input[1] == static_cast<uint8_t>(KernelEventKind::kDeviceInterrupt) &&
       payload_bytes != 8) ||
      (input[1] == static_cast<uint8_t>(
                       KernelEventKind::kProcessCredentialsAvailable) &&
       payload_bytes < kProcessCredentialSnapshotHeaderBytes)) {
    return false;
  }
  if (input[1] == static_cast<uint8_t>(
                      KernelEventKind::kProcessCredentialsAvailable)) {
    if (!ValidateProcessCredentialsPayload(input + kKernelEventHeaderBytes,
                                           payload_bytes)) {
      return false;
    }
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

inline bool EncodeProcessExitedPayload(uint64_t process_id,
                                       uint32_t exit_status, uint8_t* output,
                                       uint32_t capacity) {
  if (process_id == 0 || output == nullptr || capacity < 12) return false;
  for (uint32_t index = 0; index < 8; ++index)
    output[index] = static_cast<uint8_t>(process_id >> (index * 8));
  for (uint32_t index = 0; index < 4; ++index)
    output[8 + index] = static_cast<uint8_t>(exit_status >> (index * 8));
  return true;
}

inline bool DecodeProcessExitedPayload(const uint8_t* input, uint32_t length,
                                       ProcessExitedEvent* event) {
  if (input == nullptr || event == nullptr || length != 12) return false;
  uint64_t process_id = 0;
  for (uint32_t index = 0; index < 8; ++index)
    process_id |= static_cast<uint64_t>(input[index]) << (index * 8);
  if (process_id == 0) return false;
  event->process_id = process_id;
  event->exit_status = static_cast<uint32_t>(input[8]) |
                       (static_cast<uint32_t>(input[9]) << 8) |
                       (static_cast<uint32_t>(input[10]) << 16) |
                       (static_cast<uint32_t>(input[11]) << 24);
  return true;
}

inline bool DecodeFilesystemBindingPayload(
    const uint8_t* input, uint32_t length,
    FilesystemBindingAvailableEvent* event) {
  if (input == nullptr || event == nullptr || length != 24) return false;
  uint32_t endpoint = 0;
  uint64_t owner = 0;
  uint16_t protocol = 0;
  uint64_t binding = 0;
  for (uint32_t index = 0; index < 4; ++index) {
    endpoint |= static_cast<uint32_t>(input[index]) << (index * 8);
  }
  for (uint32_t index = 0; index < 8; ++index)
    owner |= static_cast<uint64_t>(input[4 + index]) << (index * 8);
  protocol = static_cast<uint16_t>(input[12]) |
             (static_cast<uint16_t>(input[13]) << 8);
  const uint16_t reserved = static_cast<uint16_t>(input[14]) |
                            (static_cast<uint16_t>(input[15]) << 8);
  for (uint32_t index = 0; index < 8; ++index)
    binding |= static_cast<uint64_t>(input[16 + index]) << (index * 8);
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
  if (output == nullptr || capacity < 24 || event.endpoint_id == 0 ||
      event.owner_process_id == 0 || event.protocol_version == 0 ||
      event.reserved != 0 || event.binding_id == 0) {
    return false;
  }
  for (uint32_t index = 0; index < 4; ++index) {
    output[index] = static_cast<uint8_t>(event.endpoint_id >> (index * 8));
  }
  for (uint32_t index = 0; index < 8; ++index)
    output[4 + index] =
        static_cast<uint8_t>(event.owner_process_id >> (index * 8));
  output[12] = static_cast<uint8_t>(event.protocol_version);
  output[13] = static_cast<uint8_t>(event.protocol_version >> 8);
  output[14] = 0;
  output[15] = 0;
  for (uint32_t index = 0; index < 8; ++index)
    output[16 + index] = static_cast<uint8_t>(event.binding_id >> (index * 8));
  return true;
}

inline bool DecodeBlockServiceBindingPayload(
    const uint8_t* input, uint32_t length,
    BlockServiceBindingAvailableEvent* event) {
  if (input == nullptr || event == nullptr || length != 32) return false;
  uint32_t endpoint = 0;
  uint64_t owner = 0;
  uint16_t protocol = 0;
  uint16_t reserved = 0;
  uint64_t device = 0;
  uint64_t binding = 0;
  for (uint32_t index = 0; index < 4; ++index)
    endpoint |= static_cast<uint32_t>(input[index]) << (index * 8);
  for (uint32_t index = 0; index < 8; ++index) {
    owner |= static_cast<uint64_t>(input[4 + index]) << (index * 8);
    device |= static_cast<uint64_t>(input[16 + index]) << (index * 8);
    binding |= static_cast<uint64_t>(input[24 + index]) << (index * 8);
  }
  protocol = static_cast<uint16_t>(input[12]) |
             (static_cast<uint16_t>(input[13]) << 8);
  reserved = static_cast<uint16_t>(input[14]) |
             (static_cast<uint16_t>(input[15]) << 8);
  if (endpoint == 0 || owner == 0 || protocol == 0 || reserved != 0 ||
      device == 0 || binding == 0) {
    return false;
  }
  event->endpoint_id = endpoint;
  event->owner_process_id = owner;
  event->protocol_version = protocol;
  event->reserved = 0;
  event->device_identity = device;
  event->binding_id = binding;
  return true;
}

inline bool EncodeDeviceInterruptPayload(const DeviceInterruptEvent& event,
                                         uint8_t* output,
                                         uint32_t capacity) {
  if (output == nullptr || capacity < 8 || event.device_identity == 0 ||
      event.irq_line > 15 || event.reserved[0] != 0 ||
      event.reserved[1] != 0 || event.reserved[2] != 0)
    return false;
  output[0] = static_cast<uint8_t>(event.device_identity);
  output[1] = static_cast<uint8_t>(event.device_identity >> 8);
  output[2] = static_cast<uint8_t>(event.device_identity >> 16);
  output[3] = static_cast<uint8_t>(event.device_identity >> 24);
  output[4] = event.irq_line;
  output[5] = output[6] = output[7] = 0;
  return true;
}

inline bool DecodeDeviceInterruptPayload(const uint8_t* input,
                                         uint32_t length,
                                         DeviceInterruptEvent* event) {
  if (input == nullptr || event == nullptr || length != 8 || input[5] != 0 ||
      input[6] != 0 || input[7] != 0 || input[4] > 15)
    return false;
  event->device_identity = static_cast<uint32_t>(input[0]) |
                           (static_cast<uint32_t>(input[1]) << 8) |
                           (static_cast<uint32_t>(input[2]) << 16) |
                           (static_cast<uint32_t>(input[3]) << 24);
  event->irq_line = input[4];
  event->reserved[0] = event->reserved[1] = event->reserved[2] = 0;
  return event->device_identity != 0;
}

inline bool EncodeBlockServiceBindingPayload(
    const BlockServiceBindingAvailableEvent& event, uint8_t* output,
    uint32_t capacity) {
  if (output == nullptr || capacity < 32 || event.endpoint_id == 0 ||
      event.owner_process_id == 0 || event.protocol_version == 0 ||
      event.reserved != 0 || event.device_identity == 0 ||
      event.binding_id == 0) {
    return false;
  }
  for (uint32_t index = 0; index < 4; ++index)
    output[index] = static_cast<uint8_t>(event.endpoint_id >> (index * 8));
  for (uint32_t index = 0; index < 8; ++index) {
    output[4 + index] =
        static_cast<uint8_t>(event.owner_process_id >> (index * 8));
    output[16 + index] =
        static_cast<uint8_t>(event.device_identity >> (index * 8));
    output[24 + index] =
        static_cast<uint8_t>(event.binding_id >> (index * 8));
  }
  output[12] = static_cast<uint8_t>(event.protocol_version);
  output[13] = static_cast<uint8_t>(event.protocol_version >> 8);
  output[14] = 0;
  output[15] = 0;
  return true;
}

}  // namespace ooos::core

#endif  // OOOS_KERNEL_EVENT_PROTOCOL_H_
