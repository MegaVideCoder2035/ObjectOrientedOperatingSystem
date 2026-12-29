#ifndef OOOS_KERNEL_SYSCALL_H_
#define OOOS_KERNEL_SYSCALL_H_

#include <stdint.h>

namespace ooos {

constexpr uint64_t kMaximumSleepMilliseconds = 24ull * 60 * 60 * 1000;

// Native syscall ABI: rax selects the operation. Arguments follow in rdi,
// rsi, rdx, r10, r8, r9. The result status is in rax. Limits and error values
// are documented in docs/protocols/native_message_abi.md.
enum class NativeSyscall : uint64_t {
  kYield = 1,
  kSend = 2,
  kReceive = 3,
  kPoll = 4,
  kWait = 5,
  kClose = 6,
  kExit = 7,
  kCreateEndpoint = 8,
  kOpenSendHandle = 9,
  // Like Receive, with the sending process ID written to the r8 address.
  kReceiveWithSender = 10,
  // Like OpenSendHandle, with the endpoint owner written to the rdx address.
  kOpenSendHandleWithOwner = 11,
  // Allocate/release one kernel-owned DMA page through a device capability.
  kDeviceDmaAllocate = 12,
  kDeviceDmaFree = 13,
  kDevicePciConfigRead = 14,
  kDeviceMmioRead = 15,
  kDeviceMmioWrite = 16,
  kDevicePciSetBusMaster = 17,
  // Extend the calling process's mapped user heap by a page-rounded extent.
  kHeapExpand = 18,
  // Publish a kernel-verified filesystem endpoint binding. The kernel derives
  // the protocol version from trusted launch metadata; rdi is the endpoint.
  kRegisterFilesystemService = 19,
  // Register a block endpoint against the caller's kernel-issued device
  // capability. rdi is the endpoint and rsi is the device handle.
  kRegisterBlockService = 20,
  // Create a ring-3 child from caller-supplied ELF bytes and startup vectors.
  kProcessCreate = 21,
  // Block the caller for the requested number of milliseconds (rdi).
  kSleepMilliseconds = 22,
  kDevicePortRead = 23,
  kDevicePortWrite = 24,
};

}  // namespace ooos

#endif  // OOOS_KERNEL_SYSCALL_H_
