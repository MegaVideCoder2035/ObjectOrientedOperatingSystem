#include <cstdint>

#include "ooos/service.h"
#include "test_harness.h"

namespace {

using ooos::EndpointId;
using ooos::FolderId;
using ooos::FolderTree;
using ooos::ObjectId;
using ooos::ServiceId;
using ooos::ServiceRegistry;
using ooos::ServiceStatus;

int ServiceRegistryBasics() {
  ServiceRegistry services;
  services.Initialize();
  ServiceId service = 0;
  OOOS_CHECK(services.Register(nullptr, 2, 3, &service) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(services.Register("", 2, 3, &service) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(services.Register("folder", 2, 3, nullptr) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(services.Register("folder", 0, 3, &service) ==
             ServiceStatus::kInvalidName);

  OOOS_CHECK(services.Register("folder", 2, 3, &service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(service == 1);
  ServiceId duplicate = 0;
  OOOS_CHECK(services.Register("folder", 4, 5, &duplicate) ==
             ServiceStatus::kAlreadyRegistered);

  ServiceId looked_up = 0;
  OOOS_CHECK(services.Lookup("folder", &looked_up) == ServiceStatus::kOk);
  OOOS_CHECK(looked_up == service);
  OOOS_CHECK(services.Lookup("missing", &looked_up) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(services.Lookup(nullptr, &looked_up) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(services.Lookup("folder", nullptr) ==
             ServiceStatus::kInvalidName);

  ObjectId owner = 0;
  EndpointId endpoint = 0;
  OOOS_CHECK(services.Get(0, 2, &owner, &endpoint) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(services.Get(service, 2, nullptr, &endpoint) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(services.Get(service, 2, &owner, nullptr) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(services.Get(service, 4, &owner, &endpoint) ==
             ServiceStatus::kPermissionDenied);
  OOOS_CHECK(services.Get(service, 2, &owner, &endpoint) ==
             ServiceStatus::kOk);
  OOOS_CHECK(owner == 2 && endpoint == 3);
  // The kernel requester (ID 1) may inspect any service.
  OOOS_CHECK(services.Get(service, 1, &owner, &endpoint) ==
             ServiceStatus::kOk);

  OOOS_CHECK(services.Unregister(service, 4) ==
             ServiceStatus::kPermissionDenied);
  OOOS_CHECK(services.Unregister(service, 2) == ServiceStatus::kOk);
  OOOS_CHECK(services.Lookup("folder", &looked_up) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(services.Unregister(service, 2) == ServiceStatus::kNotFound);
  return 0;
}

int ServiceRegistryTableFull() {
  ServiceRegistry services;
  services.Initialize();
  for (uint32_t index = 0; index < ServiceRegistry::kMaximumServices;
       ++index) {
    char name[] = "service0";
    name[7] = static_cast<char>('0' + index);
    ServiceId service = 0;
    OOOS_CHECK(services.Register(name, 2, 3, &service) == ServiceStatus::kOk);
    OOOS_CHECK(service == index + 1);
  }
  ServiceId overflow = 0;
  OOOS_CHECK(services.Register("extra", 2, 3, &overflow) ==
             ServiceStatus::kTableFull);
  return 0;
}

int FolderTreeBasics() {
  FolderTree folders;
  folders.Initialize();
  FolderId child = 0;
  OOOS_CHECK(folders.Root() == 1);
  OOOS_CHECK(folders.Create(folders.Root(), nullptr, &child) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(folders.Create(folders.Root(), "", &child) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(folders.Create(folders.Root(), "system", nullptr) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(folders.Create(0, "system", &child) == ServiceStatus::kNotFound);
  OOOS_CHECK(folders.Create(99, "system", &child) ==
             ServiceStatus::kNotFound);

  FolderId system = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "system", &system) ==
             ServiceStatus::kOk);
  OOOS_CHECK(system != folders.Root());
  FolderId duplicate = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "system", &duplicate) ==
             ServiceStatus::kAlreadyRegistered);

  FolderId looked_up = 0;
  OOOS_CHECK(folders.Lookup(folders.Root(), "system", &looked_up) ==
             ServiceStatus::kOk);
  OOOS_CHECK(looked_up == system);
  OOOS_CHECK(folders.Lookup(system, "missing", &child) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(folders.Lookup(folders.Root(), nullptr, &child) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(folders.Lookup(0, "system", &child) == ServiceStatus::kNotFound);
  OOOS_CHECK(folders.Lookup(folders.Root(), "system", nullptr) ==
             ServiceStatus::kInvalidName);
  return 0;
}

int FolderTreeLimits() {
  FolderTree folders;
  folders.Initialize();
  // One folder has at most kMaximumChildren children.
  for (uint32_t index = 0; index < FolderTree::kMaximumChildren; ++index) {
    char name[] = "child0";
    name[5] = static_cast<char>('0' + index);
    FolderId child = 0;
    OOOS_CHECK(folders.Create(folders.Root(), name, &child) ==
               ServiceStatus::kOk);
  }
  FolderId overflow = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "extra", &overflow) ==
             ServiceStatus::kTableFull);

  // A name of exactly kMaximumFolderName characters is accepted; a longer one
  // is rejected.
  char long_name[ooos::kMaximumFolderName + 2]{};
  for (uint32_t index = 0; index < ooos::kMaximumFolderName + 1; ++index)
    long_name[index] = 'a';
  long_name[ooos::kMaximumFolderName + 1] = '\0';
  FolderId long_folder = 0;
  OOOS_CHECK(folders.Create(folders.Root(), long_name, &long_folder) ==
             ServiceStatus::kInvalidName);

  // The folder table has a fixed total capacity.
  FolderTree full;
  full.Initialize();
  FolderId parent = full.Root();
  FolderId created = 0;
  uint32_t count = 1;
  bool hit_table_full = false;
  while (count < FolderTree::kMaximumFolders) {
    char name[] = "dir0";
    name[3] = static_cast<char>('0' + (count % 10));
    if (full.Create(parent, name, &created) != ServiceStatus::kOk) break;
    parent = created;
    ++count;
  }
  char extra[] = "extra";
  if (full.Create(parent, extra, &created) == ServiceStatus::kTableFull)
    hit_table_full = true;
  OOOS_CHECK(hit_table_full);
  return 0;
}

int FolderTreeLookupPath() {
  FolderTree folders;
  folders.Initialize();
  FolderId system = 0;
  FolderId services = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "system", &system) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(system, "services", &services) ==
             ServiceStatus::kOk);

  FolderId child = 0;
  // Absolute and relative paths from the root.
  OOOS_CHECK(folders.LookupPath(folders.Root(), "/system/services", &child) ==
             ServiceStatus::kOk);
  OOOS_CHECK(child == services);
  OOOS_CHECK(folders.LookupPath(folders.Root(), "system/services", &child) ==
             ServiceStatus::kOk);
  OOOS_CHECK(child == services);
  OOOS_CHECK(folders.LookupPath(folders.Root(), "system", &child) ==
             ServiceStatus::kOk);
  OOOS_CHECK(child == system);
  // "/" returns the starting folder.
  OOOS_CHECK(folders.LookupPath(folders.Root(), "/", &child) ==
             ServiceStatus::kOk);
  OOOS_CHECK(child == folders.Root());
  OOOS_CHECK(folders.LookupPath(system, "/", &child) == ServiceStatus::kOk);
  OOOS_CHECK(child == system);

  // A missing component fails with kNotFound.
  OOOS_CHECK(folders.LookupPath(folders.Root(), "system/missing", &child) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(folders.LookupPath(folders.Root(), "/missing/services", &child) ==
             ServiceStatus::kNotFound);
  // An empty path and empty components are invalid names.
  OOOS_CHECK(folders.LookupPath(folders.Root(), "", &child) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(folders.LookupPath(folders.Root(), "system//services", &child) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(folders.LookupPath(folders.Root(), "/system//services", &child) ==
             ServiceStatus::kInvalidName);
  // A component longer than kMaximumFolderName is rejected.
  char long_path[ooos::kMaximumFolderName + 2]{};
  for (uint32_t index = 0; index < ooos::kMaximumFolderName + 1; ++index)
    long_path[index] = 'a';
  OOOS_CHECK(folders.LookupPath(folders.Root(), long_path, &child) ==
             ServiceStatus::kInvalidName);
  // Invalid start folder or null arguments.
  OOOS_CHECK(folders.LookupPath(0, "/", &child) == ServiceStatus::kNotFound);
  OOOS_CHECK(folders.LookupPath(99, "/", &child) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(folders.LookupPath(folders.Root(), nullptr, &child) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(folders.LookupPath(folders.Root(), "/", nullptr) ==
             ServiceStatus::kNotFound);
  return 0;
}

int FolderTreeMount() {
  FolderTree folders;
  folders.Initialize();
  FolderId system = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "system", &system) ==
             ServiceStatus::kOk);
  ServiceId mounted = 0;
  OOOS_CHECK(folders.Unmount(system) == ServiceStatus::kNotFound);
  OOOS_CHECK(folders.GetMount(system, &mounted) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(folders.Mount(system, 0) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(folders.Mount(system, 5) == ServiceStatus::kOk);
  OOOS_CHECK(folders.Mount(system, 5) == ServiceStatus::kAlreadyMounted);
  OOOS_CHECK(folders.GetMount(system, &mounted) == ServiceStatus::kOk);
  OOOS_CHECK(mounted == 5);
  OOOS_CHECK(folders.GetMount(system, nullptr) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(folders.Unmount(system) == ServiceStatus::kOk);
  OOOS_CHECK(folders.GetMount(system, &mounted) ==
             ServiceStatus::kNotFound);
  // Invalid folder indexes.
  OOOS_CHECK(folders.Mount(0, 5) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(folders.Mount(99, 5) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(folders.Unmount(0) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(folders.GetMount(99, &mounted) ==
             ServiceStatus::kInvalidMount);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"service.registry_basics", ServiceRegistryBasics},
      {"service.registry_table_full", ServiceRegistryTableFull},
      {"service.folder_tree_basics", FolderTreeBasics},
      {"service.folder_tree_limits", FolderTreeLimits},
      {"service.folder_tree_lookup_path", FolderTreeLookupPath},
      {"service.folder_tree_mount", FolderTreeMount},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
