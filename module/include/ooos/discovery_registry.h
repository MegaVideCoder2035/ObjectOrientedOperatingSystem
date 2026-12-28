#ifndef OOOS_DISCOVERY_REGISTRY_H_
#define OOOS_DISCOVERY_REGISTRY_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint32_t kMaximumDiscoveryServices = 16;
constexpr uint32_t kMaximumDiscoveryNameBytes = 31;

enum class DiscoveryRegistryStatus : uint8_t {
  kOk,
  kInvalidName,
  kNotFound,
  kAlreadyRegistered,
  kTableFull,
  kPermissionDenied,
};

class DiscoveryRegistry {
 public:
  void Initialize() {
    for (uint32_t index = 0; index < kMaximumDiscoveryServices; ++index)
      entries_[index] = Entry{};
  }

  DiscoveryRegistryStatus Register(const char* name, uint64_t owner,
                                   uint32_t endpoint) {
    if (!ValidName(name) || owner == 0 || endpoint == 0)
      return DiscoveryRegistryStatus::kInvalidName;
    for (uint32_t index = 0; index < kMaximumDiscoveryServices; ++index) {
      if (entries_[index].occupied && SameName(entries_[index].name, name))
        return DiscoveryRegistryStatus::kAlreadyRegistered;
    }
    for (uint32_t index = 0; index < kMaximumDiscoveryServices; ++index) {
      Entry& entry = entries_[index];
      if (entry.occupied) continue;
      entry.occupied = true;
      entry.owner = owner;
      entry.endpoint = endpoint;
      CopyName(entry.name, name);
      return DiscoveryRegistryStatus::kOk;
    }
    return DiscoveryRegistryStatus::kTableFull;
  }

  DiscoveryRegistryStatus Lookup(const char* name, uint32_t* endpoint,
                                 uint64_t* owner = nullptr) const {
    if (!ValidName(name) || endpoint == nullptr)
      return DiscoveryRegistryStatus::kInvalidName;
    for (uint32_t index = 0; index < kMaximumDiscoveryServices; ++index) {
      const Entry& entry = entries_[index];
      if (!entry.occupied || !SameName(entry.name, name)) continue;
      *endpoint = entry.endpoint;
      if (owner != nullptr) *owner = entry.owner;
      return DiscoveryRegistryStatus::kOk;
    }
    return DiscoveryRegistryStatus::kNotFound;
  }

  DiscoveryRegistryStatus Unregister(const char* name, uint64_t owner,
                                     uint32_t* endpoint = nullptr) {
    if (!ValidName(name) || owner == 0)
      return DiscoveryRegistryStatus::kInvalidName;
    for (uint32_t index = 0; index < kMaximumDiscoveryServices; ++index) {
      Entry& entry = entries_[index];
      if (!entry.occupied || !SameName(entry.name, name)) continue;
      if (entry.owner != owner)
        return DiscoveryRegistryStatus::kPermissionDenied;
      if (endpoint != nullptr) *endpoint = entry.endpoint;
      entry = Entry{};
      return DiscoveryRegistryStatus::kOk;
    }
    return DiscoveryRegistryStatus::kNotFound;
  }

  uint32_t RemoveOwner(uint64_t owner) {
    if (owner == 0) return 0;
    uint32_t removed = 0;
    for (uint32_t index = 0; index < kMaximumDiscoveryServices; ++index) {
      Entry& entry = entries_[index];
      if (!entry.occupied || entry.owner != owner) continue;
      entry = Entry{};
      ++removed;
    }
    return removed;
  }

 private:
  struct Entry {
    bool occupied = false;
    uint64_t owner = 0;
    uint32_t endpoint = 0;
    char name[kMaximumDiscoveryNameBytes + 1]{};
  };

  static bool ValidName(const char* name) {
    if (name == nullptr || name[0] == '\0') return false;
    for (uint32_t index = 0; index <= kMaximumDiscoveryNameBytes; ++index) {
      if (name[index] == '\0') return true;
    }
    return false;
  }

  static bool SameName(const char* left, const char* right) {
    for (uint32_t index = 0;; ++index) {
      if (left[index] != right[index]) return false;
      if (left[index] == '\0') return true;
    }
  }

  static void CopyName(char* destination, const char* source) {
    uint32_t index = 0;
    for (; index < kMaximumDiscoveryNameBytes && source[index] != '\0';
         ++index) {
      destination[index] = source[index];
    }
    destination[index] = '\0';
  }

  Entry entries_[kMaximumDiscoveryServices]{};
};

}  // namespace ooos::module

#endif  // OOOS_DISCOVERY_REGISTRY_H_
