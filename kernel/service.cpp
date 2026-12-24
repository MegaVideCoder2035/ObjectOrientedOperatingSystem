#include "ooos/service.h"

namespace ooos {
namespace {

bool ValidName(const char* name, uint32_t maximum) {
  if (name == nullptr || name[0] == '\0') return false;
  for (uint32_t index = 0; index < maximum; ++index) {
    if (name[index] == '\0') return true;
  }
  return false;
}

bool SameName(const char* left, const char* right) {
  for (uint32_t index = 0;; ++index) {
    if (left[index] != right[index]) return false;
    if (left[index] == '\0') return true;
  }
}

void CopyName(char* destination, const char* source, uint32_t maximum) {
  uint32_t index = 0;
  for (; index < maximum && source[index] != '\0'; ++index)
    destination[index] = source[index];
  destination[index] = '\0';
}

}  // namespace

void ServiceRegistry::Initialize() {
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    entries_[index].occupied = false;
    entries_[index].id = 0;
    entries_[index].owner = 0;
    entries_[index].endpoint = 0;
    entries_[index].name[0] = '\0';
  }
}

ServiceStatus ServiceRegistry::Register(const char* name, ObjectId owner,
                                         EndpointId endpoint,
                                         ServiceId* service) {
  if (!ValidName(name, kMaximumServiceName + 1) || owner == 0 ||
      service == nullptr)
    return ServiceStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name))
      return ServiceStatus::kAlreadyRegistered;
  }
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (!entries_[index].occupied) {
      entries_[index].occupied = true;
      entries_[index].id = index + 1;
      entries_[index].owner = owner;
      entries_[index].endpoint = endpoint;
      CopyName(entries_[index].name, name, kMaximumServiceName);
      *service = entries_[index].id;
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kTableFull;
}

ServiceStatus ServiceRegistry::Lookup(const char* name, ServiceId* service) const {
  if (!ValidName(name, kMaximumServiceName + 1) || service == nullptr)
    return ServiceStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name)) {
      *service = entries_[index].id;
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus ServiceRegistry::LookupEndpoint(const char* name,
                                              EndpointId* endpoint) const {
  if (!ValidName(name, kMaximumServiceName + 1) || endpoint == nullptr)
    return ServiceStatus::kInvalidName;
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    if (entries_[index].occupied && SameName(entries_[index].name, name)) {
      *endpoint = entries_[index].endpoint;
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus ServiceRegistry::LookupEndpointForService(
    ServiceId service, EndpointId* endpoint) const {
  if (service == 0 || service > kMaximumServices || endpoint == nullptr ||
      !entries_[service - 1].occupied)
    return ServiceStatus::kNotFound;
  *endpoint = entries_[service - 1].endpoint;
  return ServiceStatus::kOk;
}

ServiceStatus ServiceRegistry::Get(ServiceId service, ObjectId requester,
                                    ObjectId* owner, EndpointId* endpoint) const {
  if (service == 0 || service > kMaximumServices || owner == nullptr ||
      endpoint == nullptr || !entries_[service - 1].occupied)
    return ServiceStatus::kNotFound;
  const Entry& entry = entries_[service - 1];
  if (requester != entry.owner && requester != 1)
    return ServiceStatus::kPermissionDenied;
  *owner = entry.owner;
  *endpoint = entry.endpoint;
  return ServiceStatus::kOk;
}

ServiceStatus ServiceRegistry::Unregister(ServiceId service, ObjectId owner) {
  if (service == 0 || service > kMaximumServices ||
      !entries_[service - 1].occupied)
    return ServiceStatus::kNotFound;
  Entry& entry = entries_[service - 1];
  if (entry.owner != owner && owner != 1) return ServiceStatus::kPermissionDenied;
  entry.occupied = false;
  entry.name[0] = '\0';
  return ServiceStatus::kOk;
}

uint32_t ServiceRegistry::UnregisterOwner(ObjectId owner, ServiceId* services,
                                          uint32_t capacity) {
  if (owner == 0 || services == nullptr || capacity < kMaximumServices)
    return 0;
  uint32_t count = 0;
  for (uint32_t index = 0; index < kMaximumServices; ++index) {
    Entry& entry = entries_[index];
    if (!entry.occupied || entry.owner != owner) continue;
    services[count++] = entry.id;
    entry = Entry{};
  }
  return count;
}

}  // namespace ooos
