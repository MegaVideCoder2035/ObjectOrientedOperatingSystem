#include "ooos/message.h"

namespace ooos {
namespace {

constexpr uint32_t kSlotMask = 0xFFFFu;
constexpr uint32_t kMaximumGeneration = 0xFFFFu;

uint32_t SlotOf(EndpointId endpoint) { return endpoint & kSlotMask; }
uint32_t GenerationOf(EndpointId endpoint) { return endpoint >> 16; }
EndpointId MakeEndpointId(uint32_t slot, uint32_t generation) {
  return slot | (generation << 16);
}

}  // namespace

uint64_t EndpointTable::ChargeFor(uint32_t length) const {
  static_assert(sizeof(MessageNode) == kMessageNodeOverhead,
                "message node header size must match the public constant");
  return sizeof(MessageNode) + length;
}

void EndpointTable::Initialize(const MessageMemory& memory,
                               const MessageUserCopy& copy) {
  memory_ = memory;
  copy_ = copy;
  for (uint32_t index = 0; index < kMaximumEndpoints; ++index) {
    Endpoint& endpoint = endpoints_[index];
    endpoint.occupied = false;
    endpoint.public_endpoint = false;
    endpoint.generation = 0;
    endpoint.owner = 0;
    endpoint.channels = nullptr;
    endpoint.channel_capacity = 0;
    endpoint.channel_count = 0;
    endpoint.receive_cursor = 0;
    endpoint.message_count = 0;
    endpoint.bytes = 0;
    endpoint.waiter = ReceiverWaiter{};
    endpoint.send_waiters = nullptr;
    endpoint.send_waiters_tail = nullptr;
  }
}

void EndpointTable::Shutdown() {
  for (uint32_t index = 0; index < kMaximumEndpoints; ++index) {
    Endpoint& endpoint = endpoints_[index];
    if (endpoint.occupied) ReleaseEndpoint(&endpoint, 0, nullptr);
    endpoint.generation = 0;
  }
  memory_ = MessageMemory{nullptr, nullptr, nullptr};
  copy_ = MessageUserCopy{nullptr, nullptr, nullptr};
}

void EndpointTable::ReleaseEndpoint(Endpoint* endpoint, ObjectId closing_owner,
                                    WakeList* wakes) {
  for (uint32_t channel_index = 0; channel_index < endpoint->channel_count;
       ++channel_index) {
    MessageNode* node = endpoint->channels[channel_index].head;
    while (node != nullptr) {
      MessageNode* next = node->next;
      const uint64_t size = sizeof(MessageNode) + node->length;
      if (memory_.free != nullptr) memory_.free(memory_.context, node, size);
      node = next;
    }
  }
  if (endpoint->channels != nullptr && memory_.free != nullptr) {
    memory_.free(memory_.context, endpoint->channels,
                 static_cast<uint64_t>(endpoint->channel_capacity) *
                     sizeof(Channel));
  }
  SendWaiter* waiter = endpoint->send_waiters;
  while (waiter != nullptr) {
    SendWaiter* next = waiter->next;
    if (waiter->node != nullptr && memory_.free != nullptr) {
      memory_.free(memory_.context, waiter->node,
                   sizeof(MessageNode) + waiter->node->length);
    }
    if (wakes != nullptr && waiter->sender != closing_owner) {
      wakes->Add(waiter->sender, MessageStatus::kEndpointClosed);
    }
    if (memory_.free != nullptr) {
      memory_.free(memory_.context, waiter, sizeof(SendWaiter));
    }
    waiter = next;
  }
  if (wakes != nullptr && endpoint->waiter.receiver != 0 &&
      endpoint->waiter.receiver != closing_owner) {
    wakes->Add(endpoint->waiter.receiver, MessageStatus::kEndpointClosed);
  }
  endpoint->occupied = false;
  endpoint->public_endpoint = false;
  endpoint->owner = 0;
  endpoint->channels = nullptr;
  endpoint->channel_capacity = 0;
  endpoint->channel_count = 0;
  endpoint->receive_cursor = 0;
  endpoint->message_count = 0;
  endpoint->bytes = 0;
  endpoint->waiter = ReceiverWaiter{};
  endpoint->send_waiters = nullptr;
  endpoint->send_waiters_tail = nullptr;
}

MessageStatus EndpointTable::Resolve(EndpointId endpoint, Endpoint** out) {
  const uint32_t slot = SlotOf(endpoint);
  const uint32_t generation = GenerationOf(endpoint);
  if (slot >= kMaximumEndpoints || generation == 0) {
    return MessageStatus::kInvalidEndpoint;
  }
  Endpoint& target = endpoints_[slot];
  if (target.generation == 0 || generation > target.generation) {
    return MessageStatus::kInvalidEndpoint;
  }
  if (!target.occupied || generation != target.generation) {
    return MessageStatus::kEndpointClosed;
  }
  *out = &target;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Resolve(EndpointId endpoint,
                                     const Endpoint** out) const {
  const uint32_t slot = SlotOf(endpoint);
  const uint32_t generation = GenerationOf(endpoint);
  if (slot >= kMaximumEndpoints || generation == 0) {
    return MessageStatus::kInvalidEndpoint;
  }
  const Endpoint& target = endpoints_[slot];
  if (target.generation == 0 || generation > target.generation) {
    return MessageStatus::kInvalidEndpoint;
  }
  if (!target.occupied || generation != target.generation) {
    return MessageStatus::kEndpointClosed;
  }
  *out = &target;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Create(ObjectId owner, bool public_endpoint,
                                    EndpointId* endpoint) {
  if (endpoint == nullptr || owner == 0) return MessageStatus::kInvalidMessage;
  for (uint32_t index = 0; index < kMaximumEndpoints; ++index) {
    Endpoint& target = endpoints_[index];
    if (target.occupied) continue;
    if (target.generation >= kMaximumGeneration) continue;
    ++target.generation;
    target.occupied = true;
    target.public_endpoint = public_endpoint;
    target.owner = owner;
    target.channels = nullptr;
    target.channel_capacity = 0;
    target.channel_count = 0;
    target.receive_cursor = 0;
    target.message_count = 0;
    target.bytes = 0;
    target.waiter = ReceiverWaiter{};
    target.send_waiters = nullptr;
    target.send_waiters_tail = nullptr;
    *endpoint = MakeEndpointId(index, target.generation);
    return MessageStatus::kOk;
  }
  return MessageStatus::kQueueFull;
}

MessageStatus EndpointTable::Close(EndpointId endpoint, ObjectId owner,
                                   WakeList* wakes) {
  Endpoint* target = nullptr;
  const MessageStatus status = Resolve(endpoint, &target);
  if (status != MessageStatus::kOk) return status;
  if (target->owner != owner) return MessageStatus::kPermissionDenied;
  ReleaseEndpoint(target, owner, wakes);
  return MessageStatus::kOk;
}

uint32_t EndpointTable::CloseOwned(ObjectId owner, WakeList* wakes) {
  uint32_t closed = 0;
  for (uint32_t index = 0; index < kMaximumEndpoints; ++index) {
    if (endpoints_[index].occupied && endpoints_[index].owner == owner) {
      ReleaseEndpoint(&endpoints_[index], owner, wakes);
      ++closed;
    }
  }
  return closed;
}

MessageStatus EndpointTable::EnsureChannelCapacity(Endpoint* endpoint,
                                                   uint32_t needed) {
  if (needed <= endpoint->channel_capacity) return MessageStatus::kOk;
  if (memory_.allocate == nullptr) return MessageStatus::kOutOfMemory;
  uint32_t capacity =
      endpoint->channel_capacity == 0 ? 4 : endpoint->channel_capacity;
  while (capacity < needed) {
    if (capacity > 0x7FFFFFFFu) return MessageStatus::kOutOfMemory;
    capacity *= 2;
  }
  Channel* channels = static_cast<Channel*>(
      memory_.allocate(memory_.context,
                       static_cast<uint64_t>(capacity) * sizeof(Channel)));
  if (channels == nullptr) return MessageStatus::kOutOfMemory;
  for (uint32_t index = 0; index < endpoint->channel_count; ++index) {
    channels[index] = endpoint->channels[index];
  }
  for (uint32_t index = endpoint->channel_count; index < capacity; ++index) {
    channels[index] = Channel{0, nullptr, nullptr, 0};
  }
  if (endpoint->channels != nullptr && memory_.free != nullptr) {
    memory_.free(memory_.context, endpoint->channels,
                 static_cast<uint64_t>(endpoint->channel_capacity) *
                     sizeof(Channel));
  }
  endpoint->channels = channels;
  endpoint->channel_capacity = capacity;
  return MessageStatus::kOk;
}

bool EndpointTable::SenderChannelHasRoom(const Endpoint* endpoint,
                                         ObjectId sender,
                                         uint64_t charge) const {
  if (endpoint->bytes + charge > kEndpointBufferBytes) return false;
  for (uint32_t index = 0; index < endpoint->channel_count; ++index) {
    if (endpoint->channels[index].sender == sender) {
      return endpoint->channels[index].bytes + charge <= kSenderChannelBytes;
    }
  }
  return charge <= kSenderChannelBytes;
}

MessageStatus EndpointTable::InsertNode(Endpoint* endpoint, ObjectId sender,
                                        MessageNode* node, uint64_t charge) {
  uint32_t channel_index = endpoint->channel_count;
  for (uint32_t index = 0; index < endpoint->channel_count; ++index) {
    if (endpoint->channels[index].sender == sender) {
      channel_index = index;
      break;
    }
  }
  if (channel_index == endpoint->channel_count) {
    const MessageStatus grown =
        EnsureChannelCapacity(endpoint, endpoint->channel_count + 1);
    if (grown != MessageStatus::kOk) return grown;
    Channel& channel = endpoint->channels[channel_index];
    channel.sender = sender;
    channel.head = nullptr;
    channel.tail = nullptr;
    channel.bytes = 0;
    ++endpoint->channel_count;
  }
  Channel& channel = endpoint->channels[channel_index];
  node->next = nullptr;
  if (channel.tail == nullptr) {
    channel.head = node;
  } else {
    channel.tail->next = node;
  }
  channel.tail = node;
  channel.bytes += charge;
  endpoint->bytes += charge;
  ++endpoint->message_count;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Send(EndpointId endpoint, ObjectId sender,
                                  const uint8_t* bytes, uint32_t length,
                                  WakeList* wakes) {
  Endpoint* target = nullptr;
  const MessageStatus resolved = Resolve(endpoint, &target);
  if (resolved != MessageStatus::kOk) return resolved;
  if (bytes == nullptr && length != 0) return MessageStatus::kInvalidMessage;
  if (length > kMaximumMessageSize) return MessageStatus::kInvalidMessage;
  if (sender == 0) return MessageStatus::kInvalidMessage;

  const uint64_t charge = ChargeFor(length);
  if (!SenderChannelHasRoom(target, sender, charge)) {
    return MessageStatus::kQueueFull;
  }
  if (memory_.allocate == nullptr) return MessageStatus::kOutOfMemory;
  MessageNode* node = static_cast<MessageNode*>(
      memory_.allocate(memory_.context, sizeof(MessageNode) + length));
  if (node == nullptr) return MessageStatus::kOutOfMemory;
  node->next = nullptr;
  node->length = length;
  uint8_t* payload = reinterpret_cast<uint8_t*>(node + 1);
  for (uint32_t index = 0; index < length; ++index) {
    payload[index] = bytes[index];
  }
  const MessageStatus inserted = InsertNode(target, sender, node, charge);
  if (inserted != MessageStatus::kOk) {
    if (memory_.free != nullptr) {
      memory_.free(memory_.context, node, sizeof(MessageNode) + length);
    }
    return inserted;
  }
  DeliverToReceiverWaiter(target, wakes);
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::WaitSend(EndpointId endpoint, ObjectId sender,
                                      const uint8_t* bytes, uint32_t length) {
  Endpoint* target = nullptr;
  const MessageStatus resolved = Resolve(endpoint, &target);
  if (resolved != MessageStatus::kOk) return resolved;
  if (bytes == nullptr && length != 0) return MessageStatus::kInvalidMessage;
  if (length > kMaximumMessageSize) return MessageStatus::kInvalidMessage;
  if (sender == 0) return MessageStatus::kInvalidMessage;
  for (SendWaiter* existing = target->send_waiters; existing != nullptr;
       existing = existing->next) {
    if (existing->sender == sender) return MessageStatus::kInvalidMessage;
  }
  if (memory_.allocate == nullptr) return MessageStatus::kOutOfMemory;
  MessageNode* node = static_cast<MessageNode*>(
      memory_.allocate(memory_.context, sizeof(MessageNode) + length));
  if (node == nullptr) return MessageStatus::kOutOfMemory;
  node->next = nullptr;
  node->length = length;
  uint8_t* payload = reinterpret_cast<uint8_t*>(node + 1);
  for (uint32_t index = 0; index < length; ++index) {
    payload[index] = bytes[index];
  }
  SendWaiter* waiter =
      static_cast<SendWaiter*>(memory_.allocate(memory_.context,
                                                sizeof(SendWaiter)));
  if (waiter == nullptr) {
    if (memory_.free != nullptr) {
      memory_.free(memory_.context, node, sizeof(MessageNode) + length);
    }
    return MessageStatus::kOutOfMemory;
  }
  waiter->sender = sender;
  waiter->node = node;
  waiter->charge = ChargeFor(length);
  waiter->next = nullptr;
  if (target->send_waiters_tail == nullptr) {
    target->send_waiters = waiter;
    target->send_waiters_tail = waiter;
  } else {
    target->send_waiters_tail->next = waiter;
    target->send_waiters_tail = waiter;
  }
  return MessageStatus::kOk;
}

void EndpointTable::ConsumeHead(Endpoint* endpoint, uint32_t channel_index) {
  Channel& channel = endpoint->channels[channel_index];
  MessageNode* node = channel.head;
  channel.head = node->next;
  if (channel.head == nullptr) channel.tail = nullptr;
  const uint64_t charge = ChargeFor(node->length);
  channel.bytes -= charge;
  endpoint->bytes -= charge;
  --endpoint->message_count;
  if (memory_.free != nullptr) {
    memory_.free(memory_.context, node, sizeof(MessageNode) + node->length);
  }
  if (channel.head == nullptr) {
    RemoveChannel(endpoint, channel_index);
    if (endpoint->channel_count == 0) {
      endpoint->receive_cursor = 0;
    } else if (endpoint->receive_cursor >= endpoint->channel_count) {
      endpoint->receive_cursor = 0;
    }
  } else {
    endpoint->receive_cursor = (channel_index + 1) % endpoint->channel_count;
  }
}

MessageStatus EndpointTable::Receive(EndpointId endpoint, ObjectId receiver,
                                     uint8_t* buffer, uint32_t capacity,
                                     uint32_t* out_length,
                                     ObjectId* out_sender, WakeList* wakes) {
  Endpoint* target = nullptr;
  const MessageStatus resolved = Resolve(endpoint, &target);
  if (resolved != MessageStatus::kOk) return resolved;
  if (target->owner != receiver) return MessageStatus::kPermissionDenied;
  if (out_length == nullptr) return MessageStatus::kInvalidMessage;
  if (buffer == nullptr && capacity != 0) return MessageStatus::kInvalidMessage;
  if (target->message_count == 0) return MessageStatus::kQueueEmpty;

  uint32_t selected = target->channel_count;
  for (uint32_t offset = 0; offset < target->channel_count; ++offset) {
    const uint32_t index =
        (target->receive_cursor + offset) % target->channel_count;
    if (target->channels[index].head != nullptr) {
      selected = index;
      break;
    }
  }
  if (selected == target->channel_count) return MessageStatus::kQueueEmpty;
  Channel& channel = target->channels[selected];
  MessageNode* node = channel.head;
  if (node->length > capacity) return MessageStatus::kBufferTooSmall;
  const ObjectId sender = channel.sender;
  if (node->length > 0) {
    const uint8_t* payload = reinterpret_cast<const uint8_t*>(node + 1);
    for (uint32_t index = 0; index < node->length; ++index) {
      buffer[index] = payload[index];
    }
  }
  *out_length = node->length;
  if (out_sender != nullptr) *out_sender = sender;
  ConsumeHead(target, selected);
  PromoteWaitingSenders(target, wakes);
  return MessageStatus::kOk;
}

bool EndpointTable::FindFittingChannel(const Endpoint* endpoint,
                                       uint32_t capacity,
                                       uint32_t* out_index) const {
  for (uint32_t offset = 0; offset < endpoint->channel_count; ++offset) {
    const uint32_t index =
        (endpoint->receive_cursor + offset) % endpoint->channel_count;
    const MessageNode* node = endpoint->channels[index].head;
    if (node != nullptr && node->length <= capacity) {
      *out_index = index;
      return true;
    }
  }
  return false;
}

MessageStatus EndpointTable::ReceiveFitting(EndpointId endpoint,
                                            ObjectId receiver, uint8_t* buffer,
                                            uint32_t capacity,
                                            uint32_t* out_length,
                                            ObjectId* out_sender,
                                            WakeList* wakes) {
  Endpoint* target = nullptr;
  const MessageStatus resolved = Resolve(endpoint, &target);
  if (resolved != MessageStatus::kOk) return resolved;
  if (target->owner != receiver) return MessageStatus::kPermissionDenied;
  if (out_length == nullptr) return MessageStatus::kInvalidMessage;
  if (buffer == nullptr && capacity != 0) return MessageStatus::kInvalidMessage;
  if (target->message_count == 0) return MessageStatus::kQueueEmpty;
  uint32_t selected = 0;
  if (!FindFittingChannel(target, capacity, &selected)) {
    return MessageStatus::kBufferTooSmall;
  }
  Channel& channel = target->channels[selected];
  MessageNode* node = channel.head;
  const ObjectId sender = channel.sender;
  if (node->length > 0) {
    const uint8_t* payload = reinterpret_cast<const uint8_t*>(node + 1);
    for (uint32_t index = 0; index < node->length; ++index) {
      buffer[index] = payload[index];
    }
  }
  *out_length = node->length;
  if (out_sender != nullptr) *out_sender = sender;
  ConsumeHead(target, selected);
  PromoteWaitingSenders(target, wakes);
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::WaitReceive(EndpointId endpoint,
                                         ObjectId receiver,
                                         uint64_t buffer_address,
                                         uint32_t capacity,
                                         uint64_t out_length_address,
                                         uint64_t out_sender_address) {
  Endpoint* target = nullptr;
  const MessageStatus resolved = Resolve(endpoint, &target);
  if (resolved != MessageStatus::kOk) return resolved;
  if (target->owner != receiver) return MessageStatus::kPermissionDenied;
  if (out_length_address == 0) return MessageStatus::kInvalidMessage;
  if (buffer_address == 0 && capacity != 0) {
    return MessageStatus::kInvalidMessage;
  }
  if (target->waiter.receiver != 0) return MessageStatus::kInvalidMessage;
  target->waiter.receiver = receiver;
  target->waiter.receive_blocked = true;
  target->waiter.buffer = buffer_address;
  target->waiter.capacity = capacity;
  target->waiter.out_length = out_length_address;
  target->waiter.out_sender = out_sender_address;
  return MessageStatus::kOk;
}

void EndpointTable::DeliverToReceiverWaiter(Endpoint* endpoint,
                                            WakeList* wakes) {
  ReceiverWaiter& waiter = endpoint->waiter;
  if (waiter.receiver == 0) return;
  if (!waiter.receive_blocked) {
    const ObjectId reader = waiter.receiver;
    endpoint->waiter = ReceiverWaiter{};
    if (wakes != nullptr) wakes->Add(reader, MessageStatus::kOk);
    return;
  }
  uint32_t selected = 0;
  if (!FindFittingChannel(endpoint, waiter.capacity, &selected)) return;
  Channel& channel = endpoint->channels[selected];
  MessageNode* node = channel.head;
  const uint32_t length = node->length;
  bool copied = true;
  if (length != 0) {
    copied = copy_.write_bytes != nullptr &&
             copy_.write_bytes(copy_.context, waiter.receiver, waiter.buffer,
                               reinterpret_cast<const uint8_t*>(node + 1),
                               length);
  }
  if (copied) {
    copied = copy_.write_u32 != nullptr &&
             copy_.write_u32(copy_.context, waiter.receiver,
                             waiter.out_length, length);
  }
  if (copied && waiter.out_sender != 0) {
    const ObjectId sender = channel.sender;
    copied = copy_.write_bytes != nullptr &&
             copy_.write_bytes(
                 copy_.context, waiter.receiver, waiter.out_sender,
                 reinterpret_cast<const uint8_t*>(&sender), sizeof(sender));
  }
  const ObjectId receiver = waiter.receiver;
  if (!copied) {
    endpoint->waiter = ReceiverWaiter{};
    if (wakes != nullptr) {
      wakes->Add(receiver, MessageStatus::kPermissionDenied);
    }
    return;
  }
  ConsumeHead(endpoint, selected);
  endpoint->waiter = ReceiverWaiter{};
  if (wakes != nullptr) wakes->Add(receiver, MessageStatus::kOk);
  PromoteWaitingSenders(endpoint, wakes);
}

void EndpointTable::PromoteWaitingSenders(Endpoint* endpoint,
                                          WakeList* wakes) {
  bool progressed = true;
  while (progressed) {
    progressed = false;
    SendWaiter* previous = nullptr;
    SendWaiter* waiter = endpoint->send_waiters;
    while (waiter != nullptr) {
      if (!SenderChannelHasRoom(endpoint, waiter->sender, waiter->charge)) {
        previous = waiter;
        waiter = waiter->next;
        continue;
      }
      const MessageStatus inserted =
          InsertNode(endpoint, waiter->sender, waiter->node, waiter->charge);
      if (inserted != MessageStatus::kOk) {
        previous = waiter;
        waiter = waiter->next;
        continue;
      }
      const ObjectId sender = waiter->sender;
      SendWaiter* next = waiter->next;
      if (previous == nullptr) {
        endpoint->send_waiters = next;
      } else {
        previous->next = next;
      }
      if (endpoint->send_waiters_tail == waiter) {
        endpoint->send_waiters_tail = previous;
      }
      if (memory_.free != nullptr) {
        memory_.free(memory_.context, waiter, sizeof(SendWaiter));
      }
      if (wakes != nullptr) wakes->Add(sender, MessageStatus::kOk);
      progressed = true;
      break;
    }
  }
}

void EndpointTable::RemoveChannel(Endpoint* endpoint, uint32_t index) {
  for (uint32_t move = index + 1; move < endpoint->channel_count; ++move) {
    endpoint->channels[move - 1] = endpoint->channels[move];
  }
  --endpoint->channel_count;
  endpoint->channels[endpoint->channel_count] =
      Channel{0, nullptr, nullptr, 0};
  if (index < endpoint->receive_cursor) {
    --endpoint->receive_cursor;
  }
}

MessageStatus EndpointTable::Poll(EndpointId endpoint, bool* ready) const {
  if (ready == nullptr) return MessageStatus::kInvalidMessage;
  const Endpoint* target = nullptr;
  const MessageStatus status = Resolve(endpoint, &target);
  if (status != MessageStatus::kOk) return status;
  *ready = target->message_count != 0;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Access(EndpointId endpoint,
                                    bool* public_endpoint) const {
  if (public_endpoint == nullptr) return MessageStatus::kInvalidMessage;
  const Endpoint* target = nullptr;
  const MessageStatus status = Resolve(endpoint, &target);
  if (status != MessageStatus::kOk) return status;
  *public_endpoint = target->public_endpoint;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Owner(EndpointId endpoint, ObjectId* owner) const {
  if (owner == nullptr) return MessageStatus::kInvalidMessage;
  const Endpoint* target = nullptr;
  const MessageStatus status = Resolve(endpoint, &target);
  if (status != MessageStatus::kOk) return status;
  *owner = target->owner;
  return MessageStatus::kOk;
}

MessageStatus EndpointTable::Wait(EndpointId endpoint, ObjectId receiver,
                                  bool* ready) {
  if (ready == nullptr || receiver == 0) return MessageStatus::kInvalidMessage;
  Endpoint* target = nullptr;
  const MessageStatus status = Resolve(endpoint, &target);
  if (status != MessageStatus::kOk) return status;
  if (target->owner != receiver) return MessageStatus::kPermissionDenied;
  *ready = target->message_count != 0;
  if (!*ready) {
    if (target->waiter.receiver != 0) return MessageStatus::kInvalidMessage;
    target->waiter = ReceiverWaiter{receiver, false, 0, 0, 0, 0};
  }
  return MessageStatus::kOk;
}

uint32_t EndpointTable::CancelWaiters(ObjectId process) {
  uint32_t removed = 0;
  for (uint32_t index = 0; index < kMaximumEndpoints; ++index) {
    Endpoint& endpoint = endpoints_[index];
    if (!endpoint.occupied) continue;
    SendWaiter* previous = nullptr;
    SendWaiter* waiter = endpoint.send_waiters;
    while (waiter != nullptr) {
      SendWaiter* next = waiter->next;
      if (waiter->sender == process) {
        if (waiter->node != nullptr && memory_.free != nullptr) {
          memory_.free(memory_.context, waiter->node,
                       sizeof(MessageNode) + waiter->node->length);
        }
        if (previous == nullptr) {
          endpoint.send_waiters = next;
        } else {
          previous->next = next;
        }
        if (endpoint.send_waiters_tail == waiter) {
          endpoint.send_waiters_tail = previous;
        }
        if (memory_.free != nullptr) {
          memory_.free(memory_.context, waiter, sizeof(SendWaiter));
        }
        ++removed;
      } else {
        previous = waiter;
      }
      waiter = next;
    }
    if (endpoint.waiter.receiver == process) {
      endpoint.waiter = ReceiverWaiter{};
      ++removed;
    }
  }
  return removed;
}

}  // namespace ooos
