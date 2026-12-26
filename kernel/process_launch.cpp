#include "ooos/process_launch.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

bool WriteU32(const ProcessMemoryWriter& writer, ObjectId process,
              uint64_t address, uint32_t value) {
  uint8_t bytes[4];
  wire::Write32(bytes, value);
  return writer.write_bytes(writer.context, process, address, bytes,
                            sizeof(bytes));
}

bool WriteU64(const ProcessMemoryWriter& writer, ObjectId process,
              uint64_t address, uint64_t value) {
  uint8_t bytes[8];
  wire::Write64(bytes, value);
  return writer.write_bytes(writer.context, process, address, bytes,
                            sizeof(bytes));
}

}  // namespace

void ProcessLauncher::Initialize(ProcessTable* processes, Scheduler* scheduler,
                                 ProcessHandleTables* handles) {
  processes_ = processes;
  scheduler_ = scheduler;
  handles_ = handles;
}

ProcessStatus ProcessLauncher::Launch(ProcessId process, uint64_t entry_point,
                                      uint64_t stack_pointer,
                                      uint64_t startup_info_address,
                                      const ProcessMemoryWriter& writer,
                                      uint32_t discovery_endpoint,
                                      ProcessId trusted_peer_process) {
  if (processes_ == nullptr || scheduler_ == nullptr || handles_ == nullptr) {
    return ProcessStatus::kInvalidProcess;
  }
  if (entry_point == 0 || stack_pointer == 0) {
    return ProcessStatus::kInvalidProcess;
  }
  if (startup_info_address == 0 || writer.write_bytes == nullptr) {
    return ProcessStatus::kInvalidStartupInfo;
  }
  ProcessInfo info{};
  if (!processes_->Get(process, &info)) return ProcessStatus::kInvalidProcess;
  if (trusted_peer_process != 0) {
    ProcessInfo peer_info{};
    if (trusted_peer_process == process ||
        !processes_->Get(trusted_peer_process, &peer_info) ||
        peer_info.state == ProcessState::kExited) {
      return ProcessStatus::kInvalidProcess;
    }
  }
  if (info.state != ProcessState::kRunnable || info.user_context.valid) {
    return ProcessStatus::kInvalidState;
  }

  // Initial handles are the child's open handles, numbered from 0 in order.
  uint32_t handle_count = 0;
  const HandleTable* table = handles_->Find(process);
  if (table != nullptr) {
    handle_count = table->NextHandle();
    if (table->ActiveCount() != handle_count) {
      return ProcessStatus::kInvalidState;
    }
  }
  const uint64_t startup_bytes =
      StartupInfoLayout::kHandlesOffset +
      static_cast<uint64_t>(handle_count) * sizeof(uint32_t) +
      (trusted_peer_process == 0 ? 0 : StartupInfoLayout::kTrustedPeerBytes);
  if (startup_info_address > UINT64_MAX - startup_bytes) {
    return ProcessStatus::kInvalidStartupInfo;
  }

  if (!WriteU32(writer, process, startup_info_address,
                trusted_peer_process == 0 ? StartupInfoLayout::kVersion
                                          : StartupInfoLayout::kTrustedPeerVersion) ||
      !WriteU32(writer, process,
                startup_info_address + StartupInfoLayout::kHandleCountOffset,
                handle_count) ||
      !WriteU32(writer, process,
                startup_info_address +
                    StartupInfoLayout::kDiscoveryEndpointOffset,
                discovery_endpoint)) {
    return ProcessStatus::kInvalidStartupInfo;
  }
  for (uint32_t handle = 0; handle < handle_count; ++handle) {
    const uint64_t address =
        startup_info_address + StartupInfoLayout::kHandlesOffset +
        static_cast<uint64_t>(handle) * sizeof(uint32_t);
    if (!WriteU32(writer, process, address, handle)) {
      return ProcessStatus::kInvalidStartupInfo;
    }
  }
  if (trusted_peer_process != 0 &&
      !WriteU64(writer, process,
                startup_info_address + StartupInfoLayout::kHandlesOffset +
                    static_cast<uint64_t>(handle_count) * sizeof(uint32_t),
                trusted_peer_process)) {
    return ProcessStatus::kInvalidStartupInfo;
  }

  ProcessInfo::UserContext context{};
  // rdi (registers[8]) points to the startup info block. All other general
  // registers start at zero.
  context.registers[8] = startup_info_address;
  context.rip = entry_point;
  context.cs = StartupInfoLayout::kUserCodeSegment;
  context.rflags = StartupInfoLayout::kUserRflags;
  context.rsp = stack_pointer;
  context.ss = StartupInfoLayout::kUserStackSegment;
  context.valid = true;
  const ProcessStatus context_status =
      processes_->SetUserContext(process, context);
  if (context_status != ProcessStatus::kOk) return context_status;
  const ProcessStatus enqueue_status = scheduler_->Enqueue(process);
  if (enqueue_status != ProcessStatus::kOk) {
    processes_->SetUserContext(process, ProcessInfo::UserContext{});
  }
  return enqueue_status;
}

}  // namespace ooos
