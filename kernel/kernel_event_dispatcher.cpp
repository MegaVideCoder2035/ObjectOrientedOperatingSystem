#include "ooos/kernel_event_dispatcher.h"

namespace ooos {

bool KernelEventDispatcher::Subscribe(EndpointTable* endpoints, ObjectId owner,
                                      EndpointId endpoint,
                                      uint32_t event_mask) {
  if (endpoints == nullptr || owner == 0 || endpoint == 0 || event_mask == 0)
    return false;
  const uint32_t supported_mask =
      ooos::core::KernelEventMask(ooos::core::KernelEventKind::kProcessExited) |
      ooos::core::KernelEventMask(
          ooos::core::KernelEventKind::kFilesystemBindingAvailable) |
      ooos::core::KernelEventMask(
          ooos::core::KernelEventKind::kBlockServiceBindingAvailable) |
      ooos::core::KernelEventMask(
          ooos::core::KernelEventKind::kDeviceInterrupt) |
      ooos::core::KernelEventMask(
          ooos::core::KernelEventKind::kProcessCredentialsAvailable);
  if ((event_mask & ~supported_mask) != 0) return false;
  ObjectId actual_owner = 0;
  if (endpoints->Owner(endpoint, &actual_owner) != MessageStatus::kOk ||
      actual_owner != owner) {
    return false;
  }
  for (Subscription& subscription : subscriptions_) {
    if (subscription.active && subscription.owner == owner &&
        subscription.endpoint == endpoint) {
      subscription.event_mask = event_mask;
      return true;
    }
  }
  for (Subscription& subscription : subscriptions_) {
    if (!subscription.active) {
      subscription = Subscription{owner, endpoint, event_mask, true};
      return true;
    }
  }
  return false;
}

void KernelEventDispatcher::UnsubscribeOwner(ObjectId owner) {
  for (Subscription& subscription : subscriptions_) {
    if (subscription.active && subscription.owner == owner)
      subscription = Subscription{};
  }
  uint32_t write = 0;
  for (uint32_t read = 0; read < pending_count_; ++read) {
    bool keep = false;
    for (const Subscription& subscription : subscriptions_) {
      if (subscription.active &&
          subscription.endpoint == pending_[read].endpoint) {
        keep = true;
        break;
      }
    }
    if (keep) pending_[write++] = pending_[read];
  }
  pending_count_ = write;
}

bool KernelEventDispatcher::Publish(ooos::core::KernelEventKind kind,
                                    const uint8_t* payload,
                                    uint32_t payload_bytes) {
  if (ooos::core::KernelEventMask(kind) == 0 ||
      payload_bytes > ooos::core::kKernelEventMaximumPayloadBytes ||
      (payload_bytes != 0 && payload == nullptr)) {
    return false;
  }
  if (kind == ooos::core::KernelEventKind::kProcessExited) {
    ooos::core::ProcessExitedEvent event{};
    if (!ooos::core::DecodeProcessExitedPayload(payload, payload_bytes,
                                                 &event)) {
      return false;
    }
  } else if (kind ==
             ooos::core::KernelEventKind::kFilesystemBindingAvailable) {
    ooos::core::FilesystemBindingAvailableEvent event{};
    if (!ooos::core::DecodeFilesystemBindingPayload(
            payload, payload_bytes, &event)) {
      return false;
    }
  } else if (kind ==
             ooos::core::KernelEventKind::kBlockServiceBindingAvailable) {
    ooos::core::BlockServiceBindingAvailableEvent event{};
    if (!ooos::core::DecodeBlockServiceBindingPayload(
            payload, payload_bytes, &event)) {
      return false;
    }
  } else if (kind ==
             ooos::core::KernelEventKind::kDeviceInterrupt) {
    ooos::core::DeviceInterruptEvent event{};
    if (!ooos::core::DecodeDeviceInterruptPayload(payload, payload_bytes,
                                                  &event))
      return false;
  } else {
    if (!ooos::core::ValidateProcessCredentialsPayload(payload, payload_bytes)) {
      return false;
    }
  }
  const uint32_t event_bit = ooos::core::KernelEventMask(kind);
  uint32_t matching = 0;
  for (const Subscription& subscription : subscriptions_)
    if (subscription.active && (subscription.event_mask & event_bit) != 0)
      ++matching;
  if (matching > kMaximumPendingDeliveries - pending_count_) return false;

  uint8_t wire[ooos::core::kKernelEventMaximumBytes]{};
  uint32_t wire_bytes = 0;
  if (!ooos::core::EncodeKernelEvent(kind, next_sequence_, payload,
                                     payload_bytes, wire, sizeof(wire),
                                     &wire_bytes)) {
    return false;
  }
  if (++next_sequence_ == 0) next_sequence_ = 1;
  for (const Subscription& subscription : subscriptions_) {
    if (!subscription.active || (subscription.event_mask & event_bit) == 0)
      continue;
    PendingDelivery& delivery = pending_[pending_count_++];
    delivery.endpoint = subscription.endpoint;
    delivery.length = wire_bytes;
    for (uint32_t index = 0; index < wire_bytes; ++index)
      delivery.bytes[index] = wire[index];
  }
  return true;
}

uint32_t KernelEventDispatcher::Pump(EndpointTable* endpoints,
                                     ObjectId kernel_sender, WakeList* wakes) {
  if (endpoints == nullptr || kernel_sender == 0 || wakes == nullptr) return 0;
  uint32_t delivered = 0;
  uint32_t write = 0;
  for (uint32_t read = 0; read < pending_count_; ++read) {
    PendingDelivery& delivery = pending_[read];
    const MessageStatus status = endpoints->Send(
        delivery.endpoint, kernel_sender, delivery.bytes, delivery.length,
        wakes);
    if (status == MessageStatus::kOk) {
      ++delivered;
      continue;
    }
    if (status == MessageStatus::kQueueFull ||
        status == MessageStatus::kOutOfMemory) {
      if (write != read) pending_[write] = delivery;
      ++write;
    } else {
      for (Subscription& subscription : subscriptions_) {
        if (subscription.active && subscription.endpoint == delivery.endpoint)
          subscription = Subscription{};
      }
    }
  }
  pending_count_ = write;
  return delivered;
}

}  // namespace ooos
