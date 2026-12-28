#include "ooos/process_launch.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

bool MeasureStrings(uint32_t count, const char* const* strings,
                    uint32_t* total_bytes) {
  if (count > StartupInfoLayout::kMaximumArguments ||
      (count != 0 && strings == nullptr) || total_bytes == nullptr) {
    return false;
  }
  for (uint32_t index = 0; index < count; ++index) {
    if (strings[index] == nullptr ||
        *total_bytes >= StartupInfoLayout::kMaximumArgumentBytes) {
      return false;
    }
    const uint32_t remaining =
        StartupInfoLayout::kMaximumArgumentBytes - *total_bytes;
    uint32_t length = 0;
    while (length < remaining && strings[index][length] != '\0') ++length;
    if (length == remaining) return false;
    *total_bytes += length + 1;
  }
  return true;
}

void WriteStringVector(uint8_t* output, uint64_t startup_address,
                       uint32_t vector_offset, uint32_t count,
                       const char* const* strings, uint32_t* string_cursor) {
  for (uint32_t index = 0; index < count; ++index) {
    wire::Write64(output + vector_offset + index * sizeof(uint64_t),
                  startup_address + *string_cursor);
    uint32_t character = 0;
    while (strings[index][character] != '\0') {
      output[*string_cursor + character] =
          static_cast<uint8_t>(strings[index][character]);
      ++character;
    }
    output[*string_cursor + character] = 0;
    *string_cursor += character + 1;
  }
  wire::Write64(output + vector_offset + count * sizeof(uint64_t), 0);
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
                                      ProcessId trusted_peer_process,
                                      const ProcessLaunchArguments* arguments) {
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
  if (processes_->SetDiscoveryEndpoint(process, discovery_endpoint) !=
      ProcessStatus::kOk) {
    return ProcessStatus::kInvalidProcess;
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
  const uint64_t handles_end64 = StartupInfoLayout::kHandlesOffset +
                                 static_cast<uint64_t>(handle_count) *
                                     sizeof(uint32_t);
  const uint64_t legacy_startup_bytes =
      handles_end64 +
      (trusted_peer_process == 0 ? 0 : StartupInfoLayout::kTrustedPeerBytes);
  if (handles_end64 > StartupInfoLayout::kMaximumBytes ||
      legacy_startup_bytes > StartupInfoLayout::kMaximumBytes ||
      startup_info_address > UINT64_MAX - StartupInfoLayout::kMaximumBytes) {
    return ProcessStatus::kInvalidStartupInfo;
  }
  const uint32_t handles_end = static_cast<uint32_t>(handles_end64);

  uint8_t startup[StartupInfoLayout::kMaximumBytes]{};
  wire::Write32(startup + StartupInfoLayout::kVersionOffset,
                arguments == nullptr
                    ? (trusted_peer_process == 0
                           ? StartupInfoLayout::kVersion
                           : StartupInfoLayout::kTrustedPeerVersion)
                    : StartupInfoLayout::kApplicationVersion);
  wire::Write32(startup + StartupInfoLayout::kHandleCountOffset, handle_count);
  wire::Write32(startup + StartupInfoLayout::kDiscoveryEndpointOffset,
                discovery_endpoint);
  for (uint32_t handle = 0; handle < handle_count; ++handle) {
    wire::Write32(startup + StartupInfoLayout::kHandlesOffset +
                      handle * sizeof(uint32_t),
                  handle);
  }
  if (trusted_peer_process != 0)
    wire::Write64(startup + handles_end, trusted_peer_process);
  uint32_t startup_bytes = static_cast<uint32_t>(legacy_startup_bytes);
  if (arguments != nullptr) {
    uint32_t strings_bytes = 0;
    if (!MeasureStrings(arguments->argc, arguments->argv, &strings_bytes) ||
        !MeasureStrings(arguments->environment_count, arguments->environment,
                        &strings_bytes)) {
      return ProcessStatus::kInvalidStartupInfo;
    }
    const uint32_t extension_offset =
        handles_end + StartupInfoLayout::kTrustedPeerBytes;
    const uint32_t vectors_offset =
        extension_offset + StartupInfoLayout::kApplicationHeaderBytes;
    const uint32_t argv_offset = (vectors_offset + 7) & ~uint32_t{7};
    const uint32_t environment_offset =
        argv_offset + (arguments->argc + 1) * sizeof(uint64_t);
    const uint32_t strings_offset =
        environment_offset +
        (arguments->environment_count + 1) * sizeof(uint64_t);
    const uint32_t total_bytes = strings_offset + strings_bytes;
    if (total_bytes > StartupInfoLayout::kMaximumBytes) {
      return ProcessStatus::kInvalidStartupInfo;
    }
    wire::Write32(startup + extension_offset +
                      StartupInfoLayout::kArgcOffset,
                  arguments->argc);
    wire::Write32(startup + extension_offset +
                      StartupInfoLayout::kEnvironmentCountOffset,
                  arguments->environment_count);
    wire::Write32(startup + extension_offset + StartupInfoLayout::kArgvOffset,
                  argv_offset);
    wire::Write32(startup + extension_offset +
                      StartupInfoLayout::kEnvironmentOffset,
                  environment_offset);
    wire::Write32(startup + extension_offset +
                      StartupInfoLayout::kStringsOffset,
                  strings_offset);
    wire::Write32(startup + extension_offset +
                      StartupInfoLayout::kStringsBytesOffset,
                  strings_bytes);
    uint32_t string_cursor = strings_offset;
    WriteStringVector(startup, startup_info_address, argv_offset,
                      arguments->argc, arguments->argv, &string_cursor);
    WriteStringVector(startup, startup_info_address, environment_offset,
                      arguments->environment_count, arguments->environment,
                      &string_cursor);
    startup_bytes = total_bytes;
  }
  if (startup_info_address > UINT64_MAX - startup_bytes ||
      !writer.write_bytes(writer.context, process, startup_info_address,
                          startup, startup_bytes)) {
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
