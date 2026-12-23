#include <cstdint>

#include "ooos/vfs.h"
#include "test_harness.h"

namespace {

using ooos::FileId;
using ooos::FileStatus;
using ooos::FolderId;
using ooos::kMaximumFileContent;
using ooos::ServiceId;
using ooos::ServiceStatus;
using ooos::VirtualFileSystem;

int PathRules() {
  VirtualFileSystem vfs;
  vfs.Initialize();
  FolderId system = 0;
  FolderId services = 0;
  FolderId storage = 0;
  OOOS_CHECK(vfs.CreateFolder(vfs.Root(), "system", &system) ==
             ServiceStatus::kOk);
  OOOS_CHECK(vfs.CreateFolder(system, "services", &services) ==
             ServiceStatus::kOk);
  OOOS_CHECK(vfs.CreateFolder(system, "storage", &storage) ==
             ServiceStatus::kOk);

  FolderId folder = 0;
  ServiceId service = 0;
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/", &folder, &service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder == vfs.Root() && service == 0);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system/services", &folder) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder == services);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "system/services", &folder) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder == services);
  OOOS_CHECK(vfs.ResolvePath(system, "services", &folder) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder == services);
  // Dot, dot-dot, repeated slashes, and trailing slashes follow POSIX rules.
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system/./services/", &folder) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder == services);
  OOOS_CHECK(vfs.ResolvePath(services, "../../../system/./services/../storage",
                             &folder) == ServiceStatus::kOk);
  OOOS_CHECK(folder == storage);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system//storage///", &folder) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder == storage);

  // Error propagation.
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system/missing", &folder) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "", &folder) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), nullptr, &folder) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system", nullptr) ==
             ServiceStatus::kInvalidName);
  OOOS_CHECK(vfs.ResolvePath(0, "/", &folder) == ServiceStatus::kNotFound);
  OOOS_CHECK(vfs.ResolvePath(99, "/", &folder) == ServiceStatus::kNotFound);
  char long_component[ooos::kMaximumFolderName + 2]{};
  for (uint32_t index = 0; index <= ooos::kMaximumFolderName; ++index)
    long_component[index] = 'a';
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), long_component, &folder) ==
             ServiceStatus::kInvalidName);
  char long_path[ooos::kMaximumFolderPath + 2]{};
  for (uint32_t index = 0; index <= ooos::kMaximumFolderPath; ++index)
    long_path[index] = 'a';
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), long_path, &folder) ==
             ServiceStatus::kInvalidName);
  return 0;
}

int MountRoutingAndFiles() {
  VirtualFileSystem vfs;
  vfs.Initialize();
  FolderId system = 0;
  FolderId storage = 0;
  FolderId child = 0;
  OOOS_CHECK(vfs.CreateFolder(vfs.Root(), "system", &system) ==
             ServiceStatus::kOk);
  OOOS_CHECK(vfs.CreateFolder(system, "storage", &storage) ==
             ServiceStatus::kOk);
  OOOS_CHECK(vfs.CreateFolder(storage, "child", &child) ==
             ServiceStatus::kOk);
  OOOS_CHECK(vfs.MountFolder(system, 1) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.MountFolder(storage, 2) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.MountFolder(system, 3) == ServiceStatus::kAlreadyMounted);
  OOOS_CHECK(vfs.MountFolder(0, 3) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(vfs.MountFolder(99, 3) == ServiceStatus::kInvalidMount);

  FolderId folder = 0;
  ServiceId service = 0;
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system/storage", &folder,
                             &service) == ServiceStatus::kOk);
  OOOS_CHECK(folder == storage && service == 2);
  OOOS_CHECK(vfs.ResolvePath(storage, "child", &folder, &service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder == child && service == 2);
  OOOS_CHECK(vfs.FolderService(child, &service) == ServiceStatus::kOk);
  OOOS_CHECK(service == 2);
  OOOS_CHECK(vfs.FolderService(vfs.Root(), &service) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(vfs.FolderService(0, &service) == ServiceStatus::kInvalidMount);

  // An unavailable mount blocks path and service resolution until restored.
  OOOS_CHECK(vfs.SetMountAvailable(2, false) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system/storage", &folder,
                             &service) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(vfs.FolderService(storage, &service) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(vfs.SetMountAvailable(2, true) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.RebindMount(2, 7) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.FolderService(child, &service) == ServiceStatus::kOk &&
             service == 7);

  // File operations use the filesystem driver through the VFS interface.
  FileId file = 0;
  OOOS_CHECK(vfs.CreateFileAt(child, "boot.log", 21, &file) ==
             FileStatus::kOk);
  OOOS_CHECK(vfs.CreateFileAt(child, "boot.log", 21, &file) ==
             FileStatus::kAlreadyExists);
  OOOS_CHECK(vfs.LookupFileAt(child, "boot.log", &file) == FileStatus::kOk);
  OOOS_CHECK(vfs.LookupFile("/system/storage/child", "boot.log", &file) ==
             FileStatus::kOk);
  OOOS_CHECK(vfs.LookupFile("/system/storage/missing", "boot.log", &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(vfs.LookupFileAt(0, "boot.log", &file) == FileStatus::kNotFound);
  const uint8_t content[] = {'o', 'o', 'o', 's'};
  OOOS_CHECK(vfs.WriteFile(file, 22, 0, content, sizeof(content)) ==
             FileStatus::kPermissionDenied);
  OOOS_CHECK(vfs.WriteFile(file, 21, 0, content, sizeof(content)) ==
             FileStatus::kOk);
  uint8_t output[sizeof(content)]{};
  uint32_t length = 0;
  OOOS_CHECK(vfs.ReadFile(file, 22, 0, output, 2, &length) ==
             FileStatus::kOk);
  OOOS_CHECK(length == 2 && output[1] == 'o');
  OOOS_CHECK(vfs.ReadFile(file, 22, 0, output, sizeof(output), &length) ==
             FileStatus::kOk);
  OOOS_CHECK(length == sizeof(content) && output[3] == 's');
  OOOS_CHECK(vfs.ReadFile(file, 0, 0, output, sizeof(output), &length) ==
             FileStatus::kPermissionDenied);

  // Offset reads return up to the buffer size, or zero bytes at the end.
  uint32_t size = 0;
  OOOS_CHECK(vfs.FileSize(file, &size) == FileStatus::kOk && size == 4);
  OOOS_CHECK(vfs.ReadFile(file, 22, 2, output, sizeof(output), &length) ==
             FileStatus::kOk);
  OOOS_CHECK(length == 2 && output[0] == 'o' && output[1] == 's');
  OOOS_CHECK(vfs.ReadFile(file, 22, 4, output, sizeof(output), &length) ==
             FileStatus::kOk && length == 0);

  // A write past the end zero-fills the gap and grows the file.
  const uint8_t tail[] = {'x'};
  OOOS_CHECK(vfs.WriteFile(file, 21, 6, tail, sizeof(tail)) ==
             FileStatus::kOk);
  OOOS_CHECK(vfs.FileSize(file, &size) == FileStatus::kOk && size == 7);
  uint8_t full[7]{};
  OOOS_CHECK(vfs.ReadFile(file, 22, 0, full, sizeof(full), &length) ==
             FileStatus::kOk && length == 7);
  OOOS_CHECK(full[3] == 's' && full[4] == 0 && full[5] == 0 &&
             full[6] == 'x');
  OOOS_CHECK(vfs.WriteFile(file, 21, kMaximumFileContent, tail, 1) ==
             FileStatus::kInvalidContent);

  // A zero-length write at offset zero truncates the file.
  OOOS_CHECK(vfs.WriteFile(file, 21, 0, tail, 0) == FileStatus::kOk);
  OOOS_CHECK(vfs.FileSize(file, &size) == FileStatus::kOk && size == 0);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"vfs.path_rules", PathRules},
      {"vfs.mount_routing_and_files", MountRoutingAndFiles},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
