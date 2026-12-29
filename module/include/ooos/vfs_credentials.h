#ifndef OOOS_MODULE_VFS_CREDENTIALS_H_
#define OOOS_MODULE_VFS_CREDENTIALS_H_

#include <stdint.h>

#include "ooos/kernel_event_protocol.h"

namespace ooos::module {

class VfsCredentialTable {
 public:
  static constexpr uint32_t kCapacity = 16;

  bool Store(const ooos::core::ProcessCredentialsAvailableEvent& snapshot) {
    if (!Valid(snapshot)) return false;
    Entry* free_entry = nullptr;
    for (Entry& entry : entries_) {
      if (!entry.occupied) {
        if (free_entry == nullptr) free_entry = &entry;
        continue;
      }
      if (entry.snapshot.process_id != snapshot.process_id) continue;
      if (Equal(entry.snapshot, snapshot)) return true;
      Clear(entry);
      return false;
    }
    if (free_entry == nullptr) return false;
    free_entry->snapshot.process_id = snapshot.process_id;
    free_entry->snapshot.user_id = snapshot.user_id;
    free_entry->snapshot.user_token_count = snapshot.user_token_count;
    free_entry->snapshot.process_token_count = snapshot.process_token_count;
    for (uint32_t index = 0; index < snapshot.user_token_count; ++index)
      free_entry->snapshot.user_tokens[index] = snapshot.user_tokens[index];
    for (uint32_t index = 0; index < snapshot.process_token_count; ++index)
      free_entry->snapshot.process_tokens[index] =
          snapshot.process_tokens[index];
    free_entry->occupied = true;
    return true;
  }

  bool Remove(uint64_t process_id) {
    if (process_id == 0) return false;
    for (Entry& entry : entries_) {
      if (!entry.occupied || entry.snapshot.process_id != process_id) continue;
      Clear(entry);
      return true;
    }
    return false;
  }

  const ooos::core::ProcessCredentialsAvailableEvent* Find(
      uint64_t process_id) const {
    if (process_id == 0) return nullptr;
    for (const Entry& entry : entries_) {
      if (entry.occupied && entry.snapshot.process_id == process_id)
        return &entry.snapshot;
    }
    return nullptr;
  }

 private:
  struct Entry {
    ooos::core::ProcessCredentialsAvailableEvent snapshot{};
    bool occupied = false;
  };

  static void Clear(Entry& entry) {
    entry.snapshot.process_id = 0;
    entry.snapshot.user_id = 0;
    entry.snapshot.user_token_count = 0;
    entry.snapshot.process_token_count = 0;
    for (uint32_t index = 0;
         index < ooos::core::kKernelEventMaximumTokenCount; ++index) {
      entry.snapshot.user_tokens[index] = 0;
      entry.snapshot.process_tokens[index] = 0;
    }
    entry.occupied = false;
  }

  static bool Valid(
      const ooos::core::ProcessCredentialsAvailableEvent& snapshot) {
    if (snapshot.process_id == 0 || snapshot.user_id == 0 ||
        snapshot.user_token_count == 0 ||
        snapshot.user_token_count >
            ooos::core::kKernelEventMaximumTokenCount ||
        snapshot.process_token_count == 0 ||
        snapshot.process_token_count >
            ooos::core::kKernelEventMaximumTokenCount) {
      return false;
    }
    for (uint32_t index = 0; index < snapshot.user_token_count; ++index)
      if (snapshot.user_tokens[index] == 0) return false;
    for (uint32_t index = 0; index < snapshot.process_token_count; ++index)
      if (snapshot.process_tokens[index] == 0) return false;
    return true;
  }

  static bool Equal(
      const ooos::core::ProcessCredentialsAvailableEvent& left,
      const ooos::core::ProcessCredentialsAvailableEvent& right) {
    if (left.process_id != right.process_id || left.user_id != right.user_id ||
        left.user_token_count != right.user_token_count ||
        left.process_token_count != right.process_token_count) {
      return false;
    }
    for (uint32_t index = 0; index < left.user_token_count; ++index)
      if (left.user_tokens[index] != right.user_tokens[index]) return false;
    for (uint32_t index = 0; index < left.process_token_count; ++index)
      if (left.process_tokens[index] != right.process_tokens[index])
        return false;
    return true;
  }

  Entry entries_[kCapacity]{};
};

}  // namespace ooos::module

#endif  // OOOS_MODULE_VFS_CREDENTIALS_H_
