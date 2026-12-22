#include <cstdint>
#include <cstdlib>

#include "ooos/native_messages.h"
#include "test_harness.h"

namespace {

using ooos::EndpointId;
using ooos::Handle;
using ooos::HandleMemory;
using ooos::MessageMemory;
using ooos::MessageStatus;
using ooos::MessageUserCopy;
using ooos::NativeMessages;
using ooos::ObjectId;
using ooos::Privilege;
using ooos::WakeList;

struct TestAllocator {
  uint32_t allocations;
  uint32_t frees;
  bool fail;
};

void* TestAllocate(void* context, uint64_t size) {
  TestAllocator* allocator = static_cast<TestAllocator*>(context);
  if (allocator->fail) return nullptr;
  void* memory = std::malloc(static_cast<size_t>(size));
  if (memory == nullptr) return nullptr;
  ++allocator->allocations;
  return memory;
}

void TestFree(void* context, void* memory, uint64_t size) {
  (void)size;
  TestAllocator* allocator = static_cast<TestAllocator*>(context);
  ++allocator->frees;
  std::free(memory);
}

struct TestCopy {
  bool fail;
};

bool CopyBytes(void* context, ObjectId process, uint64_t address,
               const uint8_t* bytes, uint32_t length) {
  (void)process;
  TestCopy* copy = static_cast<TestCopy*>(context);
  if (copy->fail) return false;
  uint8_t* destination = reinterpret_cast<uint8_t*>(
      static_cast<uintptr_t>(address));
  for (uint32_t index = 0; index < length; ++index) {
    destination[index] = bytes[index];
  }
  return true;
}

bool CopyU32(void* context, ObjectId process, uint64_t address,
             uint32_t value) {
  (void)process;
  TestCopy* copy = static_cast<TestCopy*>(context);
  if (copy->fail) return false;
  *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(address)) = value;
  return true;
}

void Initialize(NativeMessages* messages, TestAllocator* allocator) {
  messages->Initialize(MessageMemory{allocator, TestAllocate, TestFree},
                       HandleMemory{allocator, TestAllocate, TestFree});
}

void InitializeWithCopy(NativeMessages* messages, TestAllocator* allocator,
                        TestCopy* copy) {
  const MessageUserCopy user_copy{copy, CopyBytes, CopyU32};
  messages->Initialize(MessageMemory{allocator, TestAllocate, TestFree},
                       HandleMemory{allocator, TestAllocate, TestFree},
                       user_copy);
}

int EndpointAndAccessRights() {
  TestAllocator allocator{0, 0, false};
  NativeMessages messages;
  Initialize(&messages, &allocator);

  // A private endpoint rejects a user-level sender handle request.
  Handle receive_handle = 0xFFFFFFFFu;
  EndpointId endpoint = 0;
  OOOS_CHECK(messages.CreateEndpoint(1, false, nullptr, &endpoint) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(messages.CreateEndpoint(1, false, &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(receive_handle == 0 && endpoint != 0);

  Handle kernel_send = 0xFFFFFFFFu;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &kernel_send) ==
             MessageStatus::kPermissionDenied);
  OOOS_CHECK(messages.OpenSendHandle(3, Privilege::kKernel, endpoint,
                                     &kernel_send) ==
             MessageStatus::kOk);

  // A public endpoint lets a user process open a send handle.
  Handle public_receive = 0xFFFFFFFFu;
  EndpointId public_endpoint = 0;
  OOOS_CHECK(messages.CreateEndpoint(1, true, &public_receive,
                                     &public_endpoint) ==
             MessageStatus::kOk);
  Handle user_send = 0xFFFFFFFFu;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, public_endpoint,
                                     &user_send) ==
             MessageStatus::kOk);
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, public_endpoint,
                                     nullptr) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, 0, &user_send) ==
             MessageStatus::kInvalidEndpoint);

  // Each syscall checks only its own right.
  const uint8_t payload[] = {1, 2, 3};
  OOOS_CHECK(messages.Send(2, user_send, payload, sizeof(payload)) ==
             MessageStatus::kOk);
  uint8_t buffer[8]{};
  uint32_t length = 0;
  OOOS_CHECK(messages.Receive(2, user_send, buffer, sizeof(buffer), &length,
                              nullptr) == MessageStatus::kPermissionDenied);
  OOOS_CHECK(messages.Receive(1, public_receive, buffer, sizeof(buffer),
                              &length, nullptr) == MessageStatus::kOk);
  OOOS_CHECK(length == 3 && buffer[2] == 3);
  bool ready = true;
  OOOS_CHECK(messages.Poll(1, public_receive, &ready) == MessageStatus::kOk);
  OOOS_CHECK(!ready);
  bool blocked = false;
  OOOS_CHECK(messages.Receive(1, public_receive, buffer, sizeof(buffer),
                              &length, nullptr, nullptr, &blocked) ==
             MessageStatus::kOk);
  OOOS_CHECK(blocked);

  messages.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int HandleCloseAndStaleErrors() {
  TestAllocator allocator{0, 0, false};
  NativeMessages messages;
  Initialize(&messages, &allocator);

  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(messages.CreateEndpoint(1, true, &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &send_handle) ==
             MessageStatus::kOk);
  OOOS_CHECK(send_handle == 0);

  const uint8_t payload[] = {9};
  OOOS_CHECK(messages.Send(2, send_handle, payload, sizeof(payload)) ==
             MessageStatus::kOk);

  // Closing a send handle closes only that handle, not the endpoint.
  OOOS_CHECK(messages.CloseHandle(2, send_handle) == MessageStatus::kOk);
  OOOS_CHECK(messages.Send(2, send_handle, payload, sizeof(payload)) ==
             MessageStatus::kClosedHandle);
  OOOS_CHECK(messages.CloseHandle(2, send_handle) ==
             MessageStatus::kClosedHandle);
  OOOS_CHECK(messages.Send(2, 1234, payload, sizeof(payload)) ==
             MessageStatus::kInvalidHandle);
  OOOS_CHECK(messages.Send(99, send_handle, payload, sizeof(payload)) ==
             MessageStatus::kInvalidHandle);

  // A new handle number is never reused.
  Handle second_send = 0;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &second_send) ==
             MessageStatus::kOk);
  OOOS_CHECK(second_send == 1);

  // Closing the receive handle closes the endpoint.
  OOOS_CHECK(messages.CloseHandle(1, receive_handle) == MessageStatus::kOk);
  OOOS_CHECK(messages.Send(2, second_send, payload, sizeof(payload)) ==
             MessageStatus::kEndpointClosed);
  WakeList wakes;
  OOOS_CHECK(messages.CloseHandle(1, receive_handle, &wakes) ==
             MessageStatus::kClosedHandle);
  OOOS_CHECK(wakes.Count() == 0);
  Handle rejected = 0;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &rejected) ==
             MessageStatus::kEndpointClosed);
  uint8_t buffer[4]{};
  uint32_t length = 0;
  OOOS_CHECK(messages.Receive(1, receive_handle, buffer, sizeof(buffer),
                              &length, nullptr) ==
             MessageStatus::kClosedHandle);

  messages.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int ProcessIsolationAndLaunch() {
  TestAllocator allocator{0, 0, false};
  NativeMessages messages;
  Initialize(&messages, &allocator);

  Handle owner_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(messages.CreateEndpoint(1, true, &owner_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle sender_handle = 0;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &sender_handle) ==
             MessageStatus::kOk);
  // Both processes start at handle 0, but their rights differ.
  OOOS_CHECK(owner_handle == 0 && sender_handle == 0);

  const uint8_t payload[] = {5};
  OOOS_CHECK(messages.Send(2, 0, payload, sizeof(payload)) ==
             MessageStatus::kOk);
  // The owner handle 0 cannot send, and the sender handle 0 cannot receive.
  OOOS_CHECK(messages.Send(1, 0, payload, sizeof(payload)) ==
             MessageStatus::kPermissionDenied);
  uint8_t buffer[4]{};
  uint32_t length = 0;
  OOOS_CHECK(messages.Receive(2, 0, buffer, sizeof(buffer), &length,
                              nullptr) == MessageStatus::kPermissionDenied);
  OOOS_CHECK(messages.Receive(1, 0, buffer, sizeof(buffer), &length,
                              nullptr) == MessageStatus::kOk);
  OOOS_CHECK(length == 1 && buffer[0] == 5);

  // Destroying the owner closes its endpoint and frees its handle table.
  messages.DestroyProcess(1);
  OOOS_CHECK(messages.Send(2, 0, payload, sizeof(payload)) ==
             MessageStatus::kEndpointClosed);
  messages.DestroyProcess(2);
  OOOS_CHECK(messages.Handles().ActiveProcesses() == 0);
  messages.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int WaitAndWakeProcess() {
  TestAllocator allocator{0, 0, false};
  NativeMessages messages;
  Initialize(&messages, &allocator);

  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(messages.CreateEndpoint(1, true, &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &send_handle) ==
             MessageStatus::kOk);

  bool ready = true;
  OOOS_CHECK(messages.Wait(1, receive_handle, &ready) == MessageStatus::kOk);
  OOOS_CHECK(!ready);

  const uint8_t payload[] = {7};
  WakeList wakes;
  OOOS_CHECK(messages.Send(2, send_handle, payload, sizeof(payload), &wakes) ==
             MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 1 &&
             wakes.At(0).status == MessageStatus::kOk);

  ready = false;
  OOOS_CHECK(messages.Wait(1, receive_handle, &ready) == MessageStatus::kOk);
  OOOS_CHECK(ready);

  // Closing the receive handle wakes a blocked reader.
  messages.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int BlockingSendAndReceive() {
  TestAllocator allocator{0, 0, false};
  TestCopy copy{false};
  NativeMessages messages;
  InitializeWithCopy(&messages, &allocator, &copy);

  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(messages.CreateEndpoint(1, true, &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &send_handle) ==
             MessageStatus::kOk);

  static uint8_t full[ooos::kMaximumMessageSize];
  full[0] = 0x11;
  full[ooos::kMaximumMessageSize - 1] = 0x22;
  bool blocked = true;
  WakeList wakes;
  OOOS_CHECK(messages.Send(2, send_handle, full, sizeof(full), &wakes,
                           &blocked) == MessageStatus::kOk);
  OOOS_CHECK(!blocked && wakes.Count() == 0);

  // A full sender channel blocks and copies the payload at block time.
  const uint8_t pending[] = {1, 2, 3};
  wakes = WakeList{};
  blocked = false;
  OOOS_CHECK(messages.Send(2, send_handle, pending, sizeof(pending), &wakes,
                           &blocked) == MessageStatus::kOk);
  OOOS_CHECK(blocked && wakes.Count() == 0);

  // Receiving frees space, promotes the pending message, and wakes sender 2.
  static uint8_t receive_buffer[ooos::kMaximumMessageSize];
  uint32_t length = 0;
  wakes = WakeList{};
  blocked = true;
  OOOS_CHECK(messages.Receive(1, receive_handle, receive_buffer,
                              sizeof(receive_buffer), &length, nullptr, &wakes,
                              &blocked) == MessageStatus::kOk);
  OOOS_CHECK(!blocked && length == ooos::kMaximumMessageSize);
  OOOS_CHECK(receive_buffer[0] == 0x11);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 2 &&
             wakes.At(0).status == MessageStatus::kOk);
  wakes = WakeList{};
  length = 0;
  OOOS_CHECK(messages.Receive(1, receive_handle, receive_buffer,
                              sizeof(receive_buffer), &length, nullptr, &wakes,
                              &blocked) == MessageStatus::kOk);
  OOOS_CHECK(!blocked && length == sizeof(pending) &&
             receive_buffer[2] == 3);

  // An empty endpoint blocks Receive. The kernel copies on wake.
  uint8_t small[8]{};
  length = 0;
  wakes = WakeList{};
  blocked = false;
  OOOS_CHECK(messages.Receive(1, receive_handle, small, sizeof(small),
                              &length, nullptr, &wakes, &blocked) ==
             MessageStatus::kOk);
  OOOS_CHECK(blocked && wakes.Count() == 0);
  const uint8_t incoming[] = {9, 8};
  wakes = WakeList{};
  blocked = true;
  OOOS_CHECK(messages.Send(2, send_handle, incoming, sizeof(incoming), &wakes,
                           &blocked) == MessageStatus::kOk);
  OOOS_CHECK(!blocked);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 1 &&
             wakes.At(0).status == MessageStatus::kOk);
  OOOS_CHECK(length == 2 && small[0] == 9 && small[1] == 8);

  // Closing the receiver handle wakes a blocked sender with kEndpointClosed.
  wakes = WakeList{};
  OOOS_CHECK(messages.Send(2, send_handle, full, sizeof(full), &wakes,
                           &blocked) == MessageStatus::kOk);
  wakes = WakeList{};
  blocked = false;
  OOOS_CHECK(messages.Send(2, send_handle, pending, sizeof(pending), &wakes,
                           &blocked) == MessageStatus::kOk);
  OOOS_CHECK(blocked);
  wakes = WakeList{};
  OOOS_CHECK(messages.CloseHandle(1, receive_handle, &wakes) ==
             MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 2 &&
             wakes.At(0).status == MessageStatus::kEndpointClosed);

  messages.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int SenderExitWhileBlocked() {
  TestAllocator allocator{0, 0, false};
  NativeMessages messages;
  Initialize(&messages, &allocator);

  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(messages.CreateEndpoint(1, true, &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &send_handle) ==
             MessageStatus::kOk);

  static uint8_t full[ooos::kMaximumMessageSize];
  WakeList wakes;
  OOOS_CHECK(messages.Send(2, send_handle, full, sizeof(full), &wakes) ==
             MessageStatus::kOk);
  const uint8_t pending[] = {5};
  bool blocked = false;
  OOOS_CHECK(messages.Send(2, send_handle, pending, sizeof(pending), &wakes,
                           &blocked) == MessageStatus::kOk);
  OOOS_CHECK(blocked);

  // Destroying a blocked sender cancels its pending send.
  wakes = WakeList{};
  messages.DestroyProcess(2, &wakes);
  OOOS_CHECK(wakes.Count() == 0);
  static uint8_t buffer[ooos::kMaximumMessageSize];
  uint32_t length = 0;
  wakes = WakeList{};
  OOOS_CHECK(messages.Receive(1, receive_handle, buffer, sizeof(buffer),
                              &length, nullptr, &wakes) == MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 0);
  blocked = false;
  OOOS_CHECK(messages.Receive(1, receive_handle, buffer, sizeof(buffer),
                              &length, nullptr, &wakes, &blocked) ==
             MessageStatus::kOk);
  OOOS_CHECK(blocked);

  messages.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int AllocationFailure() {
  TestAllocator allocator{0, 0, false};
  NativeMessages messages;
  Initialize(&messages, &allocator);

  allocator.fail = true;
  Handle handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(messages.CreateEndpoint(1, true, &handle, &endpoint) ==
             MessageStatus::kOutOfMemory);
  allocator.fail = false;
  OOOS_CHECK(messages.CreateEndpoint(1, true, &handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  OOOS_CHECK(messages.OpenSendHandle(2, Privilege::kUser, endpoint,
                                     &send_handle) ==
             MessageStatus::kOk);

  const uint8_t payload[] = {1};
  allocator.fail = true;
  OOOS_CHECK(messages.Send(2, send_handle, payload, sizeof(payload)) ==
             MessageStatus::kOutOfMemory);
  allocator.fail = false;
  bool ready = true;
  OOOS_CHECK(messages.Poll(1, handle, &ready) == MessageStatus::kOk);
  OOOS_CHECK(!ready);
  OOOS_CHECK(messages.Send(2, send_handle, payload, sizeof(payload)) ==
             MessageStatus::kOk);

  messages.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"native_messages.endpoint_and_access_rights", EndpointAndAccessRights},
      {"native_messages.handle_close_and_stale_errors",
       HandleCloseAndStaleErrors},
      {"native_messages.process_isolation_and_launch",
       ProcessIsolationAndLaunch},
      {"native_messages.wait_and_wake_process", WaitAndWakeProcess},
      {"native_messages.blocking_send_and_receive", BlockingSendAndReceive},
      {"native_messages.sender_exit_while_blocked", SenderExitWhileBlocked},
      {"native_messages.allocation_failure", AllocationFailure},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
