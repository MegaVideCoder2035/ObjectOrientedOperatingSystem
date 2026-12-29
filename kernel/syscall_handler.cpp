#include "ooos/syscall_handler.h"

#include <stdint.h>

namespace ooos {
namespace {

constexpr uint32_t kRaxIndex = 14;
constexpr uint32_t kRdiIndex = 8;
constexpr uint32_t kRsiIndex = 9;
constexpr uint32_t kRdxIndex = 12;
constexpr uint32_t kR10Index = 5;
constexpr uint32_t kR8Index = 7;

}  // namespace

void SyscallHandler::Initialize(ProcessTable* processes,
                                NativeMessages* messages,
                                const UserRangeCheck& range_check,
                                const DeviceDmaOperations& device_dma,
                                const DevicePciOperations& device_pci,
                                const DeviceMmioOperations& device_mmio,
                                const UserHeapOperations& user_heap,
                                const UserProcessCreateOperations&
                                    process_create,
                                const DevicePortOperations& device_port) {
  processes_ = processes;
  messages_ = messages;
  range_check_ = range_check;
  device_dma_ = device_dma;
  device_pci_ = device_pci;
  device_mmio_ = device_mmio;
  device_port_ = device_port;
  user_heap_ = user_heap;
  process_create_ = process_create;
}

bool SyscallHandler::Mapped(ObjectId process, uint64_t address,
                            uint64_t length) const {
  if (range_check_.mapped == nullptr) return false;
  return range_check_.mapped(range_check_.context, process, address, length);
}

bool SyscallHandler::Writable(ObjectId process, uint64_t address,
                              uint64_t length) const {
  if (range_check_.writable == nullptr) return false;
  return range_check_.writable(range_check_.context, process, address, length);
}

SyscallOutcome SyscallHandler::Dispatch(ObjectId caller,
                                      const uint64_t* registers) {
  SyscallOutcome outcome{MessageStatus::kInvalidMessage, false, {}};
  if (registers == nullptr) return outcome;
  if (messages_ == nullptr) {
    outcome.status = MessageStatus::kInvalidMessage;
    return outcome;
  }

  const NativeSyscall call = static_cast<NativeSyscall>(registers[kRaxIndex]);
  switch (call) {
    case NativeSyscall::kSend: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      const uint64_t bytes = registers[kRsiIndex];
      const uint32_t length = static_cast<uint32_t>(registers[kRdxIndex]);
      MessageStatus status = MessageStatus::kOk;
      if (length > kMaximumMessageSize) {
        status = MessageStatus::kInvalidMessage;
      } else if (!Mapped(caller, bytes, length)) {
        status = MessageStatus::kPermissionDenied;
      } else {
        status = messages_->Send(
            caller, handle, reinterpret_cast<const uint8_t*>(bytes), length,
            &outcome.wakes, &outcome.blocked);
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kReceive:
    case NativeSyscall::kReceiveWithSender: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      const uint64_t buffer = registers[kRsiIndex];
      const uint32_t capacity = static_cast<uint32_t>(registers[kRdxIndex]);
      const uint64_t out_length = registers[kR10Index];
      const bool with_sender = call == NativeSyscall::kReceiveWithSender;
      const uint64_t out_sender = with_sender ? registers[kR8Index] : 0;
      MessageStatus status = MessageStatus::kOk;
      if (!Writable(caller, out_length, sizeof(uint32_t))) {
        status = MessageStatus::kPermissionDenied;
      } else if (with_sender &&
                 !Writable(caller, out_sender, sizeof(ObjectId))) {
        status = MessageStatus::kPermissionDenied;
      } else if (capacity != 0 && !Writable(caller, buffer, capacity)) {
        status = MessageStatus::kPermissionDenied;
      } else {
        ObjectId sender = 0;
        status = messages_->Receive(
            caller, handle, reinterpret_cast<uint8_t*>(buffer), capacity,
            reinterpret_cast<uint32_t*>(out_length),
            with_sender ? &sender : nullptr, &outcome.wakes, &outcome.blocked,
            out_sender);
        if (status == MessageStatus::kOk && with_sender &&
            !outcome.blocked) {
          *reinterpret_cast<ObjectId*>(out_sender) = sender;
        }
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kPoll: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      const uint64_t ready_output = registers[kRsiIndex];
      MessageStatus status = MessageStatus::kOk;
      if (!Writable(caller, ready_output, sizeof(uint32_t))) {
        status = MessageStatus::kPermissionDenied;
      } else {
        bool ready = false;
        status = messages_->Poll(caller, handle, &ready);
        if (status == MessageStatus::kOk) {
          *reinterpret_cast<uint32_t*>(ready_output) = ready ? 1u : 0u;
        }
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kWait: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      bool ready = false;
      const MessageStatus status = messages_->Wait(caller, handle, &ready);
      outcome.status = status;
      if (status == MessageStatus::kOk && !ready) outcome.blocked = true;
      return outcome;
    }
    case NativeSyscall::kCreateEndpoint: {
      const bool public_endpoint = registers[kRdiIndex] != 0;
      const uint64_t out_handle = registers[kRsiIndex];
      const uint64_t out_endpoint = registers[kRdxIndex];
      MessageStatus status = MessageStatus::kOk;
      if (!Writable(caller, out_handle, sizeof(uint32_t)) ||
          !Writable(caller, out_endpoint, sizeof(uint32_t))) {
        status = MessageStatus::kPermissionDenied;
      } else {
        Handle handle = kInvalidHandle;
        EndpointId endpoint = 0;
        status = messages_->CreateEndpoint(caller, public_endpoint, &handle,
                                           &endpoint);
        if (status == MessageStatus::kOk) {
          *reinterpret_cast<uint32_t*>(out_handle) = handle;
          *reinterpret_cast<uint32_t*>(out_endpoint) = endpoint;
        }
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kOpenSendHandle:
    case NativeSyscall::kOpenSendHandleWithOwner: {
      const EndpointId endpoint = static_cast<EndpointId>(registers[kRdiIndex]);
      const uint64_t out_handle = registers[kRsiIndex];
      const bool with_owner = call == NativeSyscall::kOpenSendHandleWithOwner;
      const uint64_t out_owner = with_owner ? registers[kRdxIndex] : 0;
      ProcessInfo info{};
      MessageStatus status = MessageStatus::kOk;
      if (processes_ == nullptr || !processes_->Get(caller, &info)) {
        status = MessageStatus::kPermissionDenied;
      } else if (!Writable(caller, out_handle, sizeof(uint32_t)) ||
                 (out_owner != 0 &&
                  !Writable(caller, out_owner, sizeof(ObjectId)))) {
        status = MessageStatus::kPermissionDenied;
      } else {
        Handle handle = kInvalidHandle;
        ObjectId owner = 0;
        status = messages_->OpenSendHandle(caller, info.privilege, endpoint,
                                           &handle,
                                           out_owner == 0 ? nullptr : &owner);
        if (status == MessageStatus::kOk) {
          *reinterpret_cast<uint32_t*>(out_handle) = handle;
          if (out_owner != 0) *reinterpret_cast<ObjectId*>(out_owner) = owner;
        }
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kDeviceDmaAllocate:
    case NativeSyscall::kDeviceDmaFree: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      const uint64_t user_address = registers[kRsiIndex];
      HandleTable* table = messages_->Handles().Find(caller);
      uint32_t capability_id = 0;
      MessageStatus status =
          table == nullptr ? MessageStatus::kInvalidHandle
                           : table->ResolveDevice(handle, &capability_id);
      if (status != MessageStatus::kOk) {
        outcome.status = status;
        return outcome;
      }
      if ((user_address & 0xFFFu) != 0) {
        status = MessageStatus::kInvalidMessage;
      } else if (call == NativeSyscall::kDeviceDmaAllocate) {
        const uint64_t out_iova = registers[kRdxIndex];
        if (!Writable(caller, out_iova, sizeof(uint64_t))) {
          status = MessageStatus::kPermissionDenied;
        } else if (device_dma_.allocate_page == nullptr) {
          status = MessageStatus::kPermissionDenied;
        } else {
          uint64_t iova = 0;
          status = device_dma_.allocate_page(
              device_dma_.context, caller, capability_id, user_address, &iova);
          if (status == MessageStatus::kOk) {
            *reinterpret_cast<uint64_t*>(out_iova) = iova;
          }
        }
      } else if (device_dma_.free_page == nullptr) {
        status = MessageStatus::kPermissionDenied;
      } else {
        status = device_dma_.free_page(device_dma_.context, caller,
                                       capability_id, user_address);
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kDevicePciConfigRead: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      const uint64_t raw_offset = registers[kRsiIndex];
      const uint64_t raw_width = registers[kRdxIndex];
      const uint64_t out_value = registers[kR10Index];
      HandleTable* table = messages_->Handles().Find(caller);
      uint32_t capability_id = 0;
      MessageStatus status =
          table == nullptr ? MessageStatus::kInvalidHandle
                           : table->ResolveDevice(handle, &capability_id);
      if (status == MessageStatus::kOk &&
          (raw_offset >= 256 ||
           (raw_width != 1 && raw_width != 2 && raw_width != 4) ||
           (raw_offset % raw_width) != 0 || raw_width > 256 - raw_offset)) {
        status = MessageStatus::kInvalidMessage;
      }
      if (status == MessageStatus::kOk &&
          !Writable(caller, out_value, sizeof(uint32_t))) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk && device_pci_.read_config == nullptr) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk) {
        uint32_t value = 0;
        status = device_pci_.read_config(device_pci_.context, capability_id,
                                         static_cast<uint16_t>(raw_offset),
                                         static_cast<uint8_t>(raw_width),
                                         &value);
        if (status == MessageStatus::kOk) {
          *reinterpret_cast<uint32_t*>(out_value) = value;
        }
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kDevicePciSetBusMaster: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      const uint64_t raw_enabled = registers[kRsiIndex];
      HandleTable* table = messages_->Handles().Find(caller);
      uint32_t capability_id = 0;
      MessageStatus status =
          table == nullptr ? MessageStatus::kInvalidHandle
                           : table->ResolveDevice(handle, &capability_id);
      if (status == MessageStatus::kOk && raw_enabled > 1) {
        status = MessageStatus::kInvalidMessage;
      }
      if (status == MessageStatus::kOk &&
          device_pci_.set_bus_master == nullptr) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk) {
        status = device_pci_.set_bus_master(
            device_pci_.context, caller, capability_id, raw_enabled != 0);
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kDeviceMmioRead:
    case NativeSyscall::kDeviceMmioWrite: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      const uint64_t raw_region = registers[kRsiIndex];
      const uint64_t raw_offset = registers[kRdxIndex];
      const uint64_t raw_width = registers[kR10Index];
      const uint64_t value_or_output = registers[kR8Index];
      HandleTable* table = messages_->Handles().Find(caller);
      uint32_t capability_id = 0;
      MessageStatus status =
          table == nullptr ? MessageStatus::kInvalidHandle
                           : table->ResolveDevice(handle, &capability_id);
      if (status == MessageStatus::kOk &&
          (raw_region < 1 || raw_region > 4 ||
           raw_offset > UINT32_MAX ||
           (raw_width != 1 && raw_width != 2 && raw_width != 4) ||
           (call == NativeSyscall::kDeviceMmioWrite &&
            value_or_output > UINT32_MAX))) {
        status = MessageStatus::kInvalidMessage;
      }
      const bool is_read = call == NativeSyscall::kDeviceMmioRead;
      if (status == MessageStatus::kOk && is_read &&
          !Writable(caller, value_or_output, sizeof(uint32_t))) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk && is_read &&
          device_mmio_.read == nullptr) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk && !is_read &&
          device_mmio_.write == nullptr) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk) {
        if (is_read) {
          uint32_t value = 0;
          status = device_mmio_.read(
              device_mmio_.context, caller, capability_id,
              static_cast<uint8_t>(raw_region),
              static_cast<uint32_t>(raw_offset),
              static_cast<uint8_t>(raw_width), &value);
          if (status == MessageStatus::kOk) {
            *reinterpret_cast<uint32_t*>(value_or_output) = value;
          }
        } else {
          status = device_mmio_.write(
              device_mmio_.context, caller, capability_id,
              static_cast<uint8_t>(raw_region),
              static_cast<uint32_t>(raw_offset),
              static_cast<uint8_t>(raw_width),
              static_cast<uint32_t>(value_or_output));
        }
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kHeapExpand: {
      const uint64_t size = registers[kRdiIndex];
      const uint64_t out_base = registers[kRsiIndex];
      if (size == 0) {
        outcome.status = MessageStatus::kInvalidMessage;
      } else if (!Writable(caller, out_base, sizeof(uint64_t))) {
        outcome.status = MessageStatus::kPermissionDenied;
      } else if (user_heap_.expand == nullptr) {
        outcome.status = MessageStatus::kPermissionDenied;
      } else {
        uint64_t base = 0;
        if (!user_heap_.expand(user_heap_.context, caller, size, &base)) {
          outcome.status = MessageStatus::kOutOfMemory;
        } else {
          *reinterpret_cast<uint64_t*>(out_base) = base;
          outcome.status = MessageStatus::kOk;
        }
      }
      return outcome;
    }
    case NativeSyscall::kProcessCreate: {
      const uint64_t request_address = registers[kRdiIndex];
      const uint64_t output_process = registers[kRsiIndex];
      MessageStatus status = MessageStatus::kOk;
      if (!Mapped(caller, request_address,
                  module::kProcessCreateRequestBytes) ||
          !Writable(caller, output_process, sizeof(ObjectId))) {
        status = MessageStatus::kPermissionDenied;
      } else {
        module::ProcessCreateRequest request{};
        const auto* bytes = reinterpret_cast<const uint8_t*>(request_address);
        if (!module::DecodeProcessCreateRequest(bytes, &request)) {
          status = MessageStatus::kInvalidMessage;
        } else if (!Mapped(caller, request.image_address,
                           request.image_bytes) ||
                   (request.argument_count != 0 &&
                    !Mapped(caller, request.arguments_address,
                            static_cast<uint64_t>(request.argument_count) *
                                sizeof(uint64_t))) ||
                   (request.environment_count != 0 &&
                    !Mapped(caller, request.environment_address,
                            static_cast<uint64_t>(request.environment_count) *
                                sizeof(uint64_t)))) {
          status = MessageStatus::kPermissionDenied;
        } else if (process_create_.create == nullptr) {
          status = MessageStatus::kPermissionDenied;
        } else {
          ObjectId child = 0;
          status = process_create_.create(process_create_.context, caller,
                                          request, &child);
          if (status == MessageStatus::kOk)
            *reinterpret_cast<ObjectId*>(output_process) = child;
        }
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kDevicePortRead:
    case NativeSyscall::kDevicePortWrite: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      const uint64_t raw_port = registers[kRsiIndex];
      const uint64_t raw_width = registers[kRdxIndex];
      const uint64_t value_or_output = registers[kR10Index];
      HandleTable* table = messages_->Handles().Find(caller);
      uint32_t capability_id = 0;
      MessageStatus status =
          table == nullptr ? MessageStatus::kInvalidHandle
                           : table->ResolveDevice(handle, &capability_id);
      if (status == MessageStatus::kOk &&
          (raw_port > UINT16_MAX ||
           (raw_width != 1 && raw_width != 2 && raw_width != 4) ||
           (call == NativeSyscall::kDevicePortWrite &&
            value_or_output > UINT32_MAX))) {
        status = MessageStatus::kInvalidMessage;
      }
      const bool is_read = call == NativeSyscall::kDevicePortRead;
      if (status == MessageStatus::kOk && is_read &&
          !Writable(caller, value_or_output, sizeof(uint32_t))) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk && is_read &&
          device_port_.read == nullptr) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk && !is_read &&
          device_port_.write == nullptr) {
        status = MessageStatus::kPermissionDenied;
      }
      if (status == MessageStatus::kOk) {
        if (is_read) {
          uint32_t value = 0;
          status = device_port_.read(
              device_port_.context, caller, capability_id,
              static_cast<uint16_t>(raw_port), static_cast<uint8_t>(raw_width),
              &value);
          if (status == MessageStatus::kOk)
            *reinterpret_cast<uint32_t*>(value_or_output) = value;
        } else {
          status = device_port_.write(
              device_port_.context, caller, capability_id,
              static_cast<uint16_t>(raw_port), static_cast<uint8_t>(raw_width),
              static_cast<uint32_t>(value_or_output));
        }
      }
      outcome.status = status;
      return outcome;
    }
    case NativeSyscall::kClose: {
      const Handle handle = static_cast<Handle>(registers[kRdiIndex]);
      outcome.status = messages_->CloseHandle(caller, handle, &outcome.wakes);
      return outcome;
    }
    default:
      break;
  }
  outcome.status = MessageStatus::kInvalidSyscallNumber;
  return outcome;
}

}  // namespace ooos
