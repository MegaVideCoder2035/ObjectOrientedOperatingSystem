#include <cstdint>

#include "ooos/oofs_readonly.h"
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
  ooos::wire::Write64(root + 88, 11);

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
  ooos::wire::Write32(extent + kOofsV1ExtentKeyBytes + 12, 11);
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
             entry.logical_size == 11);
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

}  // namespace

int main() {
  const TestCase tests[] = {
      {"oofs.read_file_from_formatted_image", ReadFileFromFormattedImage},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
