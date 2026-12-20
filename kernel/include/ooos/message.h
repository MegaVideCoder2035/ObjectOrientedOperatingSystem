#ifndef OOOS_KERNEL_MESSAGE_H_
#define OOOS_KERNEL_MESSAGE_H_

#include <stdint.h>

#include "ooos/object.h"

namespace ooos {

using EndpointId = uint32_t;

constexpr uint32_t kMessageQueueCapacity = 4;
constexpr uint32_t kMaximumMessageSize = 64;

struct Message {
  ObjectId sender;
  uint32_t length;
  uint8_t bytes[kMaximumMessageSize];
};

enum class MessageStatus {
  kOk,
  kInvalidEndpoint,
  kInvalidMessage,
  kQueueFull,
  kQueueEmpty,
  kBufferTooSmall,
  kPermissionDenied,
};

class EndpointTable {
 public:
  static constexpr uint32_t kMaximumEndpoints = 16;

  void Initialize();
  MessageStatus Create(ObjectId owner, EndpointId* endpoint);
  MessageStatus Close(EndpointId endpoint, ObjectId owner);
  uint32_t CloseOwned(ObjectId owner);
  MessageStatus Send(EndpointId endpoint, ObjectId sender, const uint8_t* bytes,
                     uint32_t length);
  MessageStatus Receive(EndpointId endpoint, ObjectId receiver, Message* message);
  MessageStatus Poll(EndpointId endpoint, bool* ready) const;
  MessageStatus Wait(EndpointId endpoint, bool* ready) const;
  MessageStatus Wait(EndpointId endpoint, ObjectId waiter, bool* ready);
  bool TakeWaiter(EndpointId endpoint, ObjectId* waiter);

 private:
  struct Endpoint {
    bool occupied;
    ObjectId owner;
    uint32_t head;
    uint32_t size;
    ObjectId waiter;
    Message queue[kMessageQueueCapacity];
  };

  Endpoint endpoints_[kMaximumEndpoints];
};

}  // namespace ooos

#endif  // OOOS_KERNEL_MESSAGE_H_
