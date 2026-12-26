#ifndef OOOS_KERNEL_PROCESS_LAUNCH_H_
#define OOOS_KERNEL_PROCESS_LAUNCH_H_

#include <stdint.h>

#include "ooos/handle.h"
#include "ooos/object.h"
#include "ooos/process.h"

namespace ooos {

// Startup info block that the kernel writes into a new process's address
// space before the process first runs. The layout is little-endian:
//   offset 0: u32 version (2, or 3 when a trusted peer is bound)
//   offset 4: u32 handle_count
//   offset 8: u32 discovery endpoint ID (0 means none)
//   offset 12: handle_count u32 initial handle numbers, in handle order.
//              Entries may be endpoint handles or kernel-assigned device
//              capability handles.
//   version 3 only: trusted peer process ID u64 after the handle array
// See docs/protocols/native_message_abi.md, "Process launch contract".
struct StartupInfoLayout {
  static constexpr uint32_t kVersion = 2;
  static constexpr uint32_t kTrustedPeerVersion = 3;
  static constexpr uint32_t kVersionOffset = 0;
  static constexpr uint32_t kHandleCountOffset = 4;
  static constexpr uint32_t kDiscoveryEndpointOffset = 8;
  static constexpr uint32_t kHandlesOffset = 12;
  static constexpr uint32_t kHeaderBytes = 12;
  static constexpr uint32_t kTrustedPeerBytes = 8;
  static constexpr uint64_t kUserCodeSegment = 0x23;
  static constexpr uint64_t kUserStackSegment = 0x2B;
  static constexpr uint64_t kUserRflags = 0x202;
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
                       ProcessId trusted_peer_process = 0);

 private:
  ProcessTable* processes_ = nullptr;
  Scheduler* scheduler_ = nullptr;
  ProcessHandleTables* handles_ = nullptr;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_PROCESS_LAUNCH_H_
