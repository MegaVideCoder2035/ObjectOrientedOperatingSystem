#ifndef OOOS_KERNEL_PROCESS_LAUNCH_H_
#define OOOS_KERNEL_PROCESS_LAUNCH_H_

#include <stdint.h>

#include "ooos/handle.h"
#include "ooos/object.h"
#include "ooos/process.h"

namespace ooos {

// Startup info block written to a new process before it first runs. Versions
// 2 and 3 retain the service launch layout. Version 4 appends an optional
// trusted peer ID and argv/environment vectors and strings for C applications.
// All fields are little-endian; v4 vector pointers are child virtual addresses.
struct StartupInfoLayout {
  static constexpr uint32_t kVersion = 2;
  static constexpr uint32_t kTrustedPeerVersion = 3;
  static constexpr uint32_t kApplicationVersion = 4;
  static constexpr uint32_t kVersionOffset = 0;
  static constexpr uint32_t kHandleCountOffset = 4;
  static constexpr uint32_t kDiscoveryEndpointOffset = 8;
  static constexpr uint32_t kHandlesOffset = 12;
  static constexpr uint32_t kHeaderBytes = 12;
  static constexpr uint32_t kTrustedPeerBytes = 8;
  static constexpr uint32_t kApplicationHeaderBytes = 24;
  static constexpr uint32_t kMaximumArguments = 32;
  static constexpr uint32_t kMaximumArgumentBytes = 2048;
  static constexpr uint32_t kMaximumBytes = 4096;
  static constexpr uint32_t kArgcOffset = 0;
  static constexpr uint32_t kEnvironmentCountOffset = 4;
  static constexpr uint32_t kArgvOffset = 8;
  static constexpr uint32_t kEnvironmentOffset = 12;
  static constexpr uint32_t kStringsOffset = 16;
  static constexpr uint32_t kStringsBytesOffset = 20;
  static constexpr uint64_t kUserCodeSegment = 0x23;
  static constexpr uint64_t kUserStackSegment = 0x2B;
  static constexpr uint64_t kUserRflags = 0x202;
};

struct ProcessLaunchArguments {
  uint32_t argc;
  const char* const* argv;
  uint32_t environment_count;
  const char* const* environment;
};

// Writes bytes into a process's user memory. The kernel adapter switches to
// the target address space. Host tests write to a local buffer.
struct ProcessMemoryWriter {
  void* context;
  bool (*write_bytes)(void* context, ObjectId process, uint64_t address,
                      const uint8_t* bytes, uint32_t length);
};

// Kernel-only process launcher. The launcher creates the process, maps its
// image, and installs any initial handles in the child handle table. Launch
// then writes the startup info block, sets the first user context, and
// enqueues the process. There is no user launch syscall in version 1.
class ProcessLauncher {
 public:
  ProcessLauncher() = default;
  void Initialize(ProcessTable* processes, Scheduler* scheduler,
                  ProcessHandleTables* handles);

  // `process` must be a new runnable process that has not run yet. Its handle
  // table must hold only open initial handles, numbered from 0 in order.
  ProcessStatus Launch(ProcessId process, uint64_t entry_point,
                       uint64_t stack_pointer, uint64_t startup_info_address,
                       const ProcessMemoryWriter& writer,
                       uint32_t discovery_endpoint = 0,
                       ProcessId trusted_peer_process = 0,
                       const ProcessLaunchArguments* arguments = nullptr);

 private:
  ProcessTable* processes_ = nullptr;
  Scheduler* scheduler_ = nullptr;
  ProcessHandleTables* handles_ = nullptr;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_PROCESS_LAUNCH_H_
