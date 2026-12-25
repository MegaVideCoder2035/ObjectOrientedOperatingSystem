#ifndef OOOS_KERNEL_HANDLE_H_
#define OOOS_KERNEL_HANDLE_H_

#include <stdint.h>

#include "ooos/message.h"

namespace ooos {

// A handle is a process-scoped integer like a Unix file descriptor. Handles
// are not object IDs, and they cannot be sent to another process. The number
// of handles per process grows dynamically, and handle numbers are never
// reused. See docs/protocols/native_message_abi.md.
using Handle = uint32_t;
constexpr Handle kInvalidHandle = 0xFFFFFFFFu;

// Each syscall checks only the right it needs.
using HandleRights = uint8_t;
constexpr HandleRights kRightSend = 1u << 0;
constexpr HandleRights kRightReceive = 1u << 1;
constexpr HandleRights kRightClose = 1u << 2;
constexpr HandleRights kRightWait = 1u << 3;
constexpr HandleRights kRightDevice = 1u << 4;
constexpr HandleRights kAllHandleRights =
    kRightSend | kRightReceive | kRightClose | kRightWait;

// Memory callbacks for dynamic handle-table growth. The kernel supplies
// KernelAllocate and KernelFree; host tests supply their own.
struct HandleMemory {
  void* context;
  void* (*allocate)(void* context, uint64_t size);
  void (*free)(void* context, void* memory, uint64_t size);
};

// Handle table for one process. Entries reference either an endpoint or a
// kernel-assigned device capability; endpoint state lives in the message layer.
class HandleTable {
 public:
  static constexpr uint32_t kInitialCapacity = 16;

  // Left trivially constructible so it can live in kernel BSS without a C++
  // global constructor. Initialize() must be called before use.
  HandleTable() = default;

  void Initialize(const HandleMemory& memory);
  // Frees the backing array. Open handles are dropped with the table.
  void Shutdown();

  // Adds a handle for `endpoint` with `rights`. The new number is never reused.
  MessageStatus Add(EndpointId endpoint, HandleRights rights, Handle* handle);
  // Adds a device capability handle. `capability_id` is kernel-assigned and
  // meaningful only to the kernel's device capability manager.
  MessageStatus AddDevice(uint32_t capability_id, Handle* handle);

  // Resolves `handle` to its endpoint and checks `required_right`. A zero
  // required_right skips the rights check.
  MessageStatus Lookup(Handle handle, HandleRights required_right,
                       EndpointId* endpoint) const;

  // Resolves an endpoint handle and its rights without a rights check.
  MessageStatus Resolve(Handle handle, EndpointId* endpoint,
                        HandleRights* rights) const;
  MessageStatus ResolveDevice(Handle handle, uint32_t* capability_id) const;

  // Closes the caller's handle. Closing a receive handle also closes the
  // endpoint; the message layer applies that rule. This table only records
  // the handle as closed and reports its endpoint and rights.
  MessageStatus Close(Handle handle, EndpointId* endpoint,
                      HandleRights* rights);

  // Closes every open handle in this process. Returns the count closed.
  uint32_t CloseAll();

  uint32_t Capacity() const { return capacity_; }
  uint32_t NextHandle() const { return next_handle_; }
  uint32_t ActiveCount() const;

 private:
  struct Entry {
    EndpointId endpoint;
    uint32_t capability_id;
    HandleRights rights;
    bool is_device;
    bool occupied;
  };

  MessageStatus EnsureCapacity(uint32_t needed);

  HandleMemory memory_;
  Entry* entries_;
  uint32_t capacity_;
  uint32_t next_handle_;
};

// Per-process handle tables. Process records stay independent. This table maps
// a process ID to its owned HandleTable, and it creates that table lazily.
class ProcessHandleTables {
 public:
  static constexpr uint32_t kMaximumProcesses = 16;

  // Left trivially constructible so it can live in kernel BSS. Initialize()
  // must be called before use.
  ProcessHandleTables() = default;

  void Initialize(const HandleMemory& memory);
  void Shutdown();
  HandleTable* GetOrCreate(ObjectId process_id);
  HandleTable* Find(ObjectId process_id);
  const HandleTable* Find(ObjectId process_id) const;
  // Closes every handle of the process and frees its table.
  uint32_t Destroy(ObjectId process_id);
  uint32_t ActiveProcesses() const;

 private:
  struct Slot {
    ObjectId owner;
    bool occupied;
    HandleTable table;
  };

  HandleMemory memory_;
  Slot slots_[kMaximumProcesses];
};

}  // namespace ooos

#endif  // OOOS_KERNEL_HANDLE_H_
