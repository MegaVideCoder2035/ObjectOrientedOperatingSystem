#include "ooos/native_messages.h"

namespace ooos {

void NativeMessages::Initialize(const MessageMemory& message_memory,
                                const HandleMemory& handle_memory,
                                const MessageUserCopy& user_copy) {
  endpoints_.Initialize(message_memory, user_copy);
  handles_.Initialize(handle_memory);
}

void NativeMessages::Shutdown() {
  handles_.Shutdown();
  endpoints_.Shutdown();
}

MessageStatus NativeMessages::CreateEndpoint(ObjectId owner,
                                             bool public_endpoint,
                                             Handle* out_handle,
                                             EndpointId* out_endpoint) {
  if (out_handle == nullptr) return MessageStatus::kInvalidMessage;
  HandleTable* table = handles_.GetOrCreate(owner);
  if (table == nullptr) return MessageStatus::kOutOfMemory;
  EndpointId endpoint = 0;
  MessageStatus status =
      endpoints_.Create(owner, public_endpoint, &endpoint);
  if (status != MessageStatus::kOk) return status;
  Handle handle = kInvalidHandle;
  status = table->Add(endpoint, kRightReceive | kRightWait | kRightClose,
                      &handle);
  if (status != MessageStatus::kOk) {
    endpoints_.Close(endpoint, owner);
    return status;
  }
  *out_handle = handle;
  if (out_endpoint != nullptr) *out_endpoint = endpoint;
  return MessageStatus::kOk;
}

MessageStatus NativeMessages::OpenSendHandle(ObjectId requester,
                                             Privilege privilege,
                                             EndpointId endpoint,
                                             Handle* out_handle,
                                             ObjectId* out_owner) {
  if (out_handle == nullptr) return MessageStatus::kInvalidMessage;
  bool public_endpoint = false;
  MessageStatus status = endpoints_.Access(endpoint, &public_endpoint);
  if (status != MessageStatus::kOk) return status;
  if (!public_endpoint && privilege != Privilege::kKernel) {
    return MessageStatus::kPermissionDenied;
  }
  ObjectId owner = 0;
  if (out_owner != nullptr) {
    status = endpoints_.Owner(endpoint, &owner);
    if (status != MessageStatus::kOk) return status;
  }
  HandleTable* table = handles_.GetOrCreate(requester);
  if (table == nullptr) return MessageStatus::kOutOfMemory;
  Handle handle = kInvalidHandle;
  status = table->Add(endpoint, kRightSend | kRightWait | kRightClose, &handle);
  if (status != MessageStatus::kOk) return status;
  *out_handle = handle;
  if (out_owner != nullptr) *out_owner = owner;
  return MessageStatus::kOk;
}

MessageStatus NativeMessages::Send(ObjectId sender, Handle handle,
                                   const uint8_t* bytes, uint32_t length,
                                   WakeList* wakes, bool* blocked) {
  if (blocked != nullptr) *blocked = false;
  HandleTable* table = handles_.Find(sender);
  if (table == nullptr) return MessageStatus::kInvalidHandle;
  EndpointId endpoint = 0;
  MessageStatus status = table->Lookup(handle, kRightSend, &endpoint);
  if (status != MessageStatus::kOk) return status;
  if (length > kMaximumMessageSize) return MessageStatus::kInvalidMessage;
  if (bytes == nullptr && length != 0) return MessageStatus::kInvalidMessage;
  status = endpoints_.Send(endpoint, sender, bytes, length, wakes);
  if (status == MessageStatus::kQueueFull) {
    status = endpoints_.WaitSend(endpoint, sender, bytes, length);
    if (status == MessageStatus::kOk && blocked != nullptr) *blocked = true;
  }
  return status;
}

MessageStatus NativeMessages::Receive(ObjectId receiver, Handle handle,
                                      uint8_t* buffer, uint32_t capacity,
                                      uint32_t* out_length,
                                      ObjectId* out_sender, WakeList* wakes,
                                      bool* blocked,
                                      uint64_t out_sender_address) {
  if (blocked != nullptr) *blocked = false;
  HandleTable* table = handles_.Find(receiver);
  if (table == nullptr) return MessageStatus::kInvalidHandle;
  EndpointId endpoint = 0;
  const MessageStatus status =
      table->Lookup(handle, kRightReceive, &endpoint);
  if (status != MessageStatus::kOk) return status;
  MessageStatus received =
      endpoints_.Receive(endpoint, receiver, buffer, capacity, out_length,
                         out_sender, wakes);
  if (received == MessageStatus::kBufferTooSmall) {
    received = endpoints_.ReceiveFitting(endpoint, receiver, buffer, capacity,
                                          out_length, out_sender, wakes);
  }
  if (received == MessageStatus::kQueueEmpty ||
      received == MessageStatus::kBufferTooSmall) {
    const MessageStatus waiting = endpoints_.WaitReceive(
        endpoint, receiver, reinterpret_cast<uint64_t>(buffer), capacity,
        reinterpret_cast<uint64_t>(out_length), out_sender_address);
    if (waiting != MessageStatus::kOk) return waiting;
    if (blocked != nullptr) *blocked = true;
    return MessageStatus::kOk;
  }
  return received;
}

MessageStatus NativeMessages::Poll(ObjectId requester, Handle handle,
                                   bool* ready) {
  if (ready == nullptr) return MessageStatus::kInvalidMessage;
  HandleTable* table = handles_.Find(requester);
  if (table == nullptr) return MessageStatus::kInvalidHandle;
  EndpointId endpoint = 0;
  const MessageStatus status = table->Lookup(handle, kRightWait, &endpoint);
  if (status != MessageStatus::kOk) return status;
  return endpoints_.Poll(endpoint, ready);
}

MessageStatus NativeMessages::Wait(ObjectId receiver, Handle handle,
                                   bool* ready) {
  if (ready == nullptr) return MessageStatus::kInvalidMessage;
  HandleTable* table = handles_.Find(receiver);
  if (table == nullptr) return MessageStatus::kInvalidHandle;
  EndpointId endpoint = 0;
  const MessageStatus status =
      table->Lookup(handle, kRightWait, &endpoint);
  if (status != MessageStatus::kOk) return status;
  return endpoints_.Wait(endpoint, receiver, ready);
}

MessageStatus NativeMessages::CloseHandle(ObjectId process, Handle handle,
                                          WakeList* wakes) {
  HandleTable* table = handles_.Find(process);
  if (table == nullptr) return MessageStatus::kInvalidHandle;
  EndpointId endpoint = 0;
  HandleRights rights = 0;
  MessageStatus status = table->Close(handle, &endpoint, &rights);
  if (status != MessageStatus::kOk) return status;
  if ((rights & kRightReceive) == 0) return MessageStatus::kOk;
  return endpoints_.Close(endpoint, process, wakes);
}

void NativeMessages::DestroyProcess(ObjectId process, WakeList* wakes) {
  endpoints_.CancelWaiters(process);
  endpoints_.CloseOwned(process, wakes);
  handles_.Destroy(process);
}

}  // namespace ooos
