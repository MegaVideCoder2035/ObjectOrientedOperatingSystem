#include <stdint.h>

#include "ooos/discovery_registry.h"
#include "test_harness.h"

namespace {

using ooos::module::DiscoveryRegistry;
using ooos::module::DiscoveryRegistryStatus;
using ooos::module::kMaximumDiscoveryNameBytes;
using ooos::module::kMaximumDiscoveryServices;

int OwnershipAndLookup() {
  DiscoveryRegistry registry;
  registry.Initialize();
  OOOS_CHECK(registry.Register("echo", 4, 91) ==
             DiscoveryRegistryStatus::kOk);
  OOOS_CHECK(registry.Register("echo", 5, 92) ==
             DiscoveryRegistryStatus::kAlreadyRegistered);
  uint32_t endpoint = 0;
  uint32_t owner = 0;
  OOOS_CHECK(registry.Lookup("echo", &endpoint, &owner) ==
             DiscoveryRegistryStatus::kOk);
  OOOS_CHECK(endpoint == 91 && owner == 4);
  OOOS_CHECK(registry.Unregister("echo", 5) ==
             DiscoveryRegistryStatus::kPermissionDenied);
  OOOS_CHECK(registry.Unregister("echo", 4, &endpoint) ==
             DiscoveryRegistryStatus::kOk);
  OOOS_CHECK(endpoint == 91);
  OOOS_CHECK(registry.Lookup("echo", &endpoint) ==
             DiscoveryRegistryStatus::kNotFound);
  return 0;
}

int OwnerCleanupAndCapacity() {
  DiscoveryRegistry registry;
  registry.Initialize();
  char name[kMaximumDiscoveryNameBytes + 1]{};
  for (uint32_t index = 0; index < kMaximumDiscoveryServices; ++index) {
    name[0] = static_cast<char>('a' + index);
    name[1] = '\0';
    OOOS_CHECK(registry.Register(name, index + 1, index + 100) ==
               DiscoveryRegistryStatus::kOk);
  }
  OOOS_CHECK(registry.Register("full", 20, 200) ==
             DiscoveryRegistryStatus::kTableFull);
  OOOS_CHECK(registry.RemoveOwner(0) == 0);
  OOOS_CHECK(registry.RemoveOwner(3) == 1);
  OOOS_CHECK(registry.Register("full", 20, 200) ==
             DiscoveryRegistryStatus::kOk);

  for (uint32_t index = 0; index < kMaximumDiscoveryNameBytes; ++index)
    name[index] = 'x';
  name[kMaximumDiscoveryNameBytes] = '\0';
  OOOS_CHECK(registry.Register(name, 30, 300) ==
             DiscoveryRegistryStatus::kTableFull);
  OOOS_CHECK(registry.RemoveOwner(1) == 1);
  OOOS_CHECK(registry.Register(name, 30, 300) ==
             DiscoveryRegistryStatus::kOk);
  return 0;
}

int RejectInvalidInputs() {
  DiscoveryRegistry registry;
  registry.Initialize();
  uint32_t endpoint = 0;
  OOOS_CHECK(registry.Register(nullptr, 1, 1) ==
             DiscoveryRegistryStatus::kInvalidName);
  OOOS_CHECK(registry.Register("", 1, 1) ==
             DiscoveryRegistryStatus::kInvalidName);
  OOOS_CHECK(registry.Register("name", 0, 1) ==
             DiscoveryRegistryStatus::kInvalidName);
  OOOS_CHECK(registry.Register("name", 1, 0) ==
             DiscoveryRegistryStatus::kInvalidName);
  OOOS_CHECK(registry.Lookup("name", nullptr) ==
             DiscoveryRegistryStatus::kInvalidName);
  OOOS_CHECK(registry.Unregister("name", 0) ==
             DiscoveryRegistryStatus::kInvalidName);
  char too_long[kMaximumDiscoveryNameBytes + 2]{};
  for (uint32_t index = 0; index < sizeof(too_long) - 1; ++index)
    too_long[index] = 'z';
  OOOS_CHECK(registry.Lookup(too_long, &endpoint) ==
             DiscoveryRegistryStatus::kInvalidName);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"discovery_registry.ownership_and_lookup", OwnershipAndLookup},
      {"discovery_registry.owner_cleanup_and_capacity", OwnerCleanupAndCapacity},
      {"discovery_registry.invalid_inputs", RejectInvalidInputs},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
