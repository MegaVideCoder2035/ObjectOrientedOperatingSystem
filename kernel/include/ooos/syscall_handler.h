#ifndef OOOS_KERNEL_SYSCALL_HANDLER_H_
#define OOOS_KERNEL_SYSCALL_HANDLER_H_

#include <stdint.h>

#include "ooos/handle.h"
#include "ooos/message.h"
#include "ooos/native_messages.h"
#include "ooos/object.h"
#include "ooos/process.h"
#include "ooos/process_create_protocol.h"
#include "ooos/syscall.h"

namespace ooos {

// Checks that a user range is mapped, user-accessible, and, for output ranges,
// writable. The kernel adapter uses UserRangeMapped and UserRangeWritable. Host
// tests supply their own checks.
struct UserRangeCheck {
  void* context;
  bool (*mapped)(void* context, ObjectId process, uint64_t address,
                 uint64_t length);
  bool (*writable)(void* context, ObjectId process, uint64_t address,
                   uint64_t length);
};

// Kernel adapters implement these operations after resolving a process-scoped
// device handle. The physical page is never returned to userspace.
struct DeviceDmaOperations {
  void* context;
  MessageStatus (*allocate_page)(void* context, ObjectId process,
                                 uint32_t capability_id,
                                 uint64_t user_virtual_address,
                                 uint64_t* out_iova);
  MessageStatus (*free_page)(void* context, ObjectId process,
                             uint32_t capability_id,
                             uint64_t user_virtual_address);
};

struct DevicePciOperations {
  void* context;
  MessageStatus (*read_config)(void* context, uint32_t capability_id,
                               uint16_t offset, uint8_t width,
                               uint32_t* out_value);
  MessageStatus (*set_bus_master)(void* context, ObjectId process,
                                  uint32_t capability_id, bool enabled);
};

struct DeviceMmioOperations {
  void* context;
  MessageStatus (*read)(void* context, ObjectId process,
                        uint32_t capability_id,
                        uint8_t config_type, uint32_t offset, uint8_t width,
                        uint32_t* out_value);
  MessageStatus (*write)(void* context, ObjectId process,
                         uint32_t capability_id,
                         uint8_t config_type, uint32_t offset, uint8_t width,
                         uint32_t value);
};

struct DevicePortOperations {
  void* context;
  MessageStatus (*read)(void* context, ObjectId process,
                        uint32_t capability_id, uint16_t port, uint8_t width,
                        uint32_t* out_value);
  MessageStatus (*write)(void* context, ObjectId process,
                         uint32_t capability_id, uint16_t port, uint8_t width,
                         uint32_t value);
};

struct UserHeapOperations {
  void* context;
  bool (*expand)(void* context, ObjectId process, uint64_t size,
                 uint64_t* out_base);
};

struct UserProcessCreateOperations {
  void* context;
  MessageStatus (*create)(void* context, ObjectId caller,
                          const module::ProcessCreateRequest& request,
                          ObjectId* out_process);
};

// Result of one native message syscall. The kernel applies the wakes, then
// blocks the caller when `blocked` is true. `status` is the value for rax.
struct SyscallOutcome {
  MessageStatus status;
  bool blocked;
  WakeList wakes;
};

// Handles native message syscalls 2-6, 8, and 9. `Yield` (1) and `Exit` (7)
// are control flow and stay in the kernel. All user buffers are checked with
// the range callback before the kernel reads or writes them. See
// docs/protocols/native_message_abi.md.
class SyscallHandler {
 public:
  SyscallHandler() = default;
  void Initialize(ProcessTable* processes, NativeMessages* messages,
                  const UserRangeCheck& range_check,
                  const DeviceDmaOperations& device_dma =
                      DeviceDmaOperations{nullptr, nullptr, nullptr},
                  const DevicePciOperations& device_pci =
                      DevicePciOperations{nullptr, nullptr, nullptr},
                  const DeviceMmioOperations& device_mmio =
                      DeviceMmioOperations{nullptr, nullptr, nullptr},
                  const UserHeapOperations& user_heap =
                      UserHeapOperations{nullptr, nullptr},
                  const UserProcessCreateOperations& process_create =
                      UserProcessCreateOperations{nullptr, nullptr},
                  const DevicePortOperations& device_port =
                      DevicePortOperations{nullptr, nullptr, nullptr});

  // `registers` is the saved user frame in stub order: rax at index 14, rdi
  // at index 8, rsi at index 9, rdx at index 12, r10 at index 5.
  SyscallOutcome Dispatch(ObjectId caller, const uint64_t* registers);

 private:
  bool Mapped(ObjectId process, uint64_t address, uint64_t length) const;
  bool Writable(ObjectId process, uint64_t address, uint64_t length) const;

  ProcessTable* processes_ = nullptr;
  NativeMessages* messages_ = nullptr;
  UserRangeCheck range_check_{nullptr, nullptr, nullptr};
  DeviceDmaOperations device_dma_{nullptr, nullptr, nullptr};
  DevicePciOperations device_pci_{nullptr, nullptr, nullptr};
  DeviceMmioOperations device_mmio_{nullptr, nullptr, nullptr};
  DevicePortOperations device_port_{nullptr, nullptr, nullptr};
  UserHeapOperations user_heap_{nullptr, nullptr};
  UserProcessCreateOperations process_create_{nullptr, nullptr};
};

}  // namespace ooos

#endif  // OOOS_KERNEL_SYSCALL_HANDLER_H_
