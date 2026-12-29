#ifndef OOOS_KERNEL_KERNEL_EVENT_DISPATCHER_H_
#define OOOS_KERNEL_KERNEL_EVENT_DISPATCHER_H_

#include <stdint.h>

#include "ooos/message.h"
#include "ooos/object.h"
#include "ooos/kernel_event_protocol.h"

namespace ooos {

class KernelEventDispatcher {
 public:
  static constexpr uint32_t kMaximumSubscribers = 16;
  static constexpr uint32_t kMaximumPendingDeliveries = 128;

  bool Subscribe(EndpointTable* endpoints, ObjectId owner, EndpointId endpoint,
                 uint32_t event_mask);
  void UnsubscribeOwner(ObjectId owner);
  uint32_t PendingCount() const { return pending_count_; }
  bool Publish(ooos::core::KernelEventKind kind, const uint8_t* payload,
               uint32_t payload_bytes);
  uint32_t Pump(EndpointTable* endpoints, ObjectId kernel_sender,
                WakeList* wakes);

 private:
  struct Subscription {
    ObjectId owner = 0;
    EndpointId endpoint = 0;
    uint32_t event_mask = 0;
    bool active = false;
  };

  struct PendingDelivery {
    EndpointId endpoint = 0;
    uint32_t length = 0;
    uint8_t bytes[ooos::core::kKernelEventMaximumBytes]{};
  };

  Subscription subscriptions_[kMaximumSubscribers]{};
  PendingDelivery pending_[kMaximumPendingDeliveries]{};
  uint32_t pending_count_ = 0;
  uint64_t next_sequence_ = 1;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_KERNEL_EVENT_DISPATCHER_H_
