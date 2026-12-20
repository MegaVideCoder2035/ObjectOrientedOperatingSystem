#include "ooos/message.h"

namespace ooos {

void EndpointTable::Initialize() {
  for (uint32_t index = 0; index < kMaximumEndpoints; ++index) {
    endpoints_[index].occupied = false;
    endpoints_[index].owner = 0;
    endpoints_[index].head = 0;
    endpoints_[index].size = 0;
    endpoints_[index].waiter = 0;
    for (uint32_t slot = 0; slot < kMessageQueueCapacity; ++slot) {
      endpoints_[index].queue[slot].sender = 0;
      endpoints_[index].queue[slot].length = 0;
    }
  }
}

MessageStatus EndpointTable::Create(ObjectId owner, EndpointId* endpoint) {
  if (endpoint == nullptr) return MessageStatus::kInvalidEndpoint;
  for (uint32_t index = 0; index < kMaximumEndpoints; ++index) {
    if (!endpoints_[index].occupied) {
      endpoints_[index].occupied = true;
      endpoints_[index].owner = owner;
      endpoints_[index].head = 0;
      endpoints_[index].size = 0;
      endpoints_[index].waiter = 0;
      *endpoint = index;
      return MessageStatus::kOk;
    }
  }
  return MessageStatus::kQueueFull;
}

MessageStatus EndpointTable::Close(EndpointId endpoint, ObjectId owner) {
  if (endpoint >= kMaximumEndpoints || !endpoints_[endpoint].occupied)
    return MessageStatus::kInvalidEndpoint;
  Endpoint& target = endpoints_[endpoint];
  if (target.owner != owner) return MessageStatus::kPermissionDenied;
  target.occupied = false;
  target.owner = 0;
  target.head = 0;
  target.size = 0;
  target.waiter = 0;
  return MessageStatus::kOk;
}

uint32_t EndpointTable::CloseOwned(ObjectId owner) {
  uint32_t closed = 0;
  for (uint32_t endpoint = 0; endpoint < kMaximumEndpoints; ++endpoint) {
    if (endpoints_[endpoint].occupied && endpoints_[endpoint].owner == owner) {
      Close(endpoint, owner);
      ++closed;
    }
  }
  return closed;
}

MessageStatus EndpointTable::Send(EndpointId endpoint, ObjectId sender,
                                  const uint8_t* bytes, uint32_t length) {
  if (endpoint >= kMaximumEndpoints || !endpoints_[endpoint].occupied)
    return MessageStatus::kInvalidEndpoint;
  if (bytes == nullptr || length > kMaximumMessageSize)
    return MessageStatus::kInvalidMessage;
  Endpoint& target = endpoints_[endpoint];
  if (target.size == kMessageQueueCapacity) return MessageStatus::kQueueFull;
  const uint32_t slot = (target.head + target.size) % kMessageQueueCapacity;
  target.queue[slot].sender = sender;
  target.queue[slot].length = length;
  for (uint32_t index = 0; index < length; ++index)
    target.queue[slot].bytes[index] = bytes[index];
  ++target.size;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Receive(EndpointId endpoint, ObjectId receiver,
                                     Message* message) {
  if (endpoint >= kMaximumEndpoints || !endpoints_[endpoint].occupied)
    return MessageStatus::kInvalidEndpoint;
  if (message == nullptr) return MessageStatus::kInvalidMessage;
  Endpoint& source = endpoints_[endpoint];
  if (source.owner != receiver) return MessageStatus::kPermissionDenied;
  if (source.size == 0) return MessageStatus::kQueueEmpty;
  *message = source.queue[source.head];
  source.head = (source.head + 1) % kMessageQueueCapacity;
  --source.size;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Poll(EndpointId endpoint, bool* ready) const {
  if (endpoint >= kMaximumEndpoints || !endpoints_[endpoint].occupied)
    return MessageStatus::kInvalidEndpoint;
  if (ready == nullptr) return MessageStatus::kInvalidMessage;
  *ready = endpoints_[endpoint].size != 0;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Wait(EndpointId endpoint, bool* ready) const {
  return Poll(endpoint, ready);
}

MessageStatus EndpointTable::Wait(EndpointId endpoint, ObjectId waiter,
                                  bool* ready) {
  if (endpoint >= kMaximumEndpoints || !endpoints_[endpoint].occupied)
    return MessageStatus::kInvalidEndpoint;
  if (ready == nullptr || waiter == 0) return MessageStatus::kInvalidMessage;
  Endpoint& target = endpoints_[endpoint];
  *ready = target.size != 0;
  if (!*ready) target.waiter = waiter;
  return MessageStatus::kOk;
}

bool EndpointTable::TakeWaiter(EndpointId endpoint, ObjectId* waiter) {
  if (endpoint >= kMaximumEndpoints || waiter == nullptr ||
      !endpoints_[endpoint].occupied || endpoints_[endpoint].waiter == 0) {
    return false;
  }
  *waiter = endpoints_[endpoint].waiter;
  endpoints_[endpoint].waiter = 0;
  return true;
}

}  // namespace ooos
