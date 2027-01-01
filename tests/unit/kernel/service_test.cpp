#include <cstdint>

#include "ooos/filesystem_v2_protocol.h"
#include "ooos/mount_table.h"
#include "ooos/service.h"
#include "ooos/vfs_namespace.h"
#include "test_harness.h"

namespace {

using ooos::EndpointId;
using ooos::FolderId;
using ooos::FolderTree;
using ooos::kFilesystemProtocolVersion1;
using ooos::kFilesystemProtocolVersion2;
using ooos::kMaximumMountParameterBytes;
using ooos::MountInfo;
using ooos::MountTable;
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
  EndpointId by_id = 0;
  OOOS_CHECK(services.LookupEndpointForService(service, &by_id) ==
             ServiceStatus::kOk && by_id == 3);
  OOOS_CHECK(services.LookupEndpointForService(service, nullptr) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(services.LookupEndpointForService(0, &by_id) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(services.LookupEndpointForService(99, &by_id) ==
             ServiceStatus::kNotFound);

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

int ServiceRegistryUnregisterOwner() {
  ServiceRegistry services;
  services.Initialize();
  ServiceId first = 0;
  ServiceId second = 0;
  ServiceId other = 0;
  OOOS_CHECK(services.Register("first", 7, 11, &first) == ServiceStatus::kOk);
  OOOS_CHECK(services.Register("second", 7, 12, &second) == ServiceStatus::kOk);
  OOOS_CHECK(services.Register("other", 8, 13, &other) == ServiceStatus::kOk);

  ServiceId removed[ServiceRegistry::kMaximumServices]{};
  OOOS_CHECK(services.UnregisterOwner(0, removed,
                                      ServiceRegistry::kMaximumServices) == 0);
  OOOS_CHECK(services.UnregisterOwner(7, removed,
                                      ServiceRegistry::kMaximumServices) == 2);
  OOOS_CHECK((removed[0] == first && removed[1] == second) ||
             (removed[0] == second && removed[1] == first));
  ServiceId looked_up = 0;
  OOOS_CHECK(services.Lookup("first", &looked_up) == ServiceStatus::kNotFound);
  OOOS_CHECK(services.Lookup("second", &looked_up) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(services.Lookup("other", &looked_up) == ServiceStatus::kOk);
  OOOS_CHECK(looked_up == other);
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
  char child_name[ooos::kMaximumFolderName + 1]{};
  uint32_t child_name_length = 0;
  OOOS_CHECK(folders.ChildAt(folders.Root(), 0, &looked_up, child_name,
                             sizeof(child_name), &child_name_length) ==
             ServiceStatus::kOk);
  OOOS_CHECK(looked_up == system && child_name_length == 6 &&
             child_name[0] == 's' && child_name[5] == 'm');
  OOOS_CHECK(folders.ChildAt(folders.Root(), 1, &looked_up, child_name,
                             sizeof(child_name), &child_name_length) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(folders.ChildAt(folders.Root(), 0, &looked_up, child_name, 6,
                             &child_name_length) == ServiceStatus::kTableFull);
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

int FolderTreeParent() {
  FolderTree folders;
  folders.Initialize();
  FolderId system = 0;
  FolderId services = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "system", &system) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(system, "services", &services) ==
             ServiceStatus::kOk);
  FolderId parent = 0;
  OOOS_CHECK(folders.Parent(system, &parent) == ServiceStatus::kOk);
  OOOS_CHECK(parent == folders.Root());
  OOOS_CHECK(folders.Parent(services, &parent) == ServiceStatus::kOk);
  OOOS_CHECK(parent == system);
  OOOS_CHECK(folders.Parent(folders.Root(), &parent) == ServiceStatus::kOk);
  OOOS_CHECK(parent == folders.Root());
  OOOS_CHECK(folders.Parent(0, &parent) == ServiceStatus::kNotFound);
  OOOS_CHECK(folders.Parent(99, &parent) == ServiceStatus::kNotFound);
  OOOS_CHECK(folders.Parent(system, nullptr) == ServiceStatus::kNotFound);
  OOOS_CHECK(folders.IsValid(services));
  OOOS_CHECK(!folders.IsValid(0));
  OOOS_CHECK(!folders.IsValid(99));
  return 0;
}

int FolderTreeMovePreservesIdentityAndRejectsCycles() {
  FolderTree folders;
  folders.Initialize();
  FolderId source_parent = 0;
  FolderId destination_parent = 0;
  FolderId child = 0;
  FolderId grandchild = 0;
  FolderId collision = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "source", &source_parent) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(folders.Root(), "destination",
                            &destination_parent) == ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(source_parent, "child", &child) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(child, "leaf", &grandchild) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(destination_parent, "taken", &collision) ==
             ServiceStatus::kOk);

  OOOS_CHECK(folders.Move(child, destination_parent, "renamed") ==
             ServiceStatus::kOk);
  FolderId found = 0;
  OOOS_CHECK(folders.Lookup(destination_parent, "renamed", &found) ==
             ServiceStatus::kOk);
  OOOS_CHECK(found == child && folders.IsValid(grandchild));
  FolderId parent = 0;
  OOOS_CHECK(folders.Parent(child, &parent) == ServiceStatus::kOk &&
             parent == destination_parent);
  OOOS_CHECK(folders.Lookup(child, "leaf", &found) == ServiceStatus::kOk &&
             found == grandchild);
  char path[ooos::kMaximumFolderPath + 1]{};
  uint32_t path_length = 0;
  OOOS_CHECK(folders.RelativePath(folders.Root(), grandchild, path,
                                  sizeof(path), &path_length) ==
             ServiceStatus::kOk);
  OOOS_CHECK(path_length == 24 && path[0] == 'd' && path[12] == 'r');

  OOOS_CHECK(folders.Move(child, destination_parent, "taken") ==
             ServiceStatus::kAlreadyRegistered);
  OOOS_CHECK(folders.Move(destination_parent, grandchild, "cycle") ==
             ServiceStatus::kPermissionDenied);
  OOOS_CHECK(folders.Move(folders.Root(), destination_parent, "root") ==
             ServiceStatus::kPermissionDenied);
  OOOS_CHECK(folders.Lookup(destination_parent, "renamed", &found) ==
             ServiceStatus::kOk && found == child);
  return 0;
}

int FolderTreeRelativePath() {
  FolderTree folders;
  folders.Initialize();
  uint32_t erofs = 0;
  uint32_t etc = 0;
  uint32_t nested = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "erofs", &erofs) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(erofs, "etc", &etc) == ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(etc, "nested", &nested) == ServiceStatus::kOk);
  char path[ooos::kMaximumFolderPath + 1]{};
  uint32_t length = 0;
  OOOS_CHECK(folders.RelativePath(erofs, nested, path, sizeof(path), &length) ==
             ServiceStatus::kOk);
  OOOS_CHECK(length == 10 && path[0] == 'e' && path[3] == '/' &&
             path[4] == 'n' && path[10] == '\0');
  OOOS_CHECK(folders.RelativePath(erofs, erofs, path, sizeof(path), &length) ==
             ServiceStatus::kOk);
  OOOS_CHECK(length == 0 && path[0] == '\0');
  OOOS_CHECK(folders.RelativePath(erofs, nested, path, 3, &length) ==
             ServiceStatus::kTableFull);
  return 0;
}

int FolderTreeRemoveRequiresEmptyNonRootFolder() {
  FolderTree folders;
  folders.Initialize();
  FolderId parent = 0;
  FolderId child = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "parent", &parent) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folders.Create(parent, "child", &child) == ServiceStatus::kOk);
  OOOS_CHECK(folders.Remove(folders.Root()) ==
             ServiceStatus::kPermissionDenied);
  OOOS_CHECK(folders.Remove(parent) == ServiceStatus::kDirectoryNotEmpty);
  OOOS_CHECK(folders.Remove(child) == ServiceStatus::kOk);
  OOOS_CHECK(!folders.IsValid(child));
  OOOS_CHECK(folders.Remove(parent) == ServiceStatus::kOk);
  FolderId looked_up = 0;
  OOOS_CHECK(folders.Lookup(folders.Root(), "parent", &looked_up) ==
             ServiceStatus::kNotFound);
  return 0;
}

int MountTableBasics() {
  MountTable mounts;
  mounts.Initialize();
  const FolderId system = 2;
  ServiceId mounted = 0;
  const uint8_t partition_a[] = {0x11, 0x22};
  const uint8_t partition_b[] = {0x33};
  uint32_t first_instance = 0;
  uint32_t second_instance = 0;
  OOOS_CHECK(mounts.Unmount(system) == ServiceStatus::kNotFound);
  OOOS_CHECK(mounts.GetMount(system, &mounted) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(mounts.Mount(system, 0, nullptr, 0, nullptr,
                          kFilesystemProtocolVersion1) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(mounts.Mount(system, 5, partition_a, sizeof(partition_a),
                          &first_instance, kFilesystemProtocolVersion1) ==
             ServiceStatus::kOk);
  OOOS_CHECK(first_instance != 0);
  OOOS_CHECK(mounts.Mount(system, 5, nullptr, 0, nullptr,
                          kFilesystemProtocolVersion1) ==
             ServiceStatus::kAlreadyMounted);
  OOOS_CHECK(mounts.GetMount(system, &mounted) == ServiceStatus::kOk);
  OOOS_CHECK(mounted == 5);
  MountInfo mount_info{};
  OOOS_CHECK(mounts.GetMountInfo(system, &mount_info) == ServiceStatus::kOk);
  OOOS_CHECK(mount_info.folder == system &&
             mount_info.filesystem_service == 5 &&
             mount_info.instance_id == first_instance &&
             mount_info.parameter_length == sizeof(partition_a) &&
             mount_info.parameters[0] == partition_a[0] &&
             mount_info.parameters[1] == partition_a[1]);
  // Multiple mount instances can be served by one filesystem-type process.
  OOOS_CHECK(mounts.Mount(3, 5, partition_b, sizeof(partition_b),
                          &second_instance, kFilesystemProtocolVersion1) ==
             ServiceStatus::kOk);
  OOOS_CHECK(second_instance != first_instance);
  OOOS_CHECK(mounts.GetMountInfo(3, &mount_info) == ServiceStatus::kOk);
  OOOS_CHECK(mount_info.filesystem_service == 5 &&
             mount_info.instance_id == second_instance &&
             mount_info.parameter_length == sizeof(partition_b) &&
             mount_info.parameters[0] == partition_b[0]);
  OOOS_CHECK(mounts.Mount(4, 5, nullptr, sizeof(partition_b), nullptr,
                          kFilesystemProtocolVersion1) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(mounts.Mount(4, 5, partition_a,
                          kMaximumMountParameterBytes + 1, nullptr,
                          kFilesystemProtocolVersion1) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(mounts.GetMount(system, nullptr) ==
             ServiceStatus::kInvalidMount);
  // An unavailable mount returns kInvalidMount until it is restored.
  OOOS_CHECK(mounts.SetMountAvailable(5, false) == ServiceStatus::kOk);
  OOOS_CHECK(mounts.GetMount(system, &mounted) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(mounts.SetMountAvailable(5, true) == ServiceStatus::kOk);
  OOOS_CHECK(mounts.GetMount(system, &mounted) == ServiceStatus::kOk);
  OOOS_CHECK(mounts.SetMountAvailable(9, false) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(mounts.SetMountAvailable(0, false) ==
             ServiceStatus::kInvalidMount);
  // A rebind moves the mount to the new service ID.
  OOOS_CHECK(mounts.RebindMount(5, 7) == ServiceStatus::kOk);
  OOOS_CHECK(mounts.GetMount(system, &mounted) == ServiceStatus::kOk);
  OOOS_CHECK(mounted == 7);
  OOOS_CHECK(mounts.GetMountInfo(system, &mount_info) == ServiceStatus::kOk);
  OOOS_CHECK(mount_info.instance_id == first_instance &&
             mount_info.parameter_length == sizeof(partition_a) &&
             mount_info.parameters[1] == partition_a[1]);
  OOOS_CHECK(mounts.RebindMount(5, 8) == ServiceStatus::kNotFound);
  OOOS_CHECK(mounts.RebindMount(0, 8) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(mounts.GetMount(system, &mounted) == ServiceStatus::kOk);
  OOOS_CHECK(mounted == 7);
  OOOS_CHECK(mounts.Unmount(system) == ServiceStatus::kOk);
  OOOS_CHECK(mounts.GetMount(system, &mounted) ==
             ServiceStatus::kNotFound);
  // Invalid folder indexes.
  OOOS_CHECK(mounts.Mount(0, 5, nullptr, 0, nullptr,
                          kFilesystemProtocolVersion1) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(mounts.Mount(99, 5, nullptr, 0, nullptr,
                          kFilesystemProtocolVersion1) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(mounts.Unmount(0) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(mounts.GetMount(99, &mounted) ==
             ServiceStatus::kInvalidMount);
  return 0;
}

int MountTableRejectsOverlappingOofsDeviceRanges() {
  using namespace ooos::module;
  MountTable mounts;
  mounts.Initialize();
  auto mount = [&](FolderId folder, uint32_t endpoint, uint64_t first,
                   uint64_t count, uint64_t device_identity) {
    const OofsV2MountParameters parameters{endpoint, first, count};
    uint8_t encoded[kOofsV2MountParameterBytes]{};
    uint16_t encoded_length = 0;
    if (EncodeOofsV2MountParameters(parameters, encoded, sizeof(encoded),
                                    &encoded_length) !=
        FilesystemV2CodecStatus::kOk) {
      return ServiceStatus::kInvalidMount;
    }
    return mounts.Mount(folder, 5, encoded, encoded_length, nullptr,
                        kFilesystemProtocolVersion2, device_identity);
  };

  OOOS_CHECK(mount(2, 40, 100, 100, 0xabc) == ServiceStatus::kOk);
  OOOS_CHECK(mount(3, 40, 150, 25, 0xabc) ==
             ServiceStatus::kInvalidMount);
  // Different endpoints can be aliases for the same kernel-identified disk.
  OOOS_CHECK(mount(3, 41, 150, 25, 0xabc) ==
             ServiceStatus::kInvalidMount);
  // Adjacent ranges and ranges on distinct devices remain valid.
  OOOS_CHECK(mount(4, 41, 200, 50, 0xabc) == ServiceStatus::kOk);
  OOOS_CHECK(mount(5, 40, 150, 25, 0xdef) == ServiceStatus::kOk);

  MountInfo info{};
  OOOS_CHECK(mounts.GetMountInfo(2, &info) == ServiceStatus::kOk);
  OOOS_CHECK(info.device_identity == 0xabc);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"service.registry_basics", ServiceRegistryBasics},
      {"service.registry_table_full", ServiceRegistryTableFull},
      {"service.registry_unregister_owner", ServiceRegistryUnregisterOwner},
      {"service.folder_tree_basics", FolderTreeBasics},
      {"service.folder_tree_limits", FolderTreeLimits},
      {"service.folder_tree_parent", FolderTreeParent},
      {"service.folder_tree_move_identity_and_cycles",
       FolderTreeMovePreservesIdentityAndRejectsCycles},
      {"service.folder_tree_relative_path", FolderTreeRelativePath},
      {"service.folder_tree_remove_empty",
       FolderTreeRemoveRequiresEmptyNonRootFolder},
      {"service.mount_table_basics", MountTableBasics},
      {"service.mount_table_rejects_overlapping_oofs_ranges",
       MountTableRejectsOverlappingOofsDeviceRanges},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
