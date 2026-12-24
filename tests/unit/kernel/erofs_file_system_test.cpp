#include <cstdint>
#include <string>
#include <vector>

#include "ooos/erofs.h"
#include "ooos/erofs_file_system.h"
#include "support/erofs_image.h"
#include "test_harness.h"

namespace {

using ooos::ErofsFileSystem;
using ooos::ErofsImage;
using ooos::ErofsStatus;
using ooos::FileId;
using ooos::FileStatus;
using ooos::FolderId;
using ooos::FolderTree;
using ooos::ServiceStatus;
using ooos_test::BuildErofsImage;
using ooos_test::Bytes;
using ooos_test::ErofsTestFile;

int MountAndRead() {
  const std::vector<ErofsTestFile> files = {
      {"etc/boot.conf", Bytes("version 1\n")},
      {"readme.txt", Bytes("hello")},
      {"dir/sub/data.bin", {0, 1, 2, 3}},
  };
  const std::vector<uint8_t> image = BuildErofsImage(files);
  ErofsImage reader;
  OOOS_CHECK(reader.Initialize(image.data(),
                               static_cast<uint32_t>(image.size())) ==
             ErofsStatus::kOk);

  FolderTree folders;
  folders.Initialize();
  FolderId erofs = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "erofs", &erofs) ==
             ServiceStatus::kOk);
  ErofsFileSystem driver;
  driver.Initialize();
  OOOS_CHECK(driver.Mount(&reader, &folders, erofs));
  OOOS_CHECK(driver.ContainsFolder(erofs));
  OOOS_CHECK(!driver.ContainsFolder(folders.Root()));

  // Image paths create their parent folders below the mount folder.
  FolderId etc = 0;
  OOOS_CHECK(folders.Lookup(erofs, "etc", &etc) == ServiceStatus::kOk);
  OOOS_CHECK(driver.ContainsFolder(etc));
  FolderId dir = 0;
  FolderId sub = 0;
  OOOS_CHECK(folders.Lookup(erofs, "dir", &dir) == ServiceStatus::kOk);
  OOOS_CHECK(folders.Lookup(dir, "sub", &sub) == ServiceStatus::kOk);
  OOOS_CHECK(driver.ContainsFolder(sub));

  FileId file = 0;
  OOOS_CHECK(driver.Lookup(etc, "boot.conf", &file) == FileStatus::kOk);
  uint32_t size = 0;
  OOOS_CHECK(driver.Size(file, &size) == FileStatus::kOk && size == 10);
  uint8_t content[16]{};
  uint32_t length = 0;
  OOOS_CHECK(driver.Read(file, 21, 0, content, sizeof(content), &length) ==
             FileStatus::kOk);
  OOOS_CHECK(length == 10 && content[0] == 'v' && content[9] == '\n');
  OOOS_CHECK(driver.Read(file, 21, 2, content, 3, &length) ==
             FileStatus::kOk && length == 3 && content[0] == 'r');
  OOOS_CHECK(driver.Read(file, 21, 10, content, sizeof(content), &length) ==
             FileStatus::kOk && length == 0);
  OOOS_CHECK(driver.Read(file, 0, 0, content, sizeof(content), &length) ==
             FileStatus::kPermissionDenied);
  OOOS_CHECK(driver.Read(999, 21, 0, content, sizeof(content), &length) ==
             FileStatus::kNotFound);

  FileId readme = 0;
  OOOS_CHECK(driver.Lookup(erofs, "readme.txt", &readme) == FileStatus::kOk);
  OOOS_CHECK(driver.Read(readme, 21, 0, content, sizeof(content), &length) ==
             FileStatus::kOk && length == 5 && content[4] == 'o');
  FileId data = 0;
  OOOS_CHECK(driver.Lookup(sub, "data.bin", &data) == FileStatus::kOk);
  OOOS_CHECK(driver.Lookup(etc, "missing", &file) == FileStatus::kNotFound);
  OOOS_CHECK(driver.Lookup(folders.Root(), "readme.txt", &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(driver.Lookup(etc, "bad/name", &file) ==
             FileStatus::kInvalidName);
  OOOS_CHECK(driver.Lookup(etc, "boot.conf", nullptr) ==
             FileStatus::kInvalidName);

  // Every create or write on an EROFS folder or file is read-only.
  const uint8_t byte = 0x5A;
  OOOS_CHECK(driver.Create(etc, "new.txt", 21, &file) ==
             FileStatus::kReadOnly);
  OOOS_CHECK(driver.Create(erofs, "new.txt", 21, &file) ==
             FileStatus::kReadOnly);
  OOOS_CHECK(driver.Create(folders.Root(), "new.txt", 21, &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(driver.Write(readme, 21, 0, &byte, 1) == FileStatus::kReadOnly);
  OOOS_CHECK(driver.Write(999, 21, 0, &byte, 1) == FileStatus::kNotFound);
  OOOS_CHECK(driver.Size(0, &size) == FileStatus::kNotFound);
  OOOS_CHECK(driver.Size(readme, nullptr) == FileStatus::kInvalidContent);
  return 0;
}

int RejectsBadMounts() {
  FolderTree folders;
  folders.Initialize();
  FolderId erofs = 0;
  OOOS_CHECK(folders.Create(folders.Root(), "erofs", &erofs) ==
             ServiceStatus::kOk);
  ErofsFileSystem driver;
  driver.Initialize();
  OOOS_CHECK(!driver.Mount(nullptr, &folders, erofs));
  ErofsImage uninitialized;
  OOOS_CHECK(!driver.Mount(&uninitialized, &folders, erofs));
  OOOS_CHECK(!driver.Mount(&uninitialized, nullptr, erofs));
  OOOS_CHECK(!driver.Mount(&uninitialized, &folders, 99));

  // A file and a folder cannot use the same name.
  const std::vector<ErofsTestFile> conflict_files = {
      {"a", Bytes("x")},
      {"a/b", Bytes("y")},
  };
  const std::vector<uint8_t> conflict = BuildErofsImage(conflict_files);
  ErofsImage reader;
  OOOS_CHECK(reader.Initialize(conflict.data(),
                               static_cast<uint32_t>(conflict.size())) ==
             ErofsStatus::kOk);
  OOOS_CHECK(!driver.Mount(&reader, &folders, erofs));

  // VFS name limits are shorter than the EROFS path component limit.
  const std::vector<ErofsTestFile> long_files = {
      {std::string(ooos::kMaximumFolderName + 1, 'a'), Bytes("x")},
  };
  const std::vector<uint8_t> long_image = BuildErofsImage(long_files);
  OOOS_CHECK(reader.Initialize(long_image.data(),
                               static_cast<uint32_t>(long_image.size())) ==
             ErofsStatus::kOk);
  FolderTree second;
  second.Initialize();
  FolderId second_erofs = 0;
  OOOS_CHECK(second.Create(second.Root(), "erofs", &second_erofs) ==
             ServiceStatus::kOk);
  OOOS_CHECK(!driver.Mount(&reader, &second, second_erofs));
  OOOS_CHECK(!driver.ContainsFolder(second_erofs));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"erofs_file_system.mount_and_read", MountAndRead},
      {"erofs_file_system.rejects_bad_mounts", RejectsBadMounts},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
