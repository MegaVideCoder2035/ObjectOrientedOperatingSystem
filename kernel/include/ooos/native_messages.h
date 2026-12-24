#ifndef OOOS_KERNEL_NATIVE_MESSAGES_H_
#define OOOS_KERNEL_NATIVE_MESSAGES_H_

#include <stdint.h>

#include "ooos/handle.h"
#include "ooos/message.h"
#include "ooos/object.h"

namespace ooos {

// Connects per-process handles to the endpoint table. The kernel syscall
// layer calls this class after it validates user pointers. Host tests can call
// the same operations directly. See docs/protocols/native_message_abi.md.
class NativeMessages {
 public:
  NativeMessages() = default;

  void Initialize(const MessageMemory& message_memory,
                  const HandleMemory& handle_memory,
                  const MessageUserCopy& user_copy = MessageUserCopy{nullptr,
                                                                      nullptr,
                                                                      nullptr});
  void Shutdown();

  // Creates an endpoint owned by `owner` and installs its receive handle.
  // `out_endpoint` is optional; the launcher uses it to give another process
  // a send handle to a public endpoint.
  MessageStatus CreateEndpoint(ObjectId owner, bool public_endpoint,
                               Handle* out_handle,
                               EndpointId* out_endpoint = nullptr);

  // Creates a send handle for an open endpoint when the endpoint is public to
  // userspace or the caller has kernel privilege.
  MessageStatus OpenSendHandle(ObjectId requester, Privilege privilege,
                               EndpointId endpoint, Handle* out_handle,
                               ObjectId* out_owner = nullptr);

  // Sends a message. When the sender channel is full, the payload is copied
  // into a pending send record and `*blocked` is set to true. The process
  // must then block. Wakes reports other processes to wake with their result.
  MessageStatus Send(ObjectId sender, Handle handle, const uint8_t* bytes,
                     uint32_t length, WakeList* wakes = nullptr,
                     bool* blocked = nullptr);

  // Receives a message. When no queued message fits in `capacity`, the call
  // records a blocked receiver and sets `*blocked` to true. The kernel writes
  // the message when it wakes the receiver.
  MessageStatus Receive(ObjectId receiver, Handle handle, uint8_t* buffer,
                        uint32_t capacity, uint32_t* out_length,
                        ObjectId* out_sender = nullptr,
                        WakeList* wakes = nullptr, bool* blocked = nullptr,
                        uint64_t out_sender_address = 0);

  MessageStatus Poll(ObjectId requester, Handle handle, bool* ready);
  // Records the reader as a waiter when no message is ready.
  MessageStatus Wait(ObjectId receiver, Handle handle, bool* ready);

  // Closes one handle. Closing a receive handle also closes the endpoint and
  // wakes waiting senders with kEndpointClosed.
  MessageStatus CloseHandle(ObjectId process, Handle handle,
                            WakeList* wakes = nullptr);

  // Releases every endpoint and handle of a process and cancels its waiters.
  void DestroyProcess(ObjectId process, WakeList* wakes = nullptr);

  EndpointTable& Endpoints() { return endpoints_; }
  const EndpointTable& Endpoints() const { return endpoints_; }
  ProcessHandleTables& Handles() { return handles_; }

 private:
  EndpointTable endpoints_;
  ProcessHandleTables handles_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_NATIVE_MESSAGES_H_
