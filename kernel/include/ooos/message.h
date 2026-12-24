#ifndef OOOS_KERNEL_MESSAGE_H_
#define OOOS_KERNEL_MESSAGE_H_

#include <stdint.h>

#include "ooos/object.h"

namespace ooos {

// Endpoint identifiers encode a slot and a slot generation. The low 16 bits
// hold the slot index. The upper 16 bits hold the generation. A stale
// identifier therefore cannot refer to a later endpoint that reuses the slot.
using EndpointId = uint32_t;

// Space reserved for one sender channel. Queue accounting charges the
// per-message node header plus the payload, so the maximum payload leaves room
// for that header inside one sender channel.
constexpr uint32_t kSenderChannelBytes = 64u * 1024u;
constexpr uint32_t kMessageNodeOverhead = 16u;
constexpr uint32_t kMaximumMessageSize =
    kSenderChannelBytes - kMessageNodeOverhead;
// Maximum total queued message storage for one endpoint.
constexpr uint64_t kEndpointBufferBytes = 64ull * 1024ull * 1024ull;

enum class MessageStatus {
  kOk,
  kInvalidEndpoint,
  kInvalidMessage,
  kQueueFull,
  kQueueEmpty,
  kBufferTooSmall,
  kPermissionDenied,
  // Handle errors. Handle numbers are never reused, so an allocated handle
  // that was closed is reported separately from a never-allocated handle.
  kInvalidHandle,
  kClosedHandle,
  kEndpointClosed,
  kInvalidSyscallNumber,
  kOutOfMemory,
};

// Memory callbacks for dynamic message storage. The kernel supplies
// KernelAllocate and KernelFree; host tests supply their own.
struct MessageMemory {
  void* context;
  void* (*allocate)(void* context, uint64_t size);
  void (*free)(void* context, void* memory, uint64_t size);
};

// One process wakeup with the status the blocked syscall returns.
struct MessageWake {
  ObjectId process;
  MessageStatus status;
};

// Wakes produced by one message operation. The kernel wakes each process in
// this list and stores the status in its saved syscall result. The list is
// fixed size because one endpoint has at most one reader and one waiter per
// sender process.
class WakeList {
 public:
  static constexpr uint32_t kMaximumEvents = 32;

  WakeList() : count_(0) {}

  // Returns false when the event was not stored. A full list sets
  // Overflowed() so callers never silently lose a wakeup.
  bool Add(ObjectId process, MessageStatus status) {
    if (process == 0) return false;
    if (count_ >= kMaximumEvents) {
      overflowed_ = true;
      return false;
    }
    events_[count_].process = process;
    events_[count_].status = status;
    ++count_;
    return true;
  }
  uint32_t Count() const { return count_; }
  bool Overflowed() const { return overflowed_; }
  const MessageWake& At(uint32_t index) const { return events_[index]; }

 private:
  MessageWake events_[kMaximumEvents];
  uint32_t count_;
  bool overflowed_ = false;
};

// Writes into a receiver's user buffer when a blocked Receive completes. The
// kernel adapter switches to the receiver address space. Host tests write
// directly to the buffer.
struct MessageUserCopy {
  void* context;
  bool (*write_bytes)(void* context, ObjectId process, uint64_t address,
                      const uint8_t* bytes, uint32_t length);
  bool (*write_u32)(void* context, ObjectId process, uint64_t address,
                    uint32_t value);
};

// Endpoint table. Each endpoint holds one channel per sender. Space is
// reserved per sender up to kSenderChannelBytes, and the endpoint total is
// capped at kEndpointBufferBytes. Messages are copied into dynamic storage.
class EndpointTable {
 public:
  static constexpr uint32_t kMaximumEndpoints = 16;

  // Left trivially constructible so it can live in kernel BSS. Initialize()
  // must be called before use.
  EndpointTable() = default;

  void Initialize(const MessageMemory& memory,
                  const MessageUserCopy& copy = MessageUserCopy{nullptr,
                                                                 nullptr,
                                                                 nullptr});
  void Shutdown();

  MessageStatus Create(ObjectId owner, bool public_endpoint,
                       EndpointId* endpoint);
  // Closes the endpoint, frees queued messages, wakes waiting senders with
  // kEndpointClosed, and wakes a blocked reader.
  MessageStatus Close(EndpointId endpoint, ObjectId owner,
                      WakeList* wakes = nullptr);
  uint32_t CloseOwned(ObjectId owner, WakeList* wakes = nullptr);

  // Non-blocking send. Returns kQueueFull when the sender channel is full.
  // A successful send can wake a waiting reader and can promote blocked
  // senders after the reader consumes a message.
  MessageStatus Send(EndpointId endpoint, ObjectId sender,
                     const uint8_t* bytes, uint32_t length,
                     WakeList* wakes = nullptr);
  // Records a blocked sender with its payload copied. Use after Send returns
  // kQueueFull.
  MessageStatus WaitSend(EndpointId endpoint, ObjectId sender,
                         const uint8_t* bytes, uint32_t length);
  // Non-blocking receive of the next message in round-robin order. Returns
  // kBufferTooSmall without consuming the message when it does not fit.
  MessageStatus Receive(EndpointId endpoint, ObjectId receiver, uint8_t* buffer,
                        uint32_t capacity, uint32_t* out_length,
                        ObjectId* out_sender = nullptr,
                        WakeList* wakes = nullptr);
  // Non-blocking receive of the first queued message in round-robin order
  // that fits in `capacity`.
  MessageStatus ReceiveFitting(EndpointId endpoint, ObjectId receiver,
                               uint8_t* buffer, uint32_t capacity,
                               uint32_t* out_length,
                               ObjectId* out_sender = nullptr,
                               WakeList* wakes = nullptr);
  // Records a blocked receiver. When a fitting message is ready, the copy
  // callback writes into the saved buffer and the receiver wakes with kOk.
  MessageStatus WaitReceive(EndpointId endpoint, ObjectId receiver,
                            uint64_t buffer_address, uint32_t capacity,
                            uint64_t out_length_address,
                            uint64_t out_sender_address = 0);
  MessageStatus Poll(EndpointId endpoint, bool* ready) const;
  // Checks that the endpoint is open and reports whether it is public to
  // userspace. Used when a process opens a send handle.
  MessageStatus Access(EndpointId endpoint, bool* public_endpoint) const;
  // Returns the process that owns an open endpoint.
  MessageStatus Owner(EndpointId endpoint, ObjectId* owner) const;

  // Wait records the single reader when no message is ready.
  MessageStatus Wait(EndpointId endpoint, ObjectId receiver, bool* ready);
  // Removes waiters owned by `process` from every endpoint (process exit).
  uint32_t CancelWaiters(ObjectId process);

 private:
  struct MessageNode {
    MessageNode* next;
    uint32_t length;
    // Payload bytes follow this header.
  };

  struct Channel {
    ObjectId sender;
    MessageNode* head;
    MessageNode* tail;
    uint64_t bytes;
  };

  struct SendWaiter {
    ObjectId sender;
    MessageNode* node;
    uint64_t charge;
    SendWaiter* next;
  };

  struct ReceiverWaiter {
    ObjectId receiver;
    bool receive_blocked;
    uint64_t buffer;
    uint32_t capacity;
    uint64_t out_length;
    uint64_t out_sender;
  };

  struct Endpoint {
    bool occupied;
    bool public_endpoint;
    uint32_t generation;
    ObjectId owner;
    Channel* channels;
    uint32_t channel_capacity;
    uint32_t channel_count;
    uint32_t receive_cursor;
    uint32_t message_count;
    uint64_t bytes;
    ReceiverWaiter waiter;
    SendWaiter* send_waiters;
    SendWaiter* send_waiters_tail;
  };

  MessageStatus Resolve(EndpointId endpoint, Endpoint** out);
  MessageStatus Resolve(EndpointId endpoint, const Endpoint** out) const;
  void ReleaseEndpoint(Endpoint* endpoint, ObjectId closing_owner,
                       WakeList* wakes);
  void RemoveChannel(Endpoint* endpoint, uint32_t index);
  MessageStatus EnsureChannelCapacity(Endpoint* endpoint, uint32_t needed);
  uint64_t ChargeFor(uint32_t length) const;
  bool SenderChannelHasRoom(const Endpoint* endpoint, ObjectId sender,
                            uint64_t charge) const;
  MessageStatus InsertNode(Endpoint* endpoint, ObjectId sender,
                           MessageNode* node, uint64_t charge);
  void DeliverToReceiverWaiter(Endpoint* endpoint, WakeList* wakes);
  void PromoteWaitingSenders(Endpoint* endpoint, WakeList* wakes);
  void ConsumeHead(Endpoint* endpoint, uint32_t channel_index);
  bool FindFittingChannel(const Endpoint* endpoint, uint32_t capacity,
                          uint32_t* out_index) const;
  void RemoveSendWaiter(Endpoint* endpoint, SendWaiter* previous,
                        SendWaiter* waiter);

  Endpoint endpoints_[kMaximumEndpoints];
  MessageMemory memory_;
  MessageUserCopy copy_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_MESSAGE_H_
