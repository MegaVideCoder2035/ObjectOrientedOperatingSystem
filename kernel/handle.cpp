#include "ooos/handle.h"

#include <stdint.h>

namespace ooos {

void HandleTable::Initialize(const HandleMemory& memory) {
  memory_ = memory;
  entries_ = nullptr;
  capacity_ = 0;
  next_handle_ = 0;
}

void HandleTable::Shutdown() {
  if (entries_ != nullptr && memory_.free != nullptr) {
    memory_.free(memory_.context, entries_,
                 static_cast<uint64_t>(capacity_) * sizeof(Entry));
  }
  entries_ = nullptr;
  capacity_ = 0;
  next_handle_ = 0;
}

MessageStatus HandleTable::EnsureCapacity(uint32_t needed) {
  if (needed <= capacity_) return MessageStatus::kOk;
  uint32_t new_capacity = capacity_ == 0 ? kInitialCapacity : capacity_;
  while (new_capacity < needed) {
    if (new_capacity > 0x7FFFFFFFu) return MessageStatus::kOutOfMemory;
    new_capacity *= 2;
  }
  if (memory_.allocate == nullptr) return MessageStatus::kOutOfMemory;
  const uint64_t bytes = static_cast<uint64_t>(new_capacity) * sizeof(Entry);
  Entry* entries = static_cast<Entry*>(memory_.allocate(memory_.context, bytes));
  if (entries == nullptr) return MessageStatus::kOutOfMemory;
  for (uint32_t index = 0; index < capacity_; ++index) {
    entries[index] = entries_[index];
  }
  for (uint32_t index = capacity_; index < new_capacity; ++index) {
    entries[index] = Entry{0, 0, 0, false, false};
  }
  if (entries_ != nullptr && memory_.free != nullptr) {
    memory_.free(memory_.context, entries_,
                 static_cast<uint64_t>(capacity_) * sizeof(Entry));
  }
  entries_ = entries;
  capacity_ = new_capacity;
  return MessageStatus::kOk;
}

MessageStatus HandleTable::Add(EndpointId endpoint, HandleRights rights,
                               Handle* handle) {
  if (handle == nullptr) return MessageStatus::kInvalidMessage;
  if (rights == 0 || (rights & ~kAllHandleRights) != 0 ||
      (rights & kRightDevice) != 0) {
    return MessageStatus::kInvalidMessage;
  }
  // Keep kInvalidHandle free as the sentinel value.
  if (next_handle_ >= kInvalidHandle - 1) return MessageStatus::kOutOfMemory;
  const MessageStatus grow = EnsureCapacity(next_handle_ + 1);
  if (grow != MessageStatus::kOk) return grow;
  Entry& entry = entries_[next_handle_];
  entry.endpoint = endpoint;
  entry.capability_id = 0;
  entry.rights = rights;
  entry.is_device = false;
  entry.occupied = true;
  *handle = next_handle_++;
  return MessageStatus::kOk;
}

MessageStatus HandleTable::AddDevice(uint32_t capability_id, Handle* handle) {
  if (capability_id == 0 || handle == nullptr) {
    return MessageStatus::kInvalidMessage;
  }
  if (next_handle_ >= kInvalidHandle - 1) return MessageStatus::kOutOfMemory;
  const MessageStatus grow = EnsureCapacity(next_handle_ + 1);
  if (grow != MessageStatus::kOk) return grow;
  Entry& entry = entries_[next_handle_];
  entry.endpoint = 0;
  entry.capability_id = capability_id;
  entry.rights = kRightClose | kRightDevice;
  entry.is_device = true;
  entry.occupied = true;
  *handle = next_handle_++;
  return MessageStatus::kOk;
}

MessageStatus HandleTable::Resolve(Handle handle, EndpointId* endpoint,
                                   HandleRights* rights) const {
  if (handle == kInvalidHandle || handle >= next_handle_) {
    return MessageStatus::kInvalidHandle;
  }
  const Entry& entry = entries_[handle];
  if (!entry.occupied) return MessageStatus::kClosedHandle;
  if (entry.is_device) return MessageStatus::kInvalidHandle;
  if (endpoint != nullptr) *endpoint = entry.endpoint;
  if (rights != nullptr) *rights = entry.rights;
  return MessageStatus::kOk;
}

MessageStatus HandleTable::ResolveDevice(Handle handle,
                                         uint32_t* capability_id) const {
  if (handle == kInvalidHandle || handle >= next_handle_) {
    return MessageStatus::kInvalidHandle;
  }
  const Entry& entry = entries_[handle];
  if (!entry.occupied) return MessageStatus::kClosedHandle;
  if (!entry.is_device || (entry.rights & kRightDevice) == 0) {
    return MessageStatus::kInvalidHandle;
  }
  if (capability_id != nullptr) *capability_id = entry.capability_id;
  return MessageStatus::kOk;
}

MessageStatus HandleTable::Lookup(Handle handle, HandleRights required_right,
                                  EndpointId* endpoint) const {
  HandleRights rights = 0;
  const MessageStatus status = Resolve(handle, endpoint, &rights);
  if (status != MessageStatus::kOk) return status;
  if (required_right != 0 && (rights & required_right) == 0) {
    return MessageStatus::kPermissionDenied;
  }
  return MessageStatus::kOk;
}

MessageStatus HandleTable::Close(Handle handle, EndpointId* endpoint,
                                 HandleRights* rights) {
  if (handle == kInvalidHandle || handle >= next_handle_) {
    return MessageStatus::kInvalidHandle;
  }
  Entry& entry = entries_[handle];
  if (!entry.occupied) return MessageStatus::kClosedHandle;
  if ((entry.rights & kRightClose) == 0) {
    return MessageStatus::kPermissionDenied;
  }
  if (endpoint != nullptr) *endpoint = entry.endpoint;
  if (rights != nullptr) *rights = entry.rights;
  entry.occupied = false;
  return MessageStatus::kOk;
}

uint32_t HandleTable::CloseAll() {
  uint32_t closed = 0;
  for (uint32_t index = 0; index < next_handle_; ++index) {
    if (entries_[index].occupied) {
      entries_[index].occupied = false;
      ++closed;
    }
  }
  return closed;
}

uint32_t HandleTable::ActiveCount() const {
  uint32_t active = 0;
  for (uint32_t index = 0; index < next_handle_; ++index) {
    if (entries_[index].occupied) ++active;
  }
  return active;
}

void ProcessHandleTables::Initialize(const HandleMemory& memory) {
  memory_ = memory;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    slots_[index].owner = 0;
    slots_[index].occupied = false;
  }
}

void ProcessHandleTables::Shutdown() {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied) continue;
    slots_[index].table.CloseAll();
    slots_[index].table.Shutdown();
    slots_[index].owner = 0;
    slots_[index].occupied = false;
  }
}

HandleTable* ProcessHandleTables::Find(ObjectId process_id) {
  if (process_id == 0) return nullptr;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (slots_[index].occupied && slots_[index].owner == process_id) {
      return &slots_[index].table;
    }
  }
  return nullptr;
}

const HandleTable* ProcessHandleTables::Find(ObjectId process_id) const {
  if (process_id == 0) return nullptr;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (slots_[index].occupied && slots_[index].owner == process_id) {
      return &slots_[index].table;
    }
  }
  return nullptr;
}

HandleTable* ProcessHandleTables::GetOrCreate(ObjectId process_id) {
  HandleTable* existing = Find(process_id);
  if (existing != nullptr) return existing;
  if (process_id == 0) return nullptr;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (slots_[index].occupied) continue;
    slots_[index].owner = process_id;
    slots_[index].occupied = true;
    slots_[index].table.Initialize(memory_);
    return &slots_[index].table;
  }
  return nullptr;
}

uint32_t ProcessHandleTables::Destroy(ObjectId process_id) {
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (!slots_[index].occupied || slots_[index].owner != process_id) continue;
    const uint32_t closed = slots_[index].table.CloseAll();
    slots_[index].table.Shutdown();
    slots_[index].owner = 0;
    slots_[index].occupied = false;
    return closed;
  }
  return 0;
}

uint32_t ProcessHandleTables::ActiveProcesses() const {
  uint32_t active = 0;
  for (uint32_t index = 0; index < kMaximumProcesses; ++index) {
    if (slots_[index].occupied) ++active;
  }
  return active;
}

}  // namespace ooos
