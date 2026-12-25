#include <cstdint>
#include <cstdlib>

#include "ooos/handle.h"
#include "test_harness.h"

namespace {

using ooos::EndpointId;
using ooos::Handle;
using ooos::HandleMemory;
using ooos::HandleRights;
using ooos::HandleTable;
using ooos::kAllHandleRights;
using ooos::kInvalidHandle;
using ooos::kRightClose;
using ooos::kRightReceive;
using ooos::kRightSend;
using ooos::kRightWait;
using ooos::MessageStatus;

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

HandleMemory MemoryFor(TestAllocator* allocator) {
  return HandleMemory{allocator, TestAllocate, TestFree};
}

int AllocateAndLookup() {
  TestAllocator allocator{0, 0, false};
  HandleTable table;
  table.Initialize(MemoryFor(&allocator));

  Handle send_handle = kInvalidHandle;
  Handle receive_handle = kInvalidHandle;
  OOOS_CHECK(table.Add(3, kRightSend | kRightClose, &send_handle) ==
             MessageStatus::kOk);
  OOOS_CHECK(send_handle == 0);
  OOOS_CHECK(table.Add(0, kRightReceive | kRightWait | kRightClose,
                       &receive_handle) == MessageStatus::kOk);
  OOOS_CHECK(receive_handle == 1);
  OOOS_CHECK(table.NextHandle() == 2);
  OOOS_CHECK(table.ActiveCount() == 2);

  EndpointId endpoint = 99;
  OOOS_CHECK(table.Lookup(send_handle, kRightSend, &endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoint == 3);
  OOOS_CHECK(table.Lookup(send_handle, kRightReceive, &endpoint) ==
             MessageStatus::kPermissionDenied);
  OOOS_CHECK(table.Lookup(send_handle, 0, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(table.Lookup(receive_handle, kRightReceive, &endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoint == 0);

  HandleRights rights = 0;
  OOOS_CHECK(table.Resolve(receive_handle, &endpoint, &rights) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoint == 0);
  OOOS_CHECK(rights == (kRightReceive | kRightWait | kRightClose));
  OOOS_CHECK(table.Resolve(receive_handle, nullptr, nullptr) ==
             MessageStatus::kOk);

  // An unallocated handle and the sentinel value are invalid handles.
  OOOS_CHECK(table.Lookup(2, 0, &endpoint) == MessageStatus::kInvalidHandle);
  OOOS_CHECK(table.Lookup(kInvalidHandle, 0, &endpoint) ==
             MessageStatus::kInvalidHandle);
  OOOS_CHECK(table.Resolve(99, &endpoint, &rights) ==
             MessageStatus::kInvalidHandle);

  // Invalid additions do not consume handle numbers.
  Handle invalid = kInvalidHandle;
  OOOS_CHECK(table.Add(5, 0, &invalid) == MessageStatus::kInvalidMessage);
  OOOS_CHECK(table.Add(5, static_cast<HandleRights>(0x80), &invalid) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(table.Add(5, kRightSend, nullptr) == MessageStatus::kInvalidMessage);
  OOOS_CHECK(table.NextHandle() == 2);

  table.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int CloseNoReuse() {
  TestAllocator allocator{0, 0, false};
  HandleTable table;
  table.Initialize(MemoryFor(&allocator));

  Handle first = kInvalidHandle;
  Handle second = kInvalidHandle;
  OOOS_CHECK(table.Add(4, kRightSend | kRightClose, &first) ==
             MessageStatus::kOk);
  OOOS_CHECK(table.Add(5, kRightReceive | kRightClose, &second) ==
             MessageStatus::kOk);

  EndpointId endpoint = 99;
  HandleRights rights = 0;
  OOOS_CHECK(table.Close(first, &endpoint, &rights) == MessageStatus::kOk);
  OOOS_CHECK(endpoint == 4);
  OOOS_CHECK(rights == (kRightSend | kRightClose));
  OOOS_CHECK(table.ActiveCount() == 1);

  // A closed handle reports a different error than a never-used handle.
  OOOS_CHECK(table.Lookup(first, 0, &endpoint) ==
             MessageStatus::kClosedHandle);
  OOOS_CHECK(table.Close(first, nullptr, nullptr) ==
             MessageStatus::kClosedHandle);
  OOOS_CHECK(table.Lookup(7, 0, &endpoint) == MessageStatus::kInvalidHandle);

  // A closed handle number is never reused.
  Handle third = kInvalidHandle;
  OOOS_CHECK(table.Add(4, kRightSend | kRightClose, &third) ==
             MessageStatus::kOk);
  OOOS_CHECK(third == 2);

  // A handle without the close right cannot be closed.
  Handle no_close = kInvalidHandle;
  OOOS_CHECK(table.Add(6, kRightSend, &no_close) == MessageStatus::kOk);
  OOOS_CHECK(table.Close(no_close, nullptr, nullptr) ==
             MessageStatus::kPermissionDenied);
  OOOS_CHECK(table.Lookup(no_close, kRightSend, &endpoint) ==
             MessageStatus::kOk);

  OOOS_CHECK(table.CloseAll() == 3);
  OOOS_CHECK(table.ActiveCount() == 0);
  OOOS_CHECK(table.Lookup(second, 0, &endpoint) ==
             MessageStatus::kClosedHandle);
  OOOS_CHECK(table.Lookup(third, 0, &endpoint) ==
             MessageStatus::kClosedHandle);
  OOOS_CHECK(table.CloseAll() == 0);
  OOOS_CHECK(table.Close(no_close, nullptr, nullptr) ==
             MessageStatus::kClosedHandle);

  table.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int DeviceHandleIsProcessScopedAndNotAnEndpoint() {
  TestAllocator allocator{0, 0, false};
  HandleTable table;
  table.Initialize(MemoryFor(&allocator));
  Handle device = kInvalidHandle;
  OOOS_CHECK(table.AddDevice(0x41, &device) == MessageStatus::kOk);
  OOOS_CHECK(device == 0);
  uint32_t capability_id = 0;
  OOOS_CHECK(table.ResolveDevice(device, &capability_id) == MessageStatus::kOk);
  OOOS_CHECK(capability_id == 0x41);
  EndpointId endpoint = 0;
  OOOS_CHECK(table.Lookup(device, 0, &endpoint) == MessageStatus::kInvalidHandle);
  OOOS_CHECK(table.ResolveDevice(1, &capability_id) ==
             MessageStatus::kInvalidHandle);
  OOOS_CHECK(table.Add(1, ooos::kRightDevice, &device) ==
             MessageStatus::kInvalidMessage);
  OOOS_CHECK(table.Close(device, nullptr, nullptr) == MessageStatus::kOk);
  OOOS_CHECK(table.ResolveDevice(device, &capability_id) ==
             MessageStatus::kClosedHandle);
  table.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int DynamicGrowth() {
  TestAllocator allocator{0, 0, false};
  HandleTable table;
  table.Initialize(MemoryFor(&allocator));

  constexpr uint32_t kHandleCount = 300;
  for (uint32_t index = 0; index < kHandleCount; ++index) {
    Handle handle = kInvalidHandle;
    OOOS_CHECK(table.Add(index, kRightSend | kRightClose, &handle) ==
               MessageStatus::kOk);
    OOOS_CHECK(handle == index);
  }
  OOOS_CHECK(table.NextHandle() == kHandleCount);
  OOOS_CHECK(table.ActiveCount() == kHandleCount);
  OOOS_CHECK(table.Capacity() >= kHandleCount);
  OOOS_CHECK(table.Capacity() > HandleTable::kInitialCapacity);
  OOOS_CHECK(allocator.allocations > 1);

  // Old and new entries survive table growth.
  EndpointId endpoint = 99;
  OOOS_CHECK(table.Lookup(0, kRightSend, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoint == 0);
  OOOS_CHECK(table.Lookup(199, kRightSend, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoint == 199);
  OOOS_CHECK(table.Lookup(kHandleCount - 1, kRightSend, &endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoint == kHandleCount - 1);
  OOOS_CHECK(table.Lookup(kHandleCount, 0, &endpoint) ==
             MessageStatus::kInvalidHandle);

  OOOS_CHECK(table.CloseAll() == kHandleCount);
  table.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int AllocationFailure() {
  TestAllocator allocator{0, 0, false};
  HandleTable table;
  table.Initialize(MemoryFor(&allocator));

  allocator.fail = true;
  Handle handle = kInvalidHandle;
  OOOS_CHECK(table.Add(1, kRightSend | kRightClose, &handle) ==
             MessageStatus::kOutOfMemory);
  OOOS_CHECK(handle == kInvalidHandle);
  OOOS_CHECK(table.NextHandle() == 0);
  OOOS_CHECK(table.ActiveCount() == 0);

  // A failed addition does not consume a handle number.
  allocator.fail = false;
  OOOS_CHECK(table.Add(1, kRightSend | kRightClose, &handle) ==
             MessageStatus::kOk);
  OOOS_CHECK(handle == 0);

  // Fill the initial capacity, then fail the first growth attempt.
  for (uint32_t index = 1; index < HandleTable::kInitialCapacity; ++index) {
    OOOS_CHECK(table.Add(index, kRightSend | kRightClose, &handle) ==
               MessageStatus::kOk);
    OOOS_CHECK(handle == index);
  }
  allocator.fail = true;
  OOOS_CHECK(table.Add(99, kRightSend | kRightClose, &handle) ==
             MessageStatus::kOutOfMemory);
  OOOS_CHECK(table.NextHandle() == HandleTable::kInitialCapacity);
  EndpointId endpoint = 99;
  OOOS_CHECK(table.Lookup(0, kRightSend, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoint == 1);

  allocator.fail = false;
  OOOS_CHECK(table.Add(99, kRightSend | kRightClose, &handle) ==
             MessageStatus::kOk);
  OOOS_CHECK(handle == HandleTable::kInitialCapacity);
  OOOS_CHECK(table.Lookup(handle, kRightSend, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoint == 99);

  table.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int ProcessIsolation() {
  TestAllocator first_allocator{0, 0, false};
  TestAllocator second_allocator{0, 0, false};
  HandleTable first;
  HandleTable second;
  first.Initialize(MemoryFor(&first_allocator));
  second.Initialize(MemoryFor(&second_allocator));

  Handle first_handle = kInvalidHandle;
  Handle second_handle = kInvalidHandle;
  OOOS_CHECK(first.Add(10, kRightReceive | kRightClose, &first_handle) ==
             MessageStatus::kOk);
  OOOS_CHECK(second.Add(20, kRightSend | kRightClose, &second_handle) ==
             MessageStatus::kOk);
  OOOS_CHECK(first_handle == 0 && second_handle == 0);

  EndpointId endpoint = 99;
  OOOS_CHECK(first.Lookup(0, kRightReceive, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoint == 10);
  OOOS_CHECK(second.Lookup(0, kRightSend, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoint == 20);
  OOOS_CHECK(first.Lookup(0, kRightSend, &endpoint) ==
             MessageStatus::kPermissionDenied);

  // Closing one table's handle does not affect the other process.
  OOOS_CHECK(first.Close(0, nullptr, nullptr) == MessageStatus::kOk);
  OOOS_CHECK(second.Lookup(0, kRightSend, &endpoint) == MessageStatus::kOk);
  OOOS_CHECK(endpoint == 20);

  first.Shutdown();
  second.Shutdown();
  OOOS_CHECK(first_allocator.frees == first_allocator.allocations);
  OOOS_CHECK(second_allocator.frees == second_allocator.allocations);
  return 0;
}

int ShutdownAndReinitialize() {
  TestAllocator allocator{0, 0, false};
  HandleTable table;
  table.Initialize(MemoryFor(&allocator));
  Handle handle = kInvalidHandle;
  OOOS_CHECK(table.Add(7, kAllHandleRights, &handle) == MessageStatus::kOk);
  OOOS_CHECK(handle == 0);
  table.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  OOOS_CHECK(table.Capacity() == 0);
  OOOS_CHECK(table.NextHandle() == 0);

  // A fresh process table starts handle numbering again.
  table.Initialize(MemoryFor(&allocator));
  OOOS_CHECK(table.Add(8, kAllHandleRights, &handle) == MessageStatus::kOk);
  OOOS_CHECK(handle == 0);
  EndpointId endpoint = 99;
  OOOS_CHECK(table.Lookup(0, kAllHandleRights, &endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoint == 8);
  table.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"handle.allocate_and_lookup", AllocateAndLookup},
      {"handle.close_no_reuse", CloseNoReuse},
      {"handle.device_handle_is_process_scoped", DeviceHandleIsProcessScopedAndNotAnEndpoint},
      {"handle.dynamic_growth", DynamicGrowth},
      {"handle.allocation_failure", AllocationFailure},
      {"handle.process_isolation", ProcessIsolation},
      {"handle.shutdown_and_reinitialize", ShutdownAndReinitialize},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
