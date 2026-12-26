#include <cstdint>

#include "ooos/oofs_readonly.h"
#include "ooos/oofs_volume.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

using namespace ooos::module;

constexpr uint32_t kBlockBytes = kOofsV1FilesystemBlockBytes;
constexpr uint64_t kBlockCount = 32;
uint8_t g_image[kBlockCount][kBlockBytes]{};

bool ReadImage(void*, uint64_t first_block, uint32_t block_count,
               uint8_t* output, uint32_t capacity) {
  if (output == nullptr || block_count == 0 || first_block > kBlockCount ||
      block_count > kBlockCount - first_block ||
      block_count > capacity / kBlockBytes) {
    return false;
  }
  for (uint32_t block = 0; block < block_count; ++block) {
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) {
      output[block * kBlockBytes + byte] = g_image[first_block + block][byte];
    }
  }
  return true;
}

bool WriteImage(void*, uint64_t first_block, uint32_t block_count,
                const uint8_t* input, uint32_t input_length) {
  if (input == nullptr || block_count == 0 || first_block > kBlockCount ||
      block_count > kBlockCount - first_block ||
      block_count > input_length / kBlockBytes) {
    return false;
  }
  for (uint32_t block = 0; block < block_count; ++block) {
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte) {
      g_image[first_block + block][byte] = input[block * kBlockBytes + byte];
    }
  }
  return true;
}

bool FlushImage(void*) { return true; }

void BuildPageHeader(uint8_t* block, OofsV1TreeKind kind, uint16_t count,
                     uint16_t key_bytes, uint16_t value_bytes) {
  block[0] = 'O'; block[1] = 'O'; block[2] = 'B'; block[3] = 'T';
  ooos::wire::Write16(block + 4, 1);
  block[6] = static_cast<uint8_t>(kind);
  block[7] = 0;
  ooos::wire::Write16(block + 8, count);
  ooos::wire::Write16(block + 10, key_bytes);
  ooos::wire::Write16(block + 12, value_bytes);
  ooos::wire::Write64(block + 16, 1);
}

void BuildImage() {
  for (uint64_t block = 0; block < kBlockCount; ++block)
    for (uint32_t byte = 0; byte < kBlockBytes; ++byte)
      g_image[block][byte] = 0;
  uint8_t* superblock = g_image[0];
  const uint8_t magic[8] = {'O', 'O', 'F', 'S', 'v', '1', 0, 0};
  for (uint32_t i = 0; i < sizeof(magic); ++i) superblock[i] = magic[i];
  ooos::wire::Write32(superblock + 8, 1);
  ooos::wire::Write32(superblock + 12, kBlockBytes);
  ooos::wire::Write64(superblock + 16, kBlockCount);
  superblock[24] = 0x42;
  ooos::wire::Write64(superblock + 40, 1);
  ooos::wire::Write64(superblock + 56, kOofsV1RootCatalogBlock);
  ooos::wire::Write64(superblock + 64, 1);
  for (uint32_t i = 0; i < kBlockBytes; ++i) g_image[1][i] = superblock[i];

  uint8_t* catalog = g_image[kOofsV1RootCatalogBlock];
  catalog[0] = 'O'; catalog[1] = 'O'; catalog[2] = 'R'; catalog[3] = 'C';
  ooos::wire::Write16(catalog + 4, 1);
  ooos::wire::Write16(catalog + 6, kOofsV1RootCatalogHeaderBytes);
  ooos::wire::Write64(catalog + 8, 1);
  ooos::wire::Write64(catalog + 16, 19);
  ooos::wire::Write64(catalog + 24, 20);
  ooos::wire::Write64(catalog + 32, 21);
  ooos::wire::Write64(catalog + 48, 22);

  uint8_t* objects = g_image[19];
  BuildPageHeader(objects, OofsV1TreeKind::kObject, 2, 8,
                  kOofsV1ObjectValueBytes);
  uint8_t* root = objects + kOofsV1BtreePageHeaderBytes;
  ooos::wire::Write64(root, 1);
  root[8] = 1;
  ooos::wire::Write64(root + 16, 1);
  ooos::wire::Write64(root + 56, 2);
  root[64] = 2;
  ooos::wire::Write64(root + 72, 1);
  ooos::wire::Write64(root + 80, 1);
  ooos::wire::Write64(root + 88, 10);

  uint8_t* directory = g_image[20];
  BuildPageHeader(directory, OofsV1TreeKind::kDirectory, 1,
                  kOofsV1DirectoryKeyBytes, kOofsV1DirectoryValueBytes);
  uint8_t* directory_entry = directory + kOofsV1BtreePageHeaderBytes;
  ooos::wire::Write64(directory_entry, 1);
  directory_entry[8] = 4;
  directory_entry[9] = 'n'; directory_entry[10] = 'o';
  directory_entry[11] = 't'; directory_entry[12] = 'e';
  ooos::wire::Write64(directory_entry + kOofsV1DirectoryKeyBytes, 2);

  uint8_t* extents = g_image[21];
  BuildPageHeader(extents, OofsV1TreeKind::kExtent, 1,
                  kOofsV1ExtentKeyBytes, kOofsV1ExtentValueBytes);
  uint8_t* extent = extents + kOofsV1BtreePageHeaderBytes;
  ooos::wire::Write64(extent, 2);
  ooos::wire::Write64(extent + 8, 0);
  ooos::wire::Write64(extent + kOofsV1ExtentKeyBytes, 24);
  ooos::wire::Write32(extent + kOofsV1ExtentKeyBytes + 8, 1);
  ooos::wire::Write32(extent + kOofsV1ExtentKeyBytes + 12, 10);
  const uint8_t contents[] = "hello OOOS";
  for (uint32_t i = 0; i < sizeof(contents) - 1; ++i)
    g_image[24][i] = contents[i];

  uint8_t* bitmap_index = g_image[22];
  BuildPageHeader(bitmap_index, OofsV1TreeKind::kBitmap, 1,
                  kOofsV1BitmapKeyBytes, kOofsV1BitmapValueBytes);
  ooos::wire::Write64(bitmap_index + kOofsV1BtreePageHeaderBytes, 0);
  ooos::wire::Write64(bitmap_index + kOofsV1BtreePageHeaderBytes + 8, 23);
  uint8_t* bitmap = g_image[23];
  bitmap[0] = 'O'; bitmap[1] = 'O'; bitmap[2] = 'B'; bitmap[3] = 'M';
  ooos::wire::Write16(bitmap + 4, 1);
  ooos::wire::Write16(bitmap + 6, kOofsV1BitmapHeaderBytes);
  ooos::wire::Write64(bitmap + 8, 0);
  for (uint32_t block = 0; block <= 24; ++block)
    bitmap[kOofsV1BitmapHeaderBytes + block / 8] |=
        static_cast<uint8_t>(1u << (block % 8));
}

int ReadFileFromFormattedImage() {
  BuildImage();
  OofsReadOnlyVolume volume;
  OOOS_CHECK(volume.Mount(ReadImage, nullptr, 0, kBlockCount, kBlockBytes, 0,
                          kBlockCount) == OofsReadOnlyStatus::kOk);
  const uint8_t name[] = {'n', 'o', 't', 'e'};
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(volume.Lookup(1, name, sizeof(name), &entry) ==
             OofsReadOnlyStatus::kOk);
  OOOS_CHECK(entry.object_id == 2 && entry.kind == 2 &&
             entry.logical_size == 10);
  uint8_t data[5]{};
  uint32_t bytes_read = 0;
  const OofsReadOnlyStatus read_status =
      volume.ReadRange(2, 1, data, sizeof(data), &bytes_read);
  OOOS_CHECK(read_status == OofsReadOnlyStatus::kOk);
  const uint8_t expected[] = {'e', 'l', 'l', 'o', ' '};
  OOOS_CHECK(bytes_read == sizeof(expected));
  for (uint32_t i = 0; i < sizeof(expected); ++i)
    OOOS_CHECK(data[i] == expected[i]);
  OofsReadOnlyEntry entries[1]{};
  uint16_t count = 0;
  uint64_t cursor = 0;
  OOOS_CHECK(volume.Enumerate(1, 0, 1, entries, 1, &count, &cursor) ==
             OofsReadOnlyStatus::kOk);
  OOOS_CHECK(count == 1 && cursor == 1 && entries[0].object_id == 2);
  OOOS_CHECK(volume.Enumerate(1, cursor, 1, entries, 1, &count, &cursor) ==
             OofsReadOnlyStatus::kEnd);
  return 0;
}

int CreateDirectoryAndFileSurviveRemount() {
  BuildImage();
  OofsVolume volume;
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t directory_name[] = {'m', 'a', 'p', 's'};
  uint64_t directory_id = 0;
  uint64_t directory_revision = 0;
  OOOS_CHECK(volume.CreateDirectory(1, directory_name, sizeof(directory_name),
                                    &directory_id, &directory_revision) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(directory_id == 3 && directory_revision == 1);
  OofsVolume restarted;
  OOOS_CHECK(restarted.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                             kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OofsReadOnlyEntry entry{};
  OOOS_CHECK(restarted.Lookup(1, directory_name, sizeof(directory_name),
                              &entry) == OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == directory_id && entry.kind == 1);
  const uint8_t file_name[] = {'t', 'i', 'l', 'e'};
  uint64_t file_id = 0;
  uint64_t file_revision = 0;
  OOOS_CHECK(restarted.CreateFile(directory_id, file_name, sizeof(file_name),
                                  &file_id, &file_revision) ==
             OofsVolumeStatus::kOk);
  OofsVolume second_restart;
  OOOS_CHECK(second_restart.Mount(ReadImage, WriteImage, FlushImage, nullptr,
                                  0, kBlockCount, kBlockBytes, 0,
                                  kBlockCount) == OofsVolumeStatus::kOk);
  OOOS_CHECK(second_restart.Lookup(directory_id, file_name, sizeof(file_name),
                                   &entry) == OofsVolumeStatus::kOk);
  OOOS_CHECK(entry.object_id == file_id && entry.kind == 2);
  return 0;
}

int WriteResizeAndReopenFile() {
  BuildImage();
  OofsVolume volume;
  OOOS_CHECK(volume.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                          kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  const uint8_t replacement[] = {'i'};
  uint64_t revision = 0;
  uint64_t logical_size = 0;
  OOOS_CHECK(volume.WriteRange(2, 1, replacement, sizeof(replacement), 1,
                               &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(revision == 2);
  OofsVolume reopened;
  OOOS_CHECK(reopened.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                            kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  uint8_t contents[16]{};
  uint32_t bytes_read = 0;
  OOOS_CHECK(reopened.ReadRange(2, 0, contents, sizeof(contents),
                                &bytes_read) == OofsVolumeStatus::kOk);
  const uint8_t updated[] = "hillo OOOS";
  OOOS_CHECK(bytes_read == sizeof(updated) - 1);
  for (uint32_t index = 0; index < bytes_read; ++index)
    OOOS_CHECK(contents[index] == updated[index]);

  OOOS_CHECK(reopened.Resize(2, 3, revision, &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OofsVolume resized;
  OOOS_CHECK(resized.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                           kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(resized.ReadRange(2, 0, contents, sizeof(contents), &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 3 && contents[0] == 'h' && contents[1] == 'i' &&
             contents[2] == 'l');
  OOOS_CHECK(resized.Resize(2, 0, revision, &revision, &logical_size) ==
             OofsVolumeStatus::kOk);
  OofsVolume empty;
  OOOS_CHECK(empty.Mount(ReadImage, WriteImage, FlushImage, nullptr, 0,
                         kBlockCount, kBlockBytes, 0, kBlockCount) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(empty.ReadRange(2, 0, contents, sizeof(contents), &bytes_read) ==
             OofsVolumeStatus::kOk);
  OOOS_CHECK(bytes_read == 0);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"oofs.read_file_from_formatted_image", ReadFileFromFormattedImage},
      {"oofs.create_records_survive_remount",
       CreateDirectoryAndFileSurviveRemount},
      {"oofs.write_resize_and_reopen_file", WriteResizeAndReopenFile},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
