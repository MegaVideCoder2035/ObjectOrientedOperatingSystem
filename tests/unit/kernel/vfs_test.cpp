#include <cstdint>
#include <string>
#include <vector>

#include "ooos/vfs.h"
#include "support/erofs_image.h"
#include "test_harness.h"

namespace {

using ooos::ErofsStatus;
using ooos::FileId;
using ooos::FileStatus;
using ooos::FolderId;
using ooos::ServiceId;
using ooos::ServiceStatus;
using ooos::VirtualFileSystem;
using ooos_test::BuildErofsImage;
using ooos_test::Bytes;
using ooos_test::ErofsTestFile;

std::vector<uint8_t> TestImage() {
  const std::vector<ErofsTestFile> files = {
      {"etc/boot.conf", Bytes("version 1\n")},
      {"readme.txt", Bytes("hello")},
  };
  return BuildErofsImage(files);
}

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

int NameValidation() {
  VirtualFileSystem vfs;
  vfs.Initialize();
  FolderId folder = 0;
  FileId file = 0;
  const char* invalid_names[] = {"", ".", "..", "a/b", "a\\b", "a\x01",
                                 "\x7f"};
  for (const char* name : invalid_names) {
    OOOS_CHECK(vfs.CreateFolder(vfs.Root(), name, &folder) ==
               ServiceStatus::kInvalidName);
    OOOS_CHECK(vfs.CreateFileAt(vfs.Root(), name, 21, &file) ==
               FileStatus::kInvalidName);
    OOOS_CHECK(vfs.LookupFileAt(vfs.Root(), name, &file) ==
               FileStatus::kInvalidName);
  }
  // A name with a leading dot is still valid when it is not a path component
  // alias.
  OOOS_CHECK(vfs.CreateFolder(vfs.Root(), ".hidden", &folder) ==
             ServiceStatus::kOk);
  return 0;
}

int MountRoutingAndFiles() {
  const std::vector<uint8_t> image = TestImage();
  VirtualFileSystem vfs;
  vfs.Initialize();
  OOOS_CHECK(!vfs.ErofsMounted());

  FolderId system = 0;
  FolderId storage = 0;
  FolderId child = 0;
  FolderId erofs = 0;
  OOOS_CHECK(vfs.CreateFolder(vfs.Root(), "system", &system) ==
             ServiceStatus::kOk);
  OOOS_CHECK(vfs.CreateFolder(system, "storage", &storage) ==
             ServiceStatus::kOk);
  OOOS_CHECK(vfs.CreateFolder(storage, "child", &child) ==
             ServiceStatus::kOk);
  OOOS_CHECK(vfs.CreateFolder(vfs.Root(), "erofs", &erofs) ==
             ServiceStatus::kOk);

  // An invalid image does not create a mount or mark the driver as mounted.
  const uint8_t bad_image[4] = {0, 0, 0, 0};
  OOOS_CHECK(vfs.MountErofs(erofs, bad_image, sizeof(bad_image), 2) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(!vfs.ErofsMounted());
  OOOS_CHECK(vfs.FolderService(erofs, &system) == ServiceStatus::kNotFound);
  OOOS_CHECK(vfs.MountErofs(erofs, nullptr, 0, 2) ==
             ServiceStatus::kInvalidMount);

  // EROFS is mounted before any other filesystem.
  OOOS_CHECK(vfs.MountErofs(erofs, image.data(),
                            static_cast<uint32_t>(image.size()),
                            2) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.ErofsMounted());
  OOOS_CHECK(vfs.MountErofs(erofs, image.data(),
                            static_cast<uint32_t>(image.size()),
                            2) == ServiceStatus::kAlreadyMounted);
  OOOS_CHECK(vfs.MountFolder(system, 1) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.MountFolder(storage, 3) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.MountFolder(system, 4) == ServiceStatus::kAlreadyMounted);
  OOOS_CHECK(vfs.MountFolder(0, 4) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(vfs.MountFolder(99, 4) == ServiceStatus::kInvalidMount);

  // Mounted service routing still crosses mounts and follows ancestors.
  FolderId folder = 0;
  ServiceId service = 0;
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/erofs/etc", &folder, &service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder != 0 && service == 2);
  const FolderId etc = folder;
  OOOS_CHECK(vfs.FolderService(etc, &service) == ServiceStatus::kOk &&
             service == 2);
  OOOS_CHECK(vfs.ResolvePath(etc, "../", &folder, &service) ==
             ServiceStatus::kOk && folder == erofs && service == 2);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system/storage", &folder,
                             &service) == ServiceStatus::kOk);
  OOOS_CHECK(folder == storage && service == 3);
  OOOS_CHECK(vfs.ResolvePath(storage, "child", &folder, &service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder == child && service == 3);
  OOOS_CHECK(vfs.FolderService(vfs.Root(), &service) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(vfs.FolderService(0, &service) == ServiceStatus::kInvalidMount);

  // An unavailable mount blocks path and service resolution until restored.
  OOOS_CHECK(vfs.SetMountAvailable(3, false) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.ResolvePath(vfs.Root(), "/system/storage", &folder,
                             &service) == ServiceStatus::kInvalidMount);
  OOOS_CHECK(vfs.FolderService(storage, &service) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(vfs.SetMountAvailable(3, true) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.RebindMount(3, 7) == ServiceStatus::kOk);
  OOOS_CHECK(vfs.FolderService(child, &service) == ServiceStatus::kOk &&
             service == 7);

  // EROFS lookup and reads use the mounted image.
  FileId file = 0;
  OOOS_CHECK(vfs.LookupFile("/erofs/etc", "boot.conf", &file) ==
             FileStatus::kOk);
  const FileId boot_conf = file;
  OOOS_CHECK(vfs.LookupFileAt(etc, "boot.conf", &file) == FileStatus::kOk &&
             file == boot_conf);
  OOOS_CHECK(vfs.LookupFile("/erofs", "readme.txt", &file) ==
             FileStatus::kOk);
  OOOS_CHECK(vfs.LookupFile("/erofs/etc", "missing", &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(vfs.LookupFile("/erofs/etc/boot.conf", "x", &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(vfs.LookupFileAt(0, "boot.conf", &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(vfs.LookupFile("/system/storage", "boot.conf", &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(vfs.LookupFile("/erofs/etc", "bad/name", &file) ==
             FileStatus::kInvalidName);

  uint8_t content[16]{};
  uint32_t length = 0;
  OOOS_CHECK(vfs.ReadFile(boot_conf, 21, 0, content, sizeof(content),
                          &length) == FileStatus::kOk);
  OOOS_CHECK(length == 10 && content[0] == 'v' && content[7] == ' ' &&
             content[9] == '\n');
  OOOS_CHECK(vfs.ReadFile(boot_conf, 21, 2, content, 3, &length) ==
             FileStatus::kOk);
  OOOS_CHECK(length == 3 && content[0] == 'r' && content[1] == 's' &&
             content[2] == 'i');
  OOOS_CHECK(vfs.ReadFile(boot_conf, 21, 10, content, sizeof(content),
                          &length) == FileStatus::kOk && length == 0);
  OOOS_CHECK(vfs.ReadFile(boot_conf, 0, 0, content, sizeof(content),
                          &length) == FileStatus::kPermissionDenied);
  OOOS_CHECK(vfs.ReadFile(999, 21, 0, content, sizeof(content), &length) ==
             FileStatus::kNotFound);
  uint32_t size = 0;
  OOOS_CHECK(vfs.FileSize(boot_conf, &size) == FileStatus::kOk && size == 10);
  OOOS_CHECK(vfs.FileSize(999, &size) == FileStatus::kNotFound);
  OOOS_CHECK(vfs.FileSize(boot_conf, nullptr) == FileStatus::kInvalidContent);

  // EROFS is read-only. Folders outside the image are not part of the driver.
  OOOS_CHECK(vfs.CreateFile("/erofs/etc", "new.txt", 21, &file) ==
             FileStatus::kReadOnly);
  OOOS_CHECK(vfs.CreateFileAt(erofs, "new.txt", 21, &file) ==
             FileStatus::kReadOnly);
  OOOS_CHECK(vfs.CreateFile("/system/storage", "new.txt", 21, &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(vfs.CreateFile("/erofs/etc", "bad/name", 21, &file) ==
             FileStatus::kInvalidName);
  const uint8_t data[] = {'x'};
  OOOS_CHECK(vfs.WriteFile(boot_conf, 21, 0, data, sizeof(data)) ==
             FileStatus::kReadOnly);
  OOOS_CHECK(vfs.WriteFile(999, 21, 0, data, sizeof(data)) ==
             FileStatus::kNotFound);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"vfs.path_rules", PathRules},
      {"vfs.name_validation", NameValidation},
      {"vfs.mount_routing_and_erofs_files", MountRoutingAndFiles},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
