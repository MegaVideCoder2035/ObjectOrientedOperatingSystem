#include <cstdint>
#include <vector>

#include "ooos/erofs.h"
#include "test_harness.h"

namespace {

using ooos::ErofsFile;
using ooos::ErofsImage;
using ooos::ErofsStatus;
using ooos::kErofsEntrySize;
using ooos::kErofsMagic;
using ooos::kErofsMaximumEntries;
using ooos::kErofsMaximumFileSize;
using ooos::kErofsMaximumImageSize;
using ooos::kErofsSuperblockSize;
using ooos::kErofsVersion;

struct FileSpec {
  const char* path;
  const uint8_t* data;
  uint32_t size;
};

void Write16(std::vector<uint8_t>* image, uint32_t offset, uint32_t value) {
  (*image)[offset] = static_cast<uint8_t>(value);
  (*image)[offset + 1] = static_cast<uint8_t>(value >> 8);
  (*image)[offset + 2] = static_cast<uint8_t>(value >> 16);
  (*image)[offset + 3] = static_cast<uint8_t>(value >> 24);
}

void WritePath(std::vector<uint8_t>* image, uint32_t offset, const char* path) {
  for (uint32_t index = 0;; ++index) {
    (*image)[offset + index] = static_cast<uint8_t>(path[index]);
    if (path[index] == '\0') break;
  }
}

std::vector<uint8_t> BuildImage(const FileSpec* files, uint32_t count) {
  const uint32_t table_offset = kErofsSuperblockSize;
  const uint32_t data_offset = table_offset + count * kErofsEntrySize;
  uint32_t data_end = data_offset;
  for (uint32_t index = 0; index < count; ++index)
    data_end += files[index].size;
  std::vector<uint8_t> image(data_end, 0);
  for (uint32_t index = 0; index < 8; ++index)
    image[index] = kErofsMagic[index];
  Write16(&image, 8, kErofsVersion);
  Write16(&image, 12, kErofsSuperblockSize);
  Write16(&image, 16, data_end);
  Write16(&image, 20, count);
  Write16(&image, 24, table_offset);
  Write16(&image, 28, data_offset);
  Write16(&image, 32, 1);
  uint32_t file_offset = data_offset;
  for (uint32_t index = 0; index < count; ++index) {
    const uint32_t entry = table_offset + index * kErofsEntrySize;
    WritePath(&image, entry, files[index].path);
    Write16(&image, entry + 64, file_offset);
    Write16(&image, entry + 68, files[index].size);
    for (uint32_t byte = 0; byte < files[index].size; ++byte)
      image[file_offset + byte] = files[index].data[byte];
    file_offset += files[index].size;
  }
  return image;
}

const uint8_t kAlpha[] = {'a', 'b', 'c', 'd', 'e'};
const uint8_t kBeta[] = {0x00, 0x11, 0x22};

std::vector<uint8_t> ValidImage() {
  const FileSpec files[] = {
      {"boot/module.elf", kAlpha, sizeof(kAlpha)},
      {"data.txt", kBeta, sizeof(kBeta)},
  };
  return BuildImage(files, 2);
}

int ValidLookupAndRead() {
  const std::vector<uint8_t> image = ValidImage();
  ErofsImage reader;
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) == ErofsStatus::kOk);
  OOOS_CHECK(reader.FileCount() == 2);

  ErofsFile file{};
  OOOS_CHECK(reader.Lookup("boot/module.elf", &file) == ErofsStatus::kOk);
  OOOS_CHECK(file.size == sizeof(kAlpha));

  uint8_t buffer[8]{};
  uint32_t length = 0;
  OOOS_CHECK(reader.Read(file, 0, buffer, sizeof(buffer), &length) ==
             ErofsStatus::kOk);
  OOOS_CHECK(length == sizeof(kAlpha));
  for (uint32_t index = 0; index < length; ++index)
    OOOS_CHECK(buffer[index] == kAlpha[index]);

  // Chunked reads return the available window and stop at the end.
  OOOS_CHECK(reader.Read(file, 2, buffer, 2, &length) == ErofsStatus::kOk);
  OOOS_CHECK(length == 2 && buffer[0] == 'c' && buffer[1] == 'd');
  OOOS_CHECK(reader.Read(file, 4, buffer, 3, &length) == ErofsStatus::kOk);
  OOOS_CHECK(length == 1 && buffer[0] == 'e');
  OOOS_CHECK(reader.Read(file, 5, buffer, 3, &length) == ErofsStatus::kOk);
  OOOS_CHECK(length == 0);
  OOOS_CHECK(reader.Read(file, 99, buffer, 3, &length) == ErofsStatus::kOk);
  OOOS_CHECK(length == 0);

  // A zero-capacity read with a null output is valid and returns zero bytes.
  length = 7;
  OOOS_CHECK(reader.Read(file, 0, nullptr, 0, &length) == ErofsStatus::kOk);
  OOOS_CHECK(length == 0);

  OOOS_CHECK(reader.Lookup("data.txt", &file) == ErofsStatus::kOk);
  OOOS_CHECK(reader.Lookup("missing", &file) == ErofsStatus::kNotFound);
  OOOS_CHECK(reader.Lookup("boot", &file) == ErofsStatus::kNotFound);

  // Enumeration returns each entry path and file location.
  char path[ooos::kErofsMaximumPath + 1]{};
  uint32_t path_length = 0;
  OOOS_CHECK(reader.EntryAt(0, &file, path, sizeof(path), &path_length) ==
             ErofsStatus::kOk);
  OOOS_CHECK(path_length == 15 && file.size == sizeof(kAlpha));
  OOOS_CHECK(reader.EntryAt(1, &file, path, sizeof(path), &path_length) ==
             ErofsStatus::kOk);
  OOOS_CHECK(path_length == 8 && path[0] == 'd' && file.size == sizeof(kBeta));
  OOOS_CHECK(reader.EntryAt(2, &file, path, sizeof(path), &path_length) ==
             ErofsStatus::kNotFound);
  OOOS_CHECK(reader.EntryAt(0, nullptr, path, sizeof(path), &path_length) ==
             ErofsStatus::kInvalidArgument);
  OOOS_CHECK(reader.EntryAt(0, &file, nullptr, sizeof(path), &path_length) ==
             ErofsStatus::kInvalidArgument);
  OOOS_CHECK(reader.EntryAt(0, &file, path, sizeof(path), nullptr) ==
             ErofsStatus::kInvalidArgument);
  OOOS_CHECK(reader.EntryAt(0, &file, path, 4, &path_length) ==
             ErofsStatus::kInvalidArgument);
  return 0;
}

int EmptyImage() {
  std::vector<uint8_t> image = BuildImage(nullptr, 0);
  ErofsImage reader;
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) == ErofsStatus::kOk);
  OOOS_CHECK(reader.FileCount() == 0);
  ErofsFile file{};
  OOOS_CHECK(reader.Lookup("anything", &file) == ErofsStatus::kNotFound);
  return 0;
}

int InvalidPathLookup() {
  std::vector<uint8_t> image = ValidImage();
  ErofsImage reader;
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) == ErofsStatus::kOk);
  ErofsFile file{};
  OOOS_CHECK(reader.Lookup(nullptr, &file) == ErofsStatus::kInvalidArgument);
  OOOS_CHECK(reader.Lookup("data.txt", nullptr) ==
             ErofsStatus::kInvalidArgument);
  const char* invalid_paths[] = {
      "", "/data.txt", "data.txt/", "boot//module.elf", "./data.txt",
      "boot/./module.elf", "boot/../data.txt", "data\\x", "data\x01",
      "data\x7f",
  };
  for (const char* path : invalid_paths)
    OOOS_CHECK(reader.Lookup(path, &file) == ErofsStatus::kInvalidPath);
  char too_long[ooos::kErofsMaximumPath + 2]{};
  for (uint32_t index = 0; index <= ooos::kErofsMaximumPath; ++index)
    too_long[index] = 'a';
  OOOS_CHECK(reader.Lookup(too_long, &file) == ErofsStatus::kInvalidPath);
  return 0;
}

int UninitializedAndInvalidReads() {
  ErofsImage reader;
  OOOS_CHECK(!reader.IsInitialized());
  ErofsFile file{};
  OOOS_CHECK(reader.Lookup("data.txt", &file) ==
             ErofsStatus::kInvalidArgument);
  std::vector<uint8_t> image = ValidImage();
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) == ErofsStatus::kOk);
  OOOS_CHECK(reader.IsInitialized());
  OOOS_CHECK(reader.Lookup("data.txt", &file) == ErofsStatus::kOk);
  uint8_t buffer[8]{};
  uint32_t length = 0;
  OOOS_CHECK(reader.Read(file, 0, buffer, sizeof(buffer), nullptr) ==
             ErofsStatus::kInvalidArgument);
  OOOS_CHECK(reader.Read(file, 0, nullptr, 1, &length) ==
             ErofsStatus::kInvalidArgument);
  ErofsFile bad = file;
  bad.offset = 0;
  OOOS_CHECK(reader.Read(bad, 0, buffer, sizeof(buffer), &length) ==
             ErofsStatus::kInvalidArgument);
  bad = file;
  bad.size = kErofsMaximumFileSize + 1;
  OOOS_CHECK(reader.Read(bad, 0, buffer, sizeof(buffer), &length) ==
             ErofsStatus::kInvalidArgument);
  bad = file;
  bad.offset = static_cast<uint32_t>(image.size());
  OOOS_CHECK(reader.Read(bad, 0, buffer, sizeof(buffer), &length) ==
             ErofsStatus::kInvalidArgument);
  return 0;
}

int InvalidSuperblocks() {
  const std::vector<uint8_t> valid = ValidImage();
  ErofsImage reader;

  OOOS_CHECK(reader.Initialize(nullptr, valid.size()) ==
             ErofsStatus::kInvalidImage);
  OOOS_CHECK(reader.Initialize(valid.data(), kErofsSuperblockSize - 1) ==
             ErofsStatus::kInvalidImage);

  std::vector<uint8_t> image = valid;
  image[0] = 'X';
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 8, kErofsVersion + 1);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kUnsupportedVersion);

  image = valid;
  Write16(&image, 12, kErofsSuperblockSize + 4);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 16, static_cast<uint32_t>(image.size() + 1));
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 20, kErofsMaximumEntries + 1);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 24, 0);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 24, static_cast<uint32_t>(image.size()) - kErofsEntrySize);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 28, kErofsSuperblockSize);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 32, 0);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 32, 3);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  image = valid;
  Write16(&image, 36, 1);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);
  return 0;
}

int InvalidEntries() {
  const std::vector<uint8_t> valid = ValidImage();
  ErofsImage reader;

  // Bad entry path.
  const char* bad_paths[] = {
      "", "/boot", "boot/", "boot//module", ".", "..", "boot/..", "a\\b",
      "a\x01",
  };
  for (const char* bad_path : bad_paths) {
    std::vector<uint8_t> image = valid;
    for (uint32_t index = 0; index < 64; ++index)
      image[kErofsSuperblockSize + index] = 0;
    for (uint32_t index = 0;; ++index) {
      image[kErofsSuperblockSize + index] =
          static_cast<uint8_t>(bad_path[index]);
      if (bad_path[index] == '\0') break;
      if (index >= 63) break;
    }
    OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
               ErofsStatus::kInvalidImage);
  }

  // Missing null terminator.
  std::vector<uint8_t> image = valid;
  for (uint32_t index = 0; index < 64; ++index)
    image[kErofsSuperblockSize + index] = 'a';
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  // Duplicate path.
  image = valid;
  for (uint32_t index = 0; index < 64; ++index)
    image[kErofsSuperblockSize + kErofsEntrySize + index] =
        image[kErofsSuperblockSize + index];
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  // Non-zero entry reserved field.
  image = valid;
  Write16(&image, kErofsSuperblockSize + 72, 1);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  // File offset before the data region.
  image = valid;
  Write16(&image, kErofsSuperblockSize + 64,
          kErofsSuperblockSize + 2 * kErofsEntrySize - 1);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);

  // File offset or size past the image.
  image = valid;
  Write16(&image, kErofsSuperblockSize + 64,
          static_cast<uint32_t>(image.size()));
  Write16(&image, kErofsSuperblockSize + 68, 1);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);
  image = valid;
  Write16(&image, kErofsSuperblockSize + 68, kErofsMaximumFileSize + 1);
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);
  return 0;
}

int AcceptsZeroLengthFile() {
  const FileSpec files[] = {{"empty", nullptr, 0}};
  std::vector<uint8_t> image = BuildImage(files, 1);
  ErofsImage reader;
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) == ErofsStatus::kOk);
  ErofsFile file{};
  OOOS_CHECK(reader.Lookup("empty", &file) == ErofsStatus::kOk);
  OOOS_CHECK(file.size == 0);
  uint8_t buffer[1]{};
  uint32_t length = 5;
  OOOS_CHECK(reader.Read(file, 0, buffer, sizeof(buffer), &length) ==
             ErofsStatus::kOk);
  OOOS_CHECK(length == 0);
  return 0;
}

int RejectsOversizedImage() {
  // The size argument is checked before any byte is read.
  std::vector<uint8_t> image(kErofsMaximumImageSize + 1, 0);
  ErofsImage reader;
  OOOS_CHECK(reader.Initialize(image.data(), image.size()) ==
             ErofsStatus::kInvalidImage);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"erofs.valid_lookup_and_read", ValidLookupAndRead},
      {"erofs.empty_image", EmptyImage},
      {"erofs.invalid_path_lookup", InvalidPathLookup},
      {"erofs.uninitialized_and_invalid_reads", UninitializedAndInvalidReads},
      {"erofs.invalid_superblocks", InvalidSuperblocks},
      {"erofs.invalid_entries", InvalidEntries},
      {"erofs.accepts_zero_length_file", AcceptsZeroLengthFile},
      {"erofs.rejects_oversized_image", RejectsOversizedImage},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
