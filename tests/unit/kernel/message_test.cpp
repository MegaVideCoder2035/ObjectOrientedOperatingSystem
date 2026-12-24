#include <cstdint>
#include <cstdlib>

#include "ooos/message.h"
#include "test_harness.h"

namespace {

using ooos::EndpointId;
using ooos::EndpointTable;
using ooos::kEndpointBufferBytes;
using ooos::kMaximumMessageSize;
using ooos::kSenderChannelBytes;
using ooos::MessageMemory;
using ooos::MessageStatus;
using ooos::MessageUserCopy;
using ooos::ObjectId;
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

MessageMemory MemoryFor(TestAllocator* allocator) {
  return MessageMemory{allocator, TestAllocate, TestFree};
}

struct TestCopy {
  uint32_t byte_writes;
  uint32_t u32_writes;
  bool fail;
};

bool CopyBytes(void* context, ObjectId process, uint64_t address,
               const uint8_t* bytes, uint32_t length) {
  (void)process;
  TestCopy* copy = static_cast<TestCopy*>(context);
  if (copy->fail) return false;
  ++copy->byte_writes;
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
  ++copy->u32_writes;
  *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(address)) = value;
  return true;
}

MessageUserCopy CopyFor(TestCopy* copy) {
  return MessageUserCopy{copy, CopyBytes, CopyU32};
}

int CreateAndClose() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));

  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, true, nullptr) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(endpoints.Create(0, true, &endpoint) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(endpoints.Create(1, true, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoint != 0);
  EndpointId second = 0;
  OOOS_CHECK(endpoints.Create(2, false, &second) == MessageStatus::kOk);
  OOOS_CHECK(second != endpoint);

  bool public_endpoint = false;
  OOOS_CHECK(endpoints.Access(endpoint, nullptr) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(endpoints.Access(endpoint, &public_endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(public_endpoint);
  OOOS_CHECK(endpoints.Access(second, &public_endpoint) == MessageStatus::kOk);
  OOOS_CHECK(!public_endpoint);
  OOOS_CHECK(endpoints.Access(0, &public_endpoint) ==
             MessageStatus::kInvalidEndpoint);
  constexpr EndpointId kOutOfRange = 0x00010000u | EndpointTable::kMaximumEndpoints;
  OOOS_CHECK(endpoints.Access(kOutOfRange, &public_endpoint) ==
             MessageStatus::kInvalidEndpoint);

  // A non-owner cannot close the endpoint.
  OOOS_CHECK(endpoints.Close(endpoint, 2) == MessageStatus::kPermissionDenied);
  OOOS_CHECK(endpoints.Close(endpoint, 1) == MessageStatus::kOk);
  bool ready = true;
  OOOS_CHECK(endpoints.Poll(endpoint, &ready) ==
             MessageStatus::kEndpointClosed);
  // The closed endpoint identifier stays stale even after slot reuse.
  EndpointId reused = 0;
  OOOS_CHECK(endpoints.Create(3, false, &reused) == MessageStatus::kOk);
  OOOS_CHECK(reused != endpoint);
  OOOS_CHECK(endpoints.Access(endpoint, &public_endpoint) ==
             MessageStatus::kEndpointClosed);
  OOOS_CHECK(endpoints.Access(reused, &public_endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoints.Poll(0, &ready) ==
             MessageStatus::kInvalidEndpoint);
  OOOS_CHECK(endpoints.Poll(reused, nullptr) ==
             MessageStatus::kInvalidMessage);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int TableFull() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  for (uint32_t index = 0; index < EndpointTable::kMaximumEndpoints;
       ++index) {
    EndpointId endpoint = 0;
    OOOS_CHECK(endpoints.Create(1, false, &endpoint) == MessageStatus::kOk);
  }
  EndpointId overflow = 0;
  OOOS_CHECK(endpoints.Create(1, false, &overflow) == MessageStatus::kQueueFull);
  return 0;
}

int SendReceiveRoundTrip() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, false, &endpoint) == MessageStatus::kOk);

  const uint8_t payload[] = {0x10, 0x20, 0x30};
  OOOS_CHECK(endpoints.Send(endpoint, 2, payload, sizeof(payload)) ==
             MessageStatus::kOk);
  bool ready = false;
  OOOS_CHECK(endpoints.Poll(endpoint, &ready) == MessageStatus::kOk);
  OOOS_CHECK(ready);

  uint8_t buffer[8]{};
  uint32_t length = 0;
  ObjectId sender = 0;
  OOOS_CHECK(endpoints.Receive(endpoint, 2, buffer, sizeof(buffer), &length,
                               &sender) == MessageStatus::kPermissionDenied);
  OOOS_CHECK(endpoints.Receive(endpoint, 1, nullptr, sizeof(buffer), &length,
                               &sender) == MessageStatus::kInvalidMessage);
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), nullptr,
                               &sender) == MessageStatus::kInvalidMessage);
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               &sender) == MessageStatus::kOk);
  OOOS_CHECK(length == sizeof(payload));
  OOOS_CHECK(sender == 2);
  OOOS_CHECK(buffer[0] == 0x10 && buffer[1] == 0x20 && buffer[2] == 0x30);
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               &sender) == MessageStatus::kQueueEmpty);

  // Zero-length messages are valid and make the endpoint ready.
  OOOS_CHECK(endpoints.Send(endpoint, 2, nullptr, 0) == MessageStatus::kOk);
  OOOS_CHECK(endpoints.Poll(endpoint, &ready) == MessageStatus::kOk);
  OOOS_CHECK(ready);
  length = 99;
  OOOS_CHECK(endpoints.Receive(endpoint, 1, nullptr, 0, &length, &sender) ==
             MessageStatus::kOk);
  OOOS_CHECK(length == 0 && sender == 2);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int SendValidationAndBufferTooSmall() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, false, &endpoint) == MessageStatus::kOk);

  OOOS_CHECK(endpoints.Send(endpoint, 2, nullptr, 1) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(endpoints.Send(endpoint, 0, nullptr, 0) ==
             MessageStatus::kInvalidMessage);
  static uint8_t oversized[kMaximumMessageSize + 1];
  OOOS_CHECK(endpoints.Send(endpoint, 2, oversized, sizeof(oversized)) ==
             MessageStatus::kInvalidMessage);

  const uint8_t payload[] = {1, 2, 3};
  OOOS_CHECK(endpoints.Send(endpoint, 2, payload, sizeof(payload)) ==
             MessageStatus::kOk);
  uint8_t small[2]{};
  uint32_t length = 0;
  OOOS_CHECK(endpoints.Receive(endpoint, 1, small, sizeof(small), &length,
                               nullptr) == MessageStatus::kBufferTooSmall);
  // A too-small receive buffer does not consume the message.
  uint8_t exact[3]{};
  OOOS_CHECK(endpoints.Receive(endpoint, 1, exact, sizeof(exact), &length,
                               nullptr) == MessageStatus::kOk);
  OOOS_CHECK(length == 3 && exact[2] == 3);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int PerSenderChannelLimit() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, false, &endpoint) == MessageStatus::kOk);

  // One sender can queue exactly one full-size message. Its next send is full.
  static uint8_t full[kMaximumMessageSize];
  full[0] = 0xAA;
  full[kMaximumMessageSize - 1] = 0xBB;
  OOOS_CHECK(endpoints.Send(endpoint, 2, full, sizeof(full)) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.Send(endpoint, 2, full, sizeof(full)) ==
             MessageStatus::kQueueFull);
  // Another sender has its own reserved space and is not blocked by sender 2.
  const uint8_t other[] = {7};
  OOOS_CHECK(endpoints.Send(endpoint, 3, other, sizeof(other)) ==
             MessageStatus::kOk);

  // Receive picks sender 2 first, then sender 3.
  static uint8_t buffer[kMaximumMessageSize];
  uint32_t length = 0;
  ObjectId sender = 0;
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               &sender) == MessageStatus::kOk);
  OOOS_CHECK(length == kMaximumMessageSize && sender == 2);
  OOOS_CHECK(buffer[0] == 0xAA && buffer[kMaximumMessageSize - 1] == 0xBB);
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               &sender) == MessageStatus::kOk);
  OOOS_CHECK(length == 1 && sender == 3 && buffer[0] == 7);

  // Many small messages fill the sender channel by charged size.
  uint8_t block[1024]{};
  const uint32_t count =
      kSenderChannelBytes / (sizeof(block) + ooos::kMessageNodeOverhead);
  for (uint32_t index = 0; index < count; ++index) {
    OOOS_CHECK(endpoints.Send(endpoint, 2, block, sizeof(block)) ==
               MessageStatus::kOk);
  }
  OOOS_CHECK(endpoints.Send(endpoint, 2, block, sizeof(block)) ==
             MessageStatus::kQueueFull);
  for (uint32_t index = 0; index < count; ++index) {
    OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                                 nullptr) == MessageStatus::kOk);
  }
  OOOS_CHECK(kEndpointBufferBytes > kSenderChannelBytes);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int WaitAndCloseOwned() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  EndpointId first = 0;
  EndpointId second = 0;
  EndpointId third = 0;
  OOOS_CHECK(endpoints.Create(1, true, &first) == MessageStatus::kOk);
  OOOS_CHECK(endpoints.Create(1, false, &second) == MessageStatus::kOk);
  OOOS_CHECK(endpoints.Create(9, false, &third) == MessageStatus::kOk);

  bool ready = true;
  OOOS_CHECK(endpoints.Wait(first, 1, &ready) == MessageStatus::kOk);
  OOOS_CHECK(!ready);
  OOOS_CHECK(endpoints.Wait(first, 2, &ready) ==
             MessageStatus::kPermissionDenied);
  OOOS_CHECK(endpoints.Wait(first, 0, &ready) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(endpoints.Wait(first, 1, nullptr) ==
             MessageStatus::kInvalidMessage);

  // A send wakes the waiting reader with kOk.
  const uint8_t payload[] = {1};
  WakeList wakes;
  OOOS_CHECK(endpoints.Send(first, 2, payload, sizeof(payload), &wakes) ==
             MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 1 &&
             wakes.At(0).status == MessageStatus::kOk);
  ready = false;
  OOOS_CHECK(endpoints.Wait(first, 1, &ready) == MessageStatus::kOk);
  OOOS_CHECK(ready);
  uint8_t buffer[4]{};
  uint32_t length = 0;
  OOOS_CHECK(endpoints.Receive(first, 1, buffer, sizeof(buffer), &length) ==
             MessageStatus::kOk);

  OOOS_CHECK(endpoints.CloseOwned(1) == 2);
  OOOS_CHECK(endpoints.Close(first, 1) == MessageStatus::kEndpointClosed);
  OOOS_CHECK(endpoints.Close(second, 1) == MessageStatus::kEndpointClosed);
  ready = false;
  OOOS_CHECK(endpoints.Poll(third, &ready) == MessageStatus::kOk);
  OOOS_CHECK(endpoints.CloseOwned(1) == 0);
  OOOS_CHECK(endpoints.Close(third, 9) == MessageStatus::kOk);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int BlockingSendPromotion() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, false, &endpoint) == MessageStatus::kOk);
  static uint8_t full[kMaximumMessageSize];
  for (uint32_t index = 0; index < kMaximumMessageSize; ++index) {
    full[index] = static_cast<uint8_t>(index);
  }

  // Senders 2 and 3 fill their channels, then queue one waiting send each.
  OOOS_CHECK(endpoints.Send(endpoint, 2, full, sizeof(full)) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.Send(endpoint, 3, full, sizeof(full)) ==
             MessageStatus::kOk);
  const uint8_t queued_two[] = {0x22, 0x02};
  const uint8_t queued_three[] = {0x33, 0x03};
  OOOS_CHECK(endpoints.WaitSend(endpoint, 2, queued_two, sizeof(queued_two)) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.WaitSend(endpoint, 3, queued_three,
                                sizeof(queued_three)) == MessageStatus::kOk);
  // A sender cannot wait twice on the same endpoint.
  OOOS_CHECK(endpoints.WaitSend(endpoint, 2, queued_two, sizeof(queued_two)) ==
             MessageStatus::kInvalidMessage);

  // Receiving from sender 2 frees space only in sender 2's channel. Only the
  // waiting sender 2 is promoted and woken.
  static uint8_t buffer[kMaximumMessageSize];
  uint32_t length = 0;
  ObjectId sender = 0;
  WakeList wakes;
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               &sender, &wakes) == MessageStatus::kOk);
  OOOS_CHECK(sender == 2 && length == kMaximumMessageSize);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 2 &&
             wakes.At(0).status == MessageStatus::kOk);
  // The promoted message is queued behind the channel's remaining messages.
  uint8_t small[8]{};
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               &sender) == MessageStatus::kOk);
  OOOS_CHECK(sender == 3 && length == kMaximumMessageSize);

  OOOS_CHECK(endpoints.Receive(endpoint, 1, small, sizeof(small), &length,
                               &sender) == MessageStatus::kOk);
  OOOS_CHECK(sender == 2 && length == sizeof(queued_two));
  OOOS_CHECK(small[0] == 0x22 && small[1] == 0x02);
  // Sender 3 was promoted when its full message was consumed above.
  wakes = WakeList{};
  // Drain sender 3's promoted message.
  OOOS_CHECK(endpoints.Receive(endpoint, 1, small, sizeof(small), &length,
                               &sender) == MessageStatus::kOk);
  OOOS_CHECK(sender == 3 && length == sizeof(queued_three));
  OOOS_CHECK(small[0] == 0x33 && small[1] == 0x03);
  wakes = WakeList{};
  OOOS_CHECK(endpoints.Receive(endpoint, 1, small, sizeof(small), &length,
                               &sender, &wakes) == MessageStatus::kQueueEmpty);
  OOOS_CHECK(wakes.Count() == 0);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int CloseWakesWaitingSenders() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, true, &endpoint) == MessageStatus::kOk);
  static uint8_t full[kMaximumMessageSize];
  OOOS_CHECK(endpoints.Send(endpoint, 2, full, sizeof(full)) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.Send(endpoint, 3, full, sizeof(full)) ==
             MessageStatus::kOk);
  const uint8_t pending[] = {9};
  OOOS_CHECK(endpoints.WaitSend(endpoint, 2, pending, sizeof(pending)) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.WaitSend(endpoint, 3, pending, sizeof(pending)) ==
             MessageStatus::kOk);
  WakeList wakes;
  OOOS_CHECK(endpoints.Close(endpoint, 1, &wakes) == MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 2);
  OOOS_CHECK(wakes.At(0).process == 2 &&
             wakes.At(0).status == MessageStatus::kEndpointClosed);
  OOOS_CHECK(wakes.At(1).process == 3 &&
             wakes.At(1).status == MessageStatus::kEndpointClosed);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int BlockedReceiveDelivery() {
  TestAllocator allocator{0, 0, false};
  TestCopy copy{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator), CopyFor(&copy));
  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, true, &endpoint) == MessageStatus::kOk);

  uint8_t buffer[8]{};
  uint32_t length = 0;
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               nullptr) == MessageStatus::kQueueEmpty);
  OOOS_CHECK(endpoints.WaitReceive(endpoint, 1, sizeof(buffer), 0, 0) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(endpoints.WaitReceive(endpoint, 1,
                                   reinterpret_cast<uint64_t>(buffer),
                                   sizeof(buffer),
                                   reinterpret_cast<uint64_t>(&length)) ==
             MessageStatus::kOk);
  // Only one reader waiter is allowed.
  OOOS_CHECK(endpoints.WaitReceive(endpoint, 1,
                                   reinterpret_cast<uint64_t>(buffer),
                                   sizeof(buffer),
                                   reinterpret_cast<uint64_t>(&length)) ==
             MessageStatus::kInvalidMessage);

  const uint8_t payload[] = {4, 5, 6};
  WakeList wakes;
  OOOS_CHECK(endpoints.Send(endpoint, 2, payload, sizeof(payload), &wakes) ==
             MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 1 &&
             wakes.At(0).status == MessageStatus::kOk);
  OOOS_CHECK(length == 3 && buffer[0] == 4 && buffer[2] == 6);
  OOOS_CHECK(copy.byte_writes == 1 && copy.u32_writes == 1);

  // A blocked receiver with a small capacity skips a too-large queued message
  // and receives the first fitting message in round-robin order.
  length = 0;
  OOOS_CHECK(endpoints.WaitReceive(endpoint, 1,
                                   reinterpret_cast<uint64_t>(buffer), 2,
                                   reinterpret_cast<uint64_t>(&length)) ==
             MessageStatus::kOk);
  wakes = WakeList{};
  OOOS_CHECK(endpoints.Send(endpoint, 2, payload, sizeof(payload), &wakes) ==
             MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 0);
  const uint8_t fits[] = {7, 8};
  OOOS_CHECK(endpoints.Send(endpoint, 3, fits, sizeof(fits), &wakes) ==
             MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 1 &&
             wakes.At(0).status == MessageStatus::kOk);
  OOOS_CHECK(length == 2 && buffer[0] == 7 && buffer[1] == 8);
  // The too-large message is still queued.
  length = 0;
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               nullptr) == MessageStatus::kOk);
  OOOS_CHECK(length == 3 && buffer[2] == 6);

  // A failed user copy wakes the receiver with an error and keeps the message.
  OOOS_CHECK(endpoints.WaitReceive(endpoint, 1,
                                   reinterpret_cast<uint64_t>(buffer),
                                   sizeof(buffer),
                                   reinterpret_cast<uint64_t>(&length)) ==
             MessageStatus::kOk);
  copy.fail = true;
  wakes = WakeList{};
  OOOS_CHECK(endpoints.Send(endpoint, 2, payload, sizeof(payload), &wakes) ==
             MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == 1 &&
             wakes.At(0).status == MessageStatus::kPermissionDenied);
  copy.fail = false;
  length = 0;
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               nullptr) == MessageStatus::kOk);
  OOOS_CHECK(length == 3);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int CancelSenderExit() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, true, &endpoint) == MessageStatus::kOk);
  static uint8_t full[kMaximumMessageSize];
  OOOS_CHECK(endpoints.Send(endpoint, 2, full, sizeof(full)) ==
             MessageStatus::kOk);
  const uint8_t pending[] = {1};
  OOOS_CHECK(endpoints.WaitSend(endpoint, 2, pending, sizeof(pending)) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.CancelWaiters(2) == 1);
  OOOS_CHECK(endpoints.CancelWaiters(2) == 0);

  // The canceled pending message is not promoted when space frees.
  static uint8_t buffer[kMaximumMessageSize];
  uint32_t length = 0;
  WakeList wakes;
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               nullptr, &wakes) == MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 0);
  OOOS_CHECK(endpoints.Receive(endpoint, 1, buffer, sizeof(buffer), &length,
                               nullptr) == MessageStatus::kQueueEmpty);

  // A receiver waiter is also cleared by process teardown.
  OOOS_CHECK(endpoints.WaitReceive(endpoint, 1,
                                   reinterpret_cast<uint64_t>(buffer),
                                   sizeof(buffer),
                                   reinterpret_cast<uint64_t>(&length)) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.CancelWaiters(1) == 1);
  OOOS_CHECK(endpoints.Send(endpoint, 2, pending, sizeof(pending), &wakes) ==
             MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 0);
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int AllocationFailure() {
  TestAllocator allocator{0, 0, false};
  EndpointTable endpoints;
  endpoints.Initialize(MemoryFor(&allocator));
  EndpointId endpoint = 0;
  OOOS_CHECK(endpoints.Create(1, false, &endpoint) == MessageStatus::kOk);

  const uint8_t payload[] = {1, 2};
  allocator.fail = true;
  OOOS_CHECK(endpoints.Send(endpoint, 2, payload, sizeof(payload)) ==
             MessageStatus::kOutOfMemory);
  bool ready = true;
  OOOS_CHECK(endpoints.Poll(endpoint, &ready) == MessageStatus::kOk);
  OOOS_CHECK(!ready);
  allocator.fail = false;
  OOOS_CHECK(endpoints.Send(endpoint, 2, payload, sizeof(payload)) ==
             MessageStatus::kOk);
  // A failed channel-array growth also fails cleanly.
  EndpointId second = 0;
  OOOS_CHECK(endpoints.Create(1, false, &second) == MessageStatus::kOk);
  allocator.fail = true;
  OOOS_CHECK(endpoints.Send(second, 2, payload, sizeof(payload)) ==
             MessageStatus::kOutOfMemory);
  // A failed blocked-send allocation keeps the sender unqueued.
  allocator.fail = false;
  OOOS_CHECK(endpoints.WaitSend(second, 3, payload, sizeof(payload)) ==
             MessageStatus::kOk);
  allocator.fail = true;
  OOOS_CHECK(endpoints.WaitSend(second, 4, payload, sizeof(payload)) ==
             MessageStatus::kOutOfMemory);

  // Initialize with no memory callbacks rejects dynamic sends.
  EndpointTable empty;
  empty.Initialize(MessageMemory{nullptr, nullptr, nullptr});
  EndpointId empty_endpoint = 0;
  OOOS_CHECK(empty.Create(1, false, &empty_endpoint) == MessageStatus::kOk);
  OOOS_CHECK(empty.Send(empty_endpoint, 2, payload, sizeof(payload)) ==
             MessageStatus::kOutOfMemory);
  empty.Shutdown();
  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int WakeListOverflow() {
  WakeList wakes;
  for (uint32_t index = 0; index < WakeList::kMaximumEvents; ++index) {
    OOOS_CHECK(wakes.Add(index + 1, MessageStatus::kOk));
  }
  OOOS_CHECK(!wakes.Overflowed());
  OOOS_CHECK(wakes.Count() == WakeList::kMaximumEvents);
  OOOS_CHECK(!wakes.Add(99, MessageStatus::kOk));
  OOOS_CHECK(wakes.Overflowed());
  OOOS_CHECK(wakes.Count() == WakeList::kMaximumEvents);
  // A zero process is ignored without marking overflow.
  WakeList empty;
  OOOS_CHECK(!empty.Add(0, MessageStatus::kOk));
  OOOS_CHECK(!empty.Overflowed());
  OOOS_CHECK(empty.Count() == 0);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"message.create_and_close", CreateAndClose},
      {"message.table_full", TableFull},
      {"message.send_receive_round_trip", SendReceiveRoundTrip},
      {"message.send_validation_and_buffer_too_small",
       SendValidationAndBufferTooSmall},
      {"message.per_sender_channel_limit", PerSenderChannelLimit},
      {"message.wait_and_close_owned", WaitAndCloseOwned},
      {"message.blocking_send_promotion", BlockingSendPromotion},
      {"message.close_wakes_waiting_senders", CloseWakesWaitingSenders},
      {"message.blocked_receive_delivery", BlockedReceiveDelivery},
      {"message.cancel_sender_exit", CancelSenderExit},
      {"message.allocation_failure", AllocationFailure},
      {"message.wake_list_overflow", WakeListOverflow},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
