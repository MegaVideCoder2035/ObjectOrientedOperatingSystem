#ifndef OOOS_MODULE_NATIVE_SYSCALL_H_
#define OOOS_MODULE_NATIVE_SYSCALL_H_

#include <stdint.h>

namespace ooos::module {

// Values shared with kernel/include/ooos/syscall.h. Keep syscall arguments
// and error behavior documented in docs/protocols/native_message_abi.md.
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
  kReceiveWithSender = 10,
  kOpenSendHandleWithOwner = 11,
  kDeviceDmaAllocate = 12,
  kDeviceDmaFree = 13,
  kDevicePciConfigRead = 14,
  kDeviceMmioRead = 15,
  kDeviceMmioWrite = 16,
  kDevicePciSetBusMaster = 17,
  kHeapExpand = 18,
  kRegisterBlockService = 20,
  kProcessCreate = 21,
};

}  // namespace ooos::module

#endif  // OOOS_MODULE_NATIVE_SYSCALL_H_
