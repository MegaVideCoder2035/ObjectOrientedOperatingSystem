#include <cstdint>
#include <cstdlib>

#include "ooos/syscall_handler.h"
#include "ooos/process_create_protocol.h"
#include "test_harness.h"

namespace {

using ooos::EndpointId;
using ooos::Handle;
using ooos::HandleMemory;
using ooos::MessageMemory;
using ooos::MessageStatus;
using ooos::MessageUserCopy;
using ooos::NativeMessages;
using ooos::NativeSyscall;
using ooos::ObjectId;
using ooos::Privilege;
using ooos::ProcessId;
using ooos::ProcessStatus;
using ooos::ProcessTable;
using ooos::SyscallHandler;
using ooos::SyscallOutcome;
using ooos::UserRangeCheck;
using ooos::DeviceDmaOperations;
using ooos::DevicePciOperations;
using ooos::DeviceMmioOperations;
using ooos::DevicePortOperations;
using ooos::UserHeapOperations;
using ooos::UserProcessCreateOperations;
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

bool CopyBytes(void* context, ObjectId process, uint64_t address,
               const uint8_t* bytes, uint32_t length) {
  (void)context;
  (void)process;
  uint8_t* destination =
      reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(address));
  for (uint32_t index = 0; index < length; ++index) {
    destination[index] = bytes[index];
  }
  return true;
}

bool CopyU32(void* context, ObjectId process, uint64_t address,
             uint32_t value) {
  (void)context;
  (void)process;
  *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(address)) = value;
  return true;
}

// The test range checker rejects one chosen bad address and accepts all real
// host pointers used as user buffers.
struct TestRange {
  uint64_t rejected_address;
  uint64_t read_only_address;
  bool reject_all;
};

struct TestDeviceDma {
  ObjectId process;
  uint32_t capability_id;
  uint64_t user_address;
  uint32_t allocations;
  uint32_t frees;
};

struct TestDevicePci {
  uint32_t capability_id;
  uint16_t offset;
  uint8_t width;
  uint32_t calls;
  ObjectId bus_master_process;
  uint32_t bus_master_capability;
  bool bus_master_enabled;
  uint32_t bus_master_calls;
  MessageStatus bus_master_status;
};

struct TestDeviceMmio {
  ObjectId process;
  uint32_t capability_id;
  uint8_t config_type;
  uint32_t offset;
  uint8_t width;
  uint32_t value;
  uint32_t reads;
  uint32_t writes;
};

struct TestDevicePort {
  ObjectId process;
  uint32_t capability_id;
  uint16_t port;
  uint8_t width;
  uint32_t value;
  uint32_t reads;
  uint32_t writes;
};

struct TestProcessCreate {
  ObjectId caller;
  ooos::module::ProcessCreateRequest request;
  uint32_t calls;
};

MessageStatus CreateUserChild(
    void* context, ObjectId caller,
    const ooos::module::ProcessCreateRequest& request, ObjectId* out_process) {
  auto* create = static_cast<TestProcessCreate*>(context);
  create->caller = caller;
  create->request = request;
  ++create->calls;
  *out_process = 91;
  return MessageStatus::kOk;
}

MessageStatus ReadDeviceConfig(void* context, uint32_t capability_id,
                               uint16_t offset, uint8_t width,
                               uint32_t* out_value) {
  TestDevicePci* pci = static_cast<TestDevicePci*>(context);
  pci->capability_id = capability_id;
  pci->offset = offset;
  pci->width = width;
  ++pci->calls;
  *out_value = 0x10421AF4u;
  return MessageStatus::kOk;
}

MessageStatus SetDeviceBusMaster(void* context, ObjectId process,
                                 uint32_t capability_id, bool enabled) {
  auto* pci = static_cast<TestDevicePci*>(context);
  pci->bus_master_process = process;
  pci->bus_master_capability = capability_id;
  pci->bus_master_enabled = enabled;
  ++pci->bus_master_calls;
  return pci->bus_master_status;
}

MessageStatus ReadDeviceMmio(void* context, ObjectId process,
                             uint32_t capability_id,
                             uint8_t config_type, uint32_t offset,
                             uint8_t width, uint32_t* out_value) {
  TestDeviceMmio* mmio = static_cast<TestDeviceMmio*>(context);
  mmio->process = process;
  mmio->capability_id = capability_id;
  mmio->config_type = config_type;
  mmio->offset = offset;
  mmio->width = width;
  mmio->value = 0x1234;
  ++mmio->reads;
  *out_value = mmio->value;
  return MessageStatus::kOk;
}

MessageStatus WriteDeviceMmio(void* context, ObjectId process,
                              uint32_t capability_id,
                              uint8_t config_type, uint32_t offset,
                              uint8_t width, uint32_t value) {
  TestDeviceMmio* mmio = static_cast<TestDeviceMmio*>(context);
  mmio->process = process;
  mmio->capability_id = capability_id;
  mmio->config_type = config_type;
  mmio->offset = offset;
  mmio->width = width;
  mmio->value = value;
  ++mmio->writes;
  return MessageStatus::kOk;
}

MessageStatus ReadDevicePort(void* context, ObjectId process,
                             uint32_t capability_id, uint16_t port,
                             uint8_t width, uint32_t* out_value) {
  auto* device = static_cast<TestDevicePort*>(context);
  device->process = process;
  device->capability_id = capability_id;
  device->port = port;
  device->width = width;
  device->value = 0xAB;
  ++device->reads;
  *out_value = device->value;
  return MessageStatus::kOk;
}

MessageStatus WriteDevicePort(void* context, ObjectId process,
                              uint32_t capability_id, uint16_t port,
                              uint8_t width, uint32_t value) {
  auto* device = static_cast<TestDevicePort*>(context);
  device->process = process;
  device->capability_id = capability_id;
  device->port = port;
  device->width = width;
  device->value = value;
  ++device->writes;
  return MessageStatus::kOk;
}

MessageStatus AllocateDmaPage(void* context, ObjectId process,
                              uint32_t capability_id, uint64_t user_address,
                              uint64_t* out_iova) {
  TestDeviceDma* dma = static_cast<TestDeviceDma*>(context);
  dma->process = process;
  dma->capability_id = capability_id;
  dma->user_address = user_address;
  ++dma->allocations;
  *out_iova = 0x200000;
  return MessageStatus::kOk;
}

MessageStatus FreeDmaPage(void* context, ObjectId process,
                          uint32_t capability_id, uint64_t user_address) {
  TestDeviceDma* dma = static_cast<TestDeviceDma*>(context);
  dma->process = process;
  dma->capability_id = capability_id;
  dma->user_address = user_address;
  ++dma->frees;
  return MessageStatus::kOk;
}

bool RangeMapped(void* context, ObjectId process, uint64_t address,
                 uint64_t length) {
  (void)process;
  (void)length;
  TestRange* range = static_cast<TestRange*>(context);
  if (range->reject_all) return false;
  if (address == range->rejected_address) return false;
  return true;
}

bool RangeWritable(void* context, ObjectId process, uint64_t address,
                   uint64_t length) {
  if (!RangeMapped(context, process, address, length)) return false;
  TestRange* range = static_cast<TestRange*>(context);
  if (address == range->read_only_address) return false;
  return true;
}

constexpr uint64_t kBadAddress = 0x1000ULL;

struct Fixture {
  ProcessTable processes;
  NativeMessages messages;
  SyscallHandler handler;
  TestAllocator allocator;
  TestRange range;
  TestDeviceDma dma;
  TestDevicePci pci;
  TestDeviceMmio mmio;
  TestDevicePort port;
  TestProcessCreate create;
  ProcessId owner;
  ProcessId sender;
};

int Initialize(Fixture* fixture) {
  fixture->processes.Initialize();
  fixture->messages.Initialize(
      MessageMemory{&fixture->allocator, TestAllocate, TestFree},
      HandleMemory{&fixture->allocator, TestAllocate, TestFree},
      MessageUserCopy{nullptr, CopyBytes, CopyU32});
  fixture->range.rejected_address = kBadAddress;
  fixture->range.read_only_address = 0;
  fixture->range.reject_all = false;
  fixture->handler.Initialize(
      &fixture->processes, &fixture->messages,
      UserRangeCheck{&fixture->range, RangeMapped, RangeWritable},
      DeviceDmaOperations{&fixture->dma, AllocateDmaPage, FreeDmaPage},
      DevicePciOperations{&fixture->pci, ReadDeviceConfig,
                          SetDeviceBusMaster},
      DeviceMmioOperations{&fixture->mmio, ReadDeviceMmio,
                           WriteDeviceMmio},
      UserHeapOperations{nullptr, nullptr},
      UserProcessCreateOperations{&fixture->create, CreateUserChild},
      DevicePortOperations{&fixture->port, ReadDevicePort, WriteDevicePort});
  if (fixture->processes.Create(fixture->processes.RootProcess(),
                                Privilege::kUser, &fixture->owner) !=
      ProcessStatus::kOk) {
    return 1;
  }
  if (fixture->processes.Create(fixture->processes.RootProcess(),
                                Privilege::kUser, &fixture->sender) !=
      ProcessStatus::kOk) {
    return 1;
  }
  return 0;
}

void Shutdown(Fixture* fixture) {
  fixture->messages.Shutdown();
}

void SetRegisters(uint64_t* registers, uint64_t call, uint64_t arg0,
                  uint64_t arg1 = 0, uint64_t arg2 = 0, uint64_t arg3 = 0,
                  uint64_t arg4 = 0) {
  for (uint32_t index = 0; index < 15; ++index) registers[index] = 0;
  registers[14] = call;  // rax
  registers[8] = arg0;   // rdi
  registers[9] = arg1;   // rsi
  registers[12] = arg2;  // rdx
  registers[5] = arg3;   // r10
  registers[7] = arg4;   // r8
}

SyscallOutcome Invoke(Fixture* fixture, ProcessId caller, NativeSyscall call,
                      uint64_t arg0 = 0, uint64_t arg1 = 0, uint64_t arg2 = 0,
                      uint64_t arg3 = 0, uint64_t arg4 = 0) {
  uint64_t registers[15];
  SetRegisters(registers, static_cast<uint64_t>(call), arg0, arg1, arg2, arg3,
               arg4);
  return fixture->handler.Dispatch(caller, registers);
}

int UnknownSyscallNumber() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  uint64_t registers[15];
  SetRegisters(registers, 99, 0);
  const SyscallOutcome outcome = fixture.handler.Dispatch(fixture.owner,
                                                        registers);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidSyscallNumber);
  OOOS_CHECK(!outcome.blocked);
  OOOS_CHECK(outcome.wakes.Count() == 0);
  const SyscallOutcome null_outcome =
      fixture.handler.Dispatch(fixture.owner, nullptr);
  OOOS_CHECK(null_outcome.status == MessageStatus::kInvalidMessage);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int ProcessCreateValidatesAndDispatches() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  const uint8_t image[4] = {0x7f, 'E', 'L', 'F'};
  const char* argv[] = {"child"};
  ooos::module::ProcessCreateRequest request{
      sizeof(image), reinterpret_cast<uint64_t>(image), 1, 0,
      reinterpret_cast<uint64_t>(argv), 0};
  uint8_t encoded[ooos::module::kProcessCreateRequestBytes]{};
  OOOS_CHECK(ooos::module::EncodeProcessCreateRequest(request, encoded));
  ObjectId child = 0;
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kProcessCreate,
      reinterpret_cast<uint64_t>(encoded), reinterpret_cast<uint64_t>(&child));
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(child == 91 && fixture.create.calls == 1);
  OOOS_CHECK(fixture.create.caller == fixture.owner);
  OOOS_CHECK(fixture.create.request.image_bytes == sizeof(image));

  request.image_address = kBadAddress;
  OOOS_CHECK(ooos::module::EncodeProcessCreateRequest(request, encoded));
  child = 0;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kProcessCreate,
                   reinterpret_cast<uint64_t>(encoded),
                   reinterpret_cast<uint64_t>(&child));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  OOOS_CHECK(fixture.create.calls == 1 && child == 0);

  encoded[2] = 1;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kProcessCreate,
                   reinterpret_cast<uint64_t>(encoded),
                   reinterpret_cast<uint64_t>(&child));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  OOOS_CHECK(fixture.create.calls == 1);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int MalformedBuffers() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  OOOS_CHECK(fixture.messages.OpenSendHandle(fixture.sender, Privilege::kUser,
                                             endpoint, &send_handle) ==
             MessageStatus::kOk);
  OOOS_CHECK(receive_handle == 0 && send_handle == 0);

  uint8_t payload[4] = {1, 2, 3, 4};
  // A Send length over the limit is rejected before any copy.
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.sender, NativeSyscall::kSend, send_handle,
      reinterpret_cast<uint64_t>(payload), ooos::kMaximumMessageSize + 1);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  // A Send buffer outside user memory is rejected.
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kSend, send_handle,
                   kBadAddress, 1);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  // The rejected send did not queue a message.
  uint32_t ready = 1;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kPoll, receive_handle,
                   reinterpret_cast<uint64_t>(&ready));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && ready == 0);

  // Receive validates the length output first, then a non-zero buffer.
  uint32_t length = 0;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kReceive,
                   receive_handle, reinterpret_cast<uint64_t>(payload), 4,
                   kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kReceive,
                   receive_handle, kBadAddress, 4,
                   reinterpret_cast<uint64_t>(&length));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  // Zero capacity skips the buffer check but still requires the length output.
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kReceive,
                   receive_handle, 0, 0, reinterpret_cast<uint64_t>(&length));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && outcome.blocked);

  // Poll validates its ready output.
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kPoll,
                   receive_handle, kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);

  // CreateEndpoint and OpenSendHandle validate their outputs.
  uint32_t endpoint_output = 0;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kCreateEndpoint, 1,
                   kBadAddress, reinterpret_cast<uint64_t>(&endpoint_output));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kCreateEndpoint, 1,
                   reinterpret_cast<uint64_t>(&endpoint_output), kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kOpenSendHandle,
                   endpoint, kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  OOOS_CHECK(fixture.messages.Handles().Find(fixture.owner)->NextHandle() == 1);
  OOOS_CHECK(
      fixture.messages.Handles().Find(fixture.sender)->NextHandle() == 1);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int StaleHandles() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  OOOS_CHECK(fixture.messages.OpenSendHandle(fixture.sender, Privilege::kUser,
                                             endpoint, &send_handle) ==
             MessageStatus::kOk);
  uint8_t payload[2] = {7, 8};
  uint8_t buffer[4] = {};
  uint32_t length = 0;

  // A handle number that was never allocated.
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.sender, NativeSyscall::kSend, 999,
      reinterpret_cast<uint64_t>(payload), 2);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kPoll, 999,
                   reinterpret_cast<uint64_t>(&length));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kReceive, 999,
                   reinterpret_cast<uint64_t>(buffer), 4,
                   reinterpret_cast<uint64_t>(&length));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kWait, 999);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kClose, 999);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);

  // Wrong rights are reported as permission denied.
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kSend,
                   receive_handle, reinterpret_cast<uint64_t>(payload), 2);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kReceive,
                   send_handle, reinterpret_cast<uint64_t>(buffer), 4,
                   reinterpret_cast<uint64_t>(&length));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);

  // Close works once, then the same handle number stays closed.
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kClose, send_handle);
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kClose, send_handle);
  OOOS_CHECK(outcome.status == MessageStatus::kClosedHandle);
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kSend, send_handle,
                   reinterpret_cast<uint64_t>(payload), 2);
  OOOS_CHECK(outcome.status == MessageStatus::kClosedHandle);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int NormalAndBlockingFlow() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(receive_handle == 0);

  // CreateEndpoint writes the new handle and endpoint ID to user memory.
  uint32_t created_handle = 0xFFFFFFFFu;
  uint32_t created_endpoint = 0;
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kCreateEndpoint, 1,
      reinterpret_cast<uint64_t>(&created_handle),
      reinterpret_cast<uint64_t>(&created_endpoint));
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(created_handle == 1);
  OOOS_CHECK(created_endpoint != 0);

  // OpenSendHandle writes the new handle to user memory.
  uint32_t opened_handle = 0xFFFFFFFFu;
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kOpenSendHandle,
                   endpoint, reinterpret_cast<uint64_t>(&opened_handle));
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(opened_handle == 0);

  uint8_t payload[3] = {4, 5, 6};
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kSend,
                   opened_handle, reinterpret_cast<uint64_t>(payload), 3);
  OOOS_CHECK(outcome.status == MessageStatus::kOk && !outcome.blocked);

  uint32_t ready = 0;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kPoll,
                   receive_handle, reinterpret_cast<uint64_t>(&ready));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && ready == 1);

  uint8_t buffer[8] = {};
  uint32_t length = 0;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kReceive,
                   receive_handle, reinterpret_cast<uint64_t>(buffer), 8,
                   reinterpret_cast<uint64_t>(&length));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && !outcome.blocked);
  OOOS_CHECK(length == 3 && buffer[0] == 4 && buffer[2] == 6);

  // Wait on an empty endpoint blocks and is woken by Send.
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kWait,
                   receive_handle);
  OOOS_CHECK(outcome.status == MessageStatus::kOk && outcome.blocked);
  const uint8_t second_payload[2] = {9, 10};
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kSend,
                   opened_handle,
                   reinterpret_cast<uint64_t>(second_payload), 2);
  OOOS_CHECK(outcome.status == MessageStatus::kOk && !outcome.blocked);
  OOOS_CHECK(outcome.wakes.Count() == 1 &&
             outcome.wakes.At(0).process == fixture.owner &&
             outcome.wakes.At(0).status == MessageStatus::kOk);

  // Receive takes the queued message.
  length = 0;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kReceive,
                   receive_handle, reinterpret_cast<uint64_t>(buffer), 8,
                   reinterpret_cast<uint64_t>(&length));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && !outcome.blocked);
  OOOS_CHECK(length == 2 && buffer[1] == 10);

  // An empty endpoint makes Receive block. The sender copies into the saved
  // buffer and length addresses through the copy adapter.
  uint8_t blocked_buffer[8] = {};
  uint32_t blocked_length = 0;
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kReceive,
                   receive_handle,
                   reinterpret_cast<uint64_t>(blocked_buffer), 8,
                   reinterpret_cast<uint64_t>(&blocked_length));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && outcome.blocked);
  const uint8_t third_payload[2] = {11, 12};
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kSend,
                   opened_handle,
                   reinterpret_cast<uint64_t>(third_payload), 2);
  OOOS_CHECK(outcome.status == MessageStatus::kOk && !outcome.blocked);
  OOOS_CHECK(outcome.wakes.Count() == 1 &&
             outcome.wakes.At(0).process == fixture.owner &&
             outcome.wakes.At(0).status == MessageStatus::kOk);
  OOOS_CHECK(blocked_length == 2 && blocked_buffer[0] == 11 &&
             blocked_buffer[1] == 12);

  // A full sender channel makes Send block.
  static uint8_t full[ooos::kMaximumMessageSize];
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kSend,
                   opened_handle, reinterpret_cast<uint64_t>(full),
                   ooos::kMaximumMessageSize);
  OOOS_CHECK(outcome.status == MessageStatus::kOk && !outcome.blocked);
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kSend,
                   opened_handle, reinterpret_cast<uint64_t>(payload), 3);
  OOOS_CHECK(outcome.status == MessageStatus::kOk && outcome.blocked);

  // Close closes the send handle only.
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kClose,
                   opened_handle);
  OOOS_CHECK(outcome.status == MessageStatus::kOk);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int ReadOnlyOutputBuffers() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  OOOS_CHECK(fixture.messages.OpenSendHandle(fixture.sender, Privilege::kUser,
                                             endpoint, &send_handle) ==
             MessageStatus::kOk);

  uint32_t out = 0;
  fixture.range.read_only_address = reinterpret_cast<uint64_t>(&out);
  // Output-only syscall arguments are rejected when the page is not writable.
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kCreateEndpoint, 1,
      reinterpret_cast<uint64_t>(&out), reinterpret_cast<uint64_t>(&out));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kOpenSendHandle,
                   endpoint, reinterpret_cast<uint64_t>(&out));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kPoll,
                   receive_handle, reinterpret_cast<uint64_t>(&out));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kReceive,
                   receive_handle, 0, 0, reinterpret_cast<uint64_t>(&out));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  // Send's input buffer only needs to be readable.
  uint8_t payload[1] = {7};
  outcome = Invoke(&fixture, fixture.sender, NativeSyscall::kSend, send_handle,
                   reinterpret_cast<uint64_t>(payload), 1);
  OOOS_CHECK(outcome.status == MessageStatus::kOk);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int OpenSendHandlePrivilege() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  Handle receive_handle = 0;
  EndpointId private_endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, false,
                                             &receive_handle,
                                             &private_endpoint) ==
             MessageStatus::kOk);

  uint32_t opened_handle = 0xFFFFFFFFu;
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.sender, NativeSyscall::kOpenSendHandle,
      private_endpoint, reinterpret_cast<uint64_t>(&opened_handle));
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  OOOS_CHECK(opened_handle == 0xFFFFFFFFu);

  // The root process has kernel privilege and can open a send handle for a
  // private endpoint.
  const ProcessId root = fixture.processes.RootProcess();
  outcome = Invoke(&fixture, root, NativeSyscall::kOpenSendHandle,
                   private_endpoint, reinterpret_cast<uint64_t>(&opened_handle),
                   kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(opened_handle == 0);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int ReceiveWithSenderReportsIdentity() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  Handle receive_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &receive_handle, &endpoint) ==
             MessageStatus::kOk);
  Handle send_handle = 0;
  ObjectId endpoint_owner = 0;
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.sender, NativeSyscall::kOpenSendHandleWithOwner, endpoint,
      reinterpret_cast<uint64_t>(&send_handle),
      reinterpret_cast<uint64_t>(&endpoint_owner));
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(endpoint_owner == fixture.owner);
  outcome = Invoke(&fixture, fixture.sender,
                   NativeSyscall::kOpenSendHandleWithOwner,
                   endpoint, reinterpret_cast<uint64_t>(&send_handle),
                   kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);

  const uint8_t payload[] = {0x41, 0x42};
  OOOS_CHECK(Invoke(&fixture, fixture.sender, NativeSyscall::kSend, send_handle,
                    reinterpret_cast<uint64_t>(payload), sizeof(payload))
                 .status == MessageStatus::kOk);
  uint8_t received[sizeof(payload)]{};
  uint32_t length = 0;
  ObjectId sender = 0;
  outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kReceiveWithSender,
      receive_handle, reinterpret_cast<uint64_t>(received), sizeof(received),
      reinterpret_cast<uint64_t>(&length), kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kReceiveWithSender,
      receive_handle, reinterpret_cast<uint64_t>(received), sizeof(received),
      reinterpret_cast<uint64_t>(&length), reinterpret_cast<uint64_t>(&sender));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && !outcome.blocked);
  OOOS_CHECK(length == sizeof(payload) && sender == fixture.sender);
  OOOS_CHECK(received[0] == payload[0] && received[1] == payload[1]);

  length = 0;
  sender = 0;
  outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kReceiveWithSender,
      receive_handle, reinterpret_cast<uint64_t>(received), sizeof(received),
      reinterpret_cast<uint64_t>(&length), reinterpret_cast<uint64_t>(&sender));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && outcome.blocked);
  const uint8_t next[] = {0x43};
  WakeList wakes;
  OOOS_CHECK(fixture.messages.Send(fixture.sender, send_handle, next,
                                   sizeof(next), &wakes) == MessageStatus::kOk);
  OOOS_CHECK(wakes.Count() == 1 && wakes.At(0).process == fixture.owner);
  OOOS_CHECK(length == sizeof(next) && sender == fixture.sender);
  OOOS_CHECK(received[0] == next[0]);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int DeviceDmaSyscallsRequireAssignedDeviceHandle() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  auto* handles = fixture.messages.Handles().GetOrCreate(fixture.owner);
  OOOS_CHECK(handles != nullptr);
  Handle device_handle = 0;
  OOOS_CHECK(handles->AddDevice(0x41, &device_handle) == MessageStatus::kOk);
  Handle endpoint_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &endpoint_handle, &endpoint) ==
             MessageStatus::kOk);

  uint64_t iova = 0;
  constexpr uint64_t kUserAddress = 0x80000000;
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kDeviceDmaAllocate,
      device_handle, kUserAddress, reinterpret_cast<uint64_t>(&iova));
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(iova == 0x200000);
  OOOS_CHECK(fixture.dma.allocations == 1);
  OOOS_CHECK(fixture.dma.process == fixture.owner);
  OOOS_CHECK(fixture.dma.capability_id == 0x41);
  OOOS_CHECK(fixture.dma.user_address == kUserAddress);

  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceDmaAllocate,
                   endpoint_handle, kUserAddress,
                   reinterpret_cast<uint64_t>(&iova));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceDmaAllocate,
                   device_handle, kUserAddress + 1,
                   reinterpret_cast<uint64_t>(&iova));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceDmaAllocate,
                   device_handle, kUserAddress, kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  OOOS_CHECK(fixture.dma.allocations == 1);

  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceDmaFree,
                   device_handle, kUserAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(fixture.dma.frees == 1);
  OOOS_CHECK(fixture.dma.capability_id == 0x41);
  OOOS_CHECK(fixture.dma.user_address == kUserAddress);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int DevicePciConfigReadIsBoundedAndTyped() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  auto* handles = fixture.messages.Handles().GetOrCreate(fixture.owner);
  OOOS_CHECK(handles != nullptr);
  Handle device_handle = 0;
  OOOS_CHECK(handles->AddDevice(0x41, &device_handle) == MessageStatus::kOk);
  Handle endpoint_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &endpoint_handle, &endpoint) ==
             MessageStatus::kOk);

  uint32_t value = 0;
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kDevicePciConfigRead,
      device_handle, 0, 4, reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(value == 0x10421AF4u);
  OOOS_CHECK(fixture.pci.calls == 1);
  OOOS_CHECK(fixture.pci.capability_id == 0x41);
  OOOS_CHECK(fixture.pci.offset == 0 && fixture.pci.width == 4);

  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePciConfigRead,
                   endpoint_handle, 0, 4,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePciConfigRead,
                   device_handle, 0x10000, 4,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePciConfigRead,
                   device_handle, 2, 4,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePciConfigRead,
                   device_handle, 254, 4,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePciConfigRead,
                   device_handle, 0, 4, kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  OOOS_CHECK(fixture.pci.calls == 1);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int DeviceMmioDispatchRequiresDeviceAndRegion() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  auto* handles = fixture.messages.Handles().GetOrCreate(fixture.owner);
  OOOS_CHECK(handles != nullptr);
  Handle device_handle = 0;
  OOOS_CHECK(handles->AddDevice(0x41, &device_handle) == MessageStatus::kOk);
  Handle endpoint_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &endpoint_handle, &endpoint) ==
             MessageStatus::kOk);

  uint32_t value = 0;
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kDeviceMmioRead, device_handle,
      1, 0x20, 4, reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(value == 0x1234 && fixture.mmio.reads == 1);
  OOOS_CHECK(fixture.mmio.capability_id == 0x41 &&
             fixture.mmio.process == fixture.owner &&
             fixture.mmio.config_type == 1 && fixture.mmio.offset == 0x20 &&
             fixture.mmio.width == 4);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceMmioWrite,
                   device_handle, 2, 0x10, 2, 0xABCD);
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(fixture.mmio.writes == 1 && fixture.mmio.value == 0xABCD &&
             fixture.mmio.config_type == 2 && fixture.mmio.width == 2);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceMmioRead,
                   endpoint_handle, 1, 0, 4,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceMmioRead,
                   device_handle, 0, 0, 4,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceMmioRead,
                   device_handle, 5, 0, 4,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceMmioRead,
                   device_handle, 1, 0, 4, kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDeviceMmioWrite,
                   device_handle, 1, 0, 4, 0x100000000ULL);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  OOOS_CHECK(fixture.mmio.reads == 1 && fixture.mmio.writes == 1);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int DeviceBusMasterDispatchRequiresDeviceAndBoolean() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  auto* handles = fixture.messages.Handles().GetOrCreate(fixture.owner);
  OOOS_CHECK(handles != nullptr);
  Handle device_handle = 0;
  OOOS_CHECK(handles->AddDevice(0x41, &device_handle) == MessageStatus::kOk);
  Handle endpoint_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &endpoint_handle, &endpoint) ==
             MessageStatus::kOk);
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kDevicePciSetBusMaster,
      device_handle, 1);
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(fixture.pci.bus_master_calls == 1 &&
             fixture.pci.bus_master_process == fixture.owner &&
             fixture.pci.bus_master_capability == 0x41 &&
             fixture.pci.bus_master_enabled);
  outcome = Invoke(&fixture, fixture.owner,
                   NativeSyscall::kDevicePciSetBusMaster, device_handle, 2);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner,
                   NativeSyscall::kDevicePciSetBusMaster, endpoint_handle, 0);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  OOOS_CHECK(fixture.pci.bus_master_calls == 1);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int DevicePortDispatchRequiresDeviceAndValidArguments() {
  Fixture fixture{};
  OOOS_CHECK(Initialize(&fixture) == 0);
  auto* handles = fixture.messages.Handles().GetOrCreate(fixture.owner);
  OOOS_CHECK(handles != nullptr);
  Handle device_handle = 0;
  OOOS_CHECK(handles->AddDevice(0x52, &device_handle) == MessageStatus::kOk);
  Handle endpoint_handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(fixture.owner, true,
                                             &endpoint_handle, &endpoint) ==
             MessageStatus::kOk);
  uint32_t value = 0;
  SyscallOutcome outcome = Invoke(
      &fixture, fixture.owner, NativeSyscall::kDevicePortRead, device_handle,
      0x60, 1, reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kOk && value == 0xAB);
  OOOS_CHECK(fixture.port.reads == 1 && fixture.port.process == fixture.owner &&
             fixture.port.capability_id == 0x52 && fixture.port.port == 0x60 &&
             fixture.port.width == 1);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePortWrite,
                   device_handle, 0x64, 1, 0xD4);
  OOOS_CHECK(outcome.status == MessageStatus::kOk);
  OOOS_CHECK(fixture.port.writes == 1 && fixture.port.port == 0x64 &&
             fixture.port.value == 0xD4);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePortRead,
                   endpoint_handle, 0x60, 1,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidHandle);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePortRead,
                   device_handle, 0x10000, 1,
                   reinterpret_cast<uint64_t>(&value));
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePortWrite,
                   device_handle, 0x60, 1, 0x100000000ULL);
  OOOS_CHECK(outcome.status == MessageStatus::kInvalidMessage);
  outcome = Invoke(&fixture, fixture.owner, NativeSyscall::kDevicePortRead,
                   device_handle, 0x60, 1, kBadAddress);
  OOOS_CHECK(outcome.status == MessageStatus::kPermissionDenied);
  OOOS_CHECK(fixture.port.reads == 1 && fixture.port.writes == 1);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"syscall_handler.process_create_validates_and_dispatches",
       ProcessCreateValidatesAndDispatches},
      {"syscall_handler.unknown_syscall_number", UnknownSyscallNumber},
      {"syscall_handler.malformed_buffers", MalformedBuffers},
      {"syscall_handler.stale_handles", StaleHandles},
      {"syscall_handler.normal_and_blocking_flow", NormalAndBlockingFlow},
      {"syscall_handler.open_send_handle_privilege", OpenSendHandlePrivilege},
      {"syscall_handler.read_only_output_buffers", ReadOnlyOutputBuffers},
      {"syscall_handler.receive_with_sender", ReceiveWithSenderReportsIdentity},
      {"syscall_handler.device_dma_requires_assigned_handle",
       DeviceDmaSyscallsRequireAssignedDeviceHandle},
      {"syscall_handler.device_pci_config_is_bounded",
       DevicePciConfigReadIsBoundedAndTyped},
      {"syscall_handler.device_mmio_dispatch_is_scoped",
       DeviceMmioDispatchRequiresDeviceAndRegion},
      {"syscall_handler.device_bus_master_dispatch_is_scoped",
       DeviceBusMasterDispatchRequiresDeviceAndBoolean},
      {"syscall_handler.device_port_dispatch_is_scoped",
       DevicePortDispatchRequiresDeviceAndValidArguments},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
