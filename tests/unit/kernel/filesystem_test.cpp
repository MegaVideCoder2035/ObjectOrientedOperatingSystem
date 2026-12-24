#include <cstdint>

#include "ooos/filesystem.h"
#include "test_harness.h"

namespace {

using ooos::DictionaryFileSystem;
using ooos::FileId;
using ooos::FileStatus;
using ooos::kMaximumFileContent;
using ooos::ObjectId;

int CreateLookupAndLimits() {
  DictionaryFileSystem filesystem;
  filesystem.Initialize();
  FileId file = 0;
  OOOS_CHECK(filesystem.Create(1, "notes", 7, &file) == FileStatus::kOk);
  const FileId notes = file;
  OOOS_CHECK(filesystem.Create(1, "notes", 7, &file) ==
             FileStatus::kAlreadyExists);
  OOOS_CHECK(filesystem.Create(1, "notes", 0, &file) ==
             FileStatus::kInvalidName);
  OOOS_CHECK(filesystem.Create(1, "", 7, &file) == FileStatus::kInvalidName);
  OOOS_CHECK(filesystem.Create(1, "bad/name", 7, &file) ==
             FileStatus::kInvalidName);
  OOOS_CHECK(filesystem.Create(1, nullptr, 7, &file) ==
             FileStatus::kInvalidName);
  OOOS_CHECK(filesystem.Lookup(1, "notes", &file) == FileStatus::kOk &&
             file == notes);
  OOOS_CHECK(filesystem.Lookup(1, "missing", &file) ==
             FileStatus::kNotFound);
  OOOS_CHECK(filesystem.Lookup(1, "bad/name", &file) ==
             FileStatus::kInvalidName);
  OOOS_CHECK(filesystem.Lookup(1, "notes", nullptr) ==
             FileStatus::kInvalidName);

  // The prototype driver holds 16 files.
  for (uint32_t index = 1; index < DictionaryFileSystem::kMaximumFiles;
       ++index) {
    char name[] = "file0";
    name[4] = static_cast<char>('0' + index);
    OOOS_CHECK(filesystem.Create(1, name, 7, &file) == FileStatus::kOk);
  }
  OOOS_CHECK(filesystem.Create(1, "overflow", 7, &file) ==
             FileStatus::kTableFull);
  return 0;
}

int ReadWriteAndOwnership() {
  DictionaryFileSystem filesystem;
  filesystem.Initialize();
  FileId file = 0;
  OOOS_CHECK(filesystem.Create(2, "notes", 7, &file) == FileStatus::kOk);
  const uint8_t content[] = {'o', 'o', 'o', 's'};
  OOOS_CHECK(filesystem.Write(file, 8, 0, content, sizeof(content)) ==
             FileStatus::kPermissionDenied);
  OOOS_CHECK(filesystem.Write(file, 7, 0, content, sizeof(content)) ==
             FileStatus::kOk);

  uint32_t size = 0;
  uint8_t output[sizeof(content)]{};
  OOOS_CHECK(filesystem.Size(file, &size) == FileStatus::kOk &&
             size == sizeof(content));
  OOOS_CHECK(filesystem.Read(file, 8, 0, output, 2, &size) ==
             FileStatus::kOk && size == 2 && output[1] == 'o');
  OOOS_CHECK(filesystem.Read(file, 8, 0, output, sizeof(output), &size) ==
             FileStatus::kOk && size == sizeof(content) && output[3] == 's');
  OOOS_CHECK(filesystem.Read(file, 0, 0, output, sizeof(output), &size) ==
             FileStatus::kPermissionDenied);
  OOOS_CHECK(filesystem.Read(0, 7, 0, output, sizeof(output), &size) ==
             FileStatus::kNotFound);
  OOOS_CHECK(filesystem.Read(file, 7, 0, nullptr, 1, &size) ==
             FileStatus::kInvalidContent);
  OOOS_CHECK(filesystem.Read(file, 7, 0, output, sizeof(output), nullptr) ==
             FileStatus::kInvalidContent);

  // Offset reads stop at the end.
  OOOS_CHECK(filesystem.Read(file, 7, 2, output, sizeof(output), &size) ==
             FileStatus::kOk && size == 2 && output[0] == 'o' &&
             output[1] == 's');
  OOOS_CHECK(filesystem.Read(file, 7, 4, output, sizeof(output), &size) ==
             FileStatus::kOk && size == 0);

  // A write past the end zero-fills the gap and grows the file.
  const uint8_t tail[] = {'x'};
  OOOS_CHECK(filesystem.Write(file, 7, 6, tail, sizeof(tail)) ==
             FileStatus::kOk);
  OOOS_CHECK(filesystem.Size(file, &size) == FileStatus::kOk && size == 7);
  uint8_t full[7]{};
  OOOS_CHECK(filesystem.Read(file, 7, 0, full, sizeof(full), &size) ==
             FileStatus::kOk && size == 7);
  OOOS_CHECK(full[3] == 's' && full[4] == 0 && full[5] == 0 &&
             full[6] == 'x');
  OOOS_CHECK(filesystem.Write(file, 7, kMaximumFileContent, tail, 1) ==
             FileStatus::kInvalidContent);
  OOOS_CHECK(filesystem.Write(file, 7, 0, nullptr, 1) ==
             FileStatus::kInvalidContent);

  // A zero-length write at offset zero truncates the file.
  OOOS_CHECK(filesystem.Write(file, 7, 0, tail, 0) == FileStatus::kOk);
  OOOS_CHECK(filesystem.Size(file, &size) == FileStatus::kOk && size == 0);
  OOOS_CHECK(filesystem.Size(file, nullptr) == FileStatus::kInvalidContent);
  OOOS_CHECK(filesystem.Size(999, &size) == FileStatus::kNotFound);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"filesystem.create_lookup_and_limits", CreateLookupAndLimits},
      {"filesystem.read_write_and_ownership", ReadWriteAndOwnership},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
