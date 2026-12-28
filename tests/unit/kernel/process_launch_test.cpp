#include <cstdint>
#include <cstdlib>

#include "ooos/native_messages.h"
#include "ooos/process_launch.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

using ooos::EndpointId;
using ooos::Handle;
using ooos::HandleMemory;
using ooos::HandleTable;
using ooos::MessageMemory;
using ooos::MessageStatus;
using ooos::NativeMessages;
using ooos::ObjectId;
using ooos::Privilege;
using ooos::ProcessHandleTables;
using ooos::ProcessLaunchArguments;
using ooos::ProcessId;
using ooos::ProcessInfo;
using ooos::ProcessLauncher;
using ooos::ProcessMemoryWriter;
using ooos::ProcessState;
using ooos::ProcessStatus;
using ooos::ProcessTable;
using ooos::Scheduler;
using ooos::StartupInfoLayout;

constexpr uint64_t kUserEntry = 0x8000000000ULL;
constexpr uint64_t kStackTop = 0x8000002000ULL;
constexpr uint64_t kStartupAddress = 0x8000009000ULL;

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

struct TestWriter {
  uint8_t bytes[256];
  bool fail;
  bool reject_address;
  uint32_t calls;
};

bool WriteBytes(void* context, ObjectId process, uint64_t address,
                const uint8_t* bytes, uint32_t length) {
  (void)process;
  TestWriter* writer = static_cast<TestWriter*>(context);
  if (writer->fail) return false;
  if (writer->reject_address || address < kStartupAddress) return false;
  const uint64_t offset = address - kStartupAddress;
  if (offset + length > sizeof(writer->bytes)) return false;
  for (uint32_t index = 0; index < length; ++index) {
    writer->bytes[offset + index] = bytes[index];
  }
  ++writer->calls;
  return true;
}

ProcessMemoryWriter MakeWriter(TestWriter* writer) {
  return ProcessMemoryWriter{writer, WriteBytes};
}

struct Fixture {
  ProcessTable processes;
  Scheduler scheduler;
  NativeMessages messages;
  ProcessLauncher launcher;
  TestAllocator allocator;
};

void Initialize(Fixture* fixture) {
  fixture->processes.Initialize();
  fixture->scheduler.Initialize(&fixture->processes);
  fixture->messages.Initialize(MessageMemory{&fixture->allocator, TestAllocate,
                                             TestFree},
                               HandleMemory{&fixture->allocator, TestAllocate,
                                            TestFree});
  fixture->launcher.Initialize(&fixture->processes, &fixture->scheduler,
                               &fixture->messages.Handles());
}

void Shutdown(Fixture* fixture) {
  fixture->messages.Shutdown();
}

bool AllRegistersZeroExcept(const ProcessInfo::UserContext& context,
                            uint32_t exception_index, uint64_t exception_value) {
  for (uint32_t index = 0; index < 15; ++index) {
    const uint64_t expected = index == exception_index ? exception_value : 0;
    if (context.registers[index] != expected) return false;
  }
  return true;
}

int LaunchSetsContextAndEmptyStartupBlock() {
  Fixture fixture{};
  Initialize(&fixture);
  ProcessId child = 0;
  OOOS_CHECK(fixture.processes.Create(fixture.processes.RootProcess(),
                                      Privilege::kUser, &child) ==
             ProcessStatus::kOk);

  TestWriter writer{};
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer)) ==
             ProcessStatus::kOk);
  OOOS_CHECK(ooos::wire::Read32(&writer.bytes[StartupInfoLayout::kVersionOffset]) ==
             StartupInfoLayout::kVersion);
  OOOS_CHECK(
      ooos::wire::Read32(&writer.bytes[StartupInfoLayout::kHandleCountOffset]) ==
      0);
  OOOS_CHECK(ooos::wire::Read32(
                 &writer.bytes[StartupInfoLayout::kDiscoveryEndpointOffset]) ==
             0);
  OOOS_CHECK(writer.calls == 1);

  ProcessInfo info{};
  OOOS_CHECK(fixture.processes.Get(child, &info));
  OOOS_CHECK(info.state == ProcessState::kRunnable);
  OOOS_CHECK(info.user_context.valid);
  OOOS_CHECK(info.user_context.rip == kUserEntry);
  OOOS_CHECK(info.user_context.rsp == kStackTop);
  OOOS_CHECK(info.user_context.cs == StartupInfoLayout::kUserCodeSegment);
  OOOS_CHECK(info.user_context.ss == StartupInfoLayout::kUserStackSegment);
  OOOS_CHECK(info.user_context.rflags == StartupInfoLayout::kUserRflags);
  // rdi (registers[8]) points to the startup info block.
  OOOS_CHECK(AllRegistersZeroExcept(info.user_context, 8, kStartupAddress));
  OOOS_CHECK(fixture.scheduler.ScheduleNext() == child);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int LaunchWithInitialHandles() {
  Fixture fixture{};
  Initialize(&fixture);
  ProcessId child = 0;
  OOOS_CHECK(fixture.processes.Create(fixture.processes.RootProcess(),
                                      Privilege::kUser, &child) ==
             ProcessStatus::kOk);
  Handle first = 0;
  Handle second = 0;
  EndpointId first_endpoint = 0;
  EndpointId second_endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(child, true, &first,
                                             &first_endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(fixture.messages.CreateEndpoint(child, true, &second,
                                             &second_endpoint) ==
             MessageStatus::kOk);
  HandleTable* handles = fixture.messages.Handles().Find(child);
  OOOS_CHECK(handles != nullptr);
  Handle device = 0;
  OOOS_CHECK(handles->AddDevice(0x41, &device) == MessageStatus::kOk);
  OOOS_CHECK(first == 0 && second == 1 && device == 2);

  TestWriter writer{};
  constexpr uint32_t kDiscoveryEndpoint = 0x00030001u;
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer),
                                     kDiscoveryEndpoint,
                                     fixture.processes.RootProcess()) ==
             ProcessStatus::kOk);
  OOOS_CHECK(ooos::wire::Read32(&writer.bytes[StartupInfoLayout::kVersionOffset]) ==
             StartupInfoLayout::kTrustedPeerVersion);
  OOOS_CHECK(
      ooos::wire::Read32(&writer.bytes[StartupInfoLayout::kHandleCountOffset]) ==
      3);
  OOOS_CHECK(ooos::wire::Read32(
                 &writer.bytes[StartupInfoLayout::kDiscoveryEndpointOffset]) ==
             kDiscoveryEndpoint);
  ProcessInfo launched_info{};
  OOOS_CHECK(fixture.processes.Get(child, &launched_info));
  OOOS_CHECK(launched_info.discovery_endpoint == kDiscoveryEndpoint);
  OOOS_CHECK(ooos::wire::Read32(&writer.bytes[StartupInfoLayout::kHandlesOffset]) ==
             0);
  OOOS_CHECK(
      ooos::wire::Read32(&writer.bytes[StartupInfoLayout::kHandlesOffset + 4]) ==
      1);
  OOOS_CHECK(ooos::wire::Read32(
                 &writer.bytes[StartupInfoLayout::kHandlesOffset + 8]) == 2);
  OOOS_CHECK(ooos::wire::Read64(
                 &writer.bytes[StartupInfoLayout::kHandlesOffset + 12]) ==
             fixture.processes.RootProcess());
  uint32_t capability_id = 0;
  OOOS_CHECK(handles->ResolveDevice(device, &capability_id) ==
             MessageStatus::kOk);
  OOOS_CHECK(capability_id == 0x41);
  OOOS_CHECK(writer.calls == 1);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int LaunchWithApplicationArguments() {
  Fixture fixture{};
  Initialize(&fixture);
  ProcessId child = 0;
  OOOS_CHECK(fixture.processes.Create(fixture.processes.RootProcess(),
                                      Privilege::kUser, &child) ==
             ProcessStatus::kOk);
  const char* argv[] = {"coast", "north bay"};
  const char* environment[] = {"MODE=survey"};
  const ProcessLaunchArguments arguments{2, argv, 1, environment};
  TestWriter writer{};
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer), 0,
                                     fixture.processes.RootProcess(),
                                     &arguments) == ProcessStatus::kOk);
  OOOS_CHECK(ooos::wire::Read32(&writer.bytes[0]) ==
             StartupInfoLayout::kApplicationVersion);
  const uint32_t extension = StartupInfoLayout::kHandlesOffset +
                             StartupInfoLayout::kTrustedPeerBytes;
  OOOS_CHECK(ooos::wire::Read64(
                 &writer.bytes[StartupInfoLayout::kHandlesOffset]) ==
             fixture.processes.RootProcess());
  const uint32_t argc = ooos::wire::Read32(
      &writer.bytes[extension + StartupInfoLayout::kArgcOffset]);
  const uint32_t envc = ooos::wire::Read32(
      &writer.bytes[extension + StartupInfoLayout::kEnvironmentCountOffset]);
  const uint32_t argv_offset = ooos::wire::Read32(
      &writer.bytes[extension + StartupInfoLayout::kArgvOffset]);
  const uint32_t env_offset = ooos::wire::Read32(
      &writer.bytes[extension + StartupInfoLayout::kEnvironmentOffset]);
  const uint32_t strings_offset = ooos::wire::Read32(
      &writer.bytes[extension + StartupInfoLayout::kStringsOffset]);
  OOOS_CHECK(argc == 2 && envc == 1);
  OOOS_CHECK(argv_offset ==
             ((extension + StartupInfoLayout::kApplicationHeaderBytes + 7) &
              ~uint32_t{7}));
  OOOS_CHECK(env_offset == argv_offset + 3 * sizeof(uint64_t));
  OOOS_CHECK(strings_offset == env_offset + 2 * sizeof(uint64_t));
  OOOS_CHECK(ooos::wire::Read64(&writer.bytes[argv_offset]) ==
             kStartupAddress + strings_offset);
  OOOS_CHECK(ooos::wire::Read64(&writer.bytes[argv_offset + 8]) ==
             kStartupAddress + strings_offset + sizeof("coast"));
  OOOS_CHECK(ooos::wire::Read64(&writer.bytes[argv_offset + 16]) == 0);
  OOOS_CHECK(ooos::wire::Read64(&writer.bytes[env_offset]) ==
             kStartupAddress + strings_offset + sizeof("coast") +
                 sizeof("north bay"));
  OOOS_CHECK(ooos::wire::Read64(&writer.bytes[env_offset + 8]) == 0);
  OOOS_CHECK(ooos::wire::Read32(&writer.bytes[extension +
      StartupInfoLayout::kStringsBytesOffset]) ==
      sizeof("coast") + sizeof("north bay") + sizeof("MODE=survey"));
  OOOS_CHECK(writer.bytes[strings_offset] == 'c');
  OOOS_CHECK(writer.bytes[strings_offset + sizeof("coast")] == 'n');
  OOOS_CHECK(writer.bytes[strings_offset + sizeof("coast") +
                          sizeof("north bay")] == 'M');
  OOOS_CHECK(writer.calls == 1);
  OOOS_CHECK(fixture.processes.SetExitStatus(child, 23) == ProcessStatus::kOk);
  ProcessInfo info{};
  OOOS_CHECK(fixture.processes.Get(child, &info));
  OOOS_CHECK(info.exit_status == 23);
  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int RejectsInvalidLaunch() {
  Fixture fixture{};
  Initialize(&fixture);
  ProcessId child = 0;
  OOOS_CHECK(fixture.processes.Create(fixture.processes.RootProcess(),
                                      Privilege::kUser, &child) ==
             ProcessStatus::kOk);
  TestWriter writer{};

  OOOS_CHECK(fixture.launcher.Launch(999, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer)) ==
             ProcessStatus::kInvalidProcess);
  OOOS_CHECK(fixture.launcher.Launch(child, 0, kStackTop, kStartupAddress,
                                     MakeWriter(&writer)) ==
             ProcessStatus::kInvalidProcess);
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, 0, kStartupAddress,
                                     MakeWriter(&writer)) ==
             ProcessStatus::kInvalidProcess);
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop, 0,
                                     MakeWriter(&writer)) ==
             ProcessStatus::kInvalidStartupInfo);
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress,
                                     ProcessMemoryWriter{nullptr, nullptr}) ==
             ProcessStatus::kInvalidStartupInfo);
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     ~uint64_t{0} - 8,
                                     MakeWriter(&writer)) ==
             ProcessStatus::kInvalidStartupInfo);
  OOOS_CHECK(writer.calls == 0);

  // A failed write leaves the process without context and not enqueued.
  writer.fail = true;
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer)) ==
             ProcessStatus::kInvalidStartupInfo);
  ProcessInfo info{};
  OOOS_CHECK(fixture.processes.Get(child, &info));
  OOOS_CHECK(!info.user_context.valid);
  OOOS_CHECK(fixture.scheduler.ScheduleNext() == 0);

  writer.fail = false;
  writer.reject_address = true;
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer)) ==
             ProcessStatus::kInvalidStartupInfo);
  writer.reject_address = false;
  OOOS_CHECK(!fixture.processes.Get(child, &info) || !info.user_context.valid);

  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer)) ==
             ProcessStatus::kOk);
  // A launched process cannot be launched again.
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer)) ==
             ProcessStatus::kInvalidState);

  // A blocked or exited process cannot be launched.
  ProcessId blocked = 0;
  OOOS_CHECK(fixture.processes.Create(fixture.processes.RootProcess(),
                                      Privilege::kUser, &blocked) ==
             ProcessStatus::kOk);
  OOOS_CHECK(fixture.processes.SetState(blocked, ProcessState::kBlocked) ==
             ProcessStatus::kOk);
  OOOS_CHECK(fixture.launcher.Launch(blocked, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer)) ==
             ProcessStatus::kInvalidState);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int RejectsClosedInitialHandle() {
  Fixture fixture{};
  Initialize(&fixture);
  ProcessId child = 0;
  OOOS_CHECK(fixture.processes.Create(fixture.processes.RootProcess(),
                                      Privilege::kUser, &child) ==
             ProcessStatus::kOk);
  Handle handle = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(fixture.messages.CreateEndpoint(child, true, &handle, &endpoint) ==
             MessageStatus::kOk);
  OOOS_CHECK(fixture.messages.CloseHandle(child, handle) == MessageStatus::kOk);

  // An initial handle was closed before launch. The launch contract requires
  // the initial handles to be open and numbered from 0 in order.
  TestWriter writer{};
  OOOS_CHECK(fixture.launcher.Launch(child, kUserEntry, kStackTop,
                                     kStartupAddress, MakeWriter(&writer)) ==
             ProcessStatus::kInvalidState);

  Shutdown(&fixture);
  OOOS_CHECK(fixture.allocator.frees == fixture.allocator.allocations);
  return 0;
}

int LaunchRejectsUninitializedLauncher() {
  ProcessLauncher launcher;
  TestWriter writer{};
  OOOS_CHECK(launcher.Launch(2, kUserEntry, kStackTop, kStartupAddress,
                             MakeWriter(&writer)) ==
             ProcessStatus::kInvalidProcess);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"process_launch.launch_sets_context_and_empty_startup_block",
       LaunchSetsContextAndEmptyStartupBlock},
      {"process_launch.launch_with_initial_handles",
       LaunchWithInitialHandles},
      {"process_launch.launch_with_application_arguments",
       LaunchWithApplicationArguments},
      {"process_launch.rejects_invalid_launch", RejectsInvalidLaunch},
      {"process_launch.rejects_closed_initial_handle",
       RejectsClosedInitialHandle},
      {"process_launch.rejects_uninitialized_launcher",
       LaunchRejectsUninitializedLauncher},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
