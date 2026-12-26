#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>

#include "ooos/oofs_disk_format.h"
#include "ooos/wire.h"

namespace {

constexpr uint32_t kBlockBytes = ooos::module::kOofsV1FilesystemBlockBytes;
using Block = std::array<uint8_t, kBlockBytes>;

void Write16(uint8_t* output, uint16_t value) {
  ooos::wire::Write16(output, value);
}

void Write32(uint8_t* output, uint32_t value) {
  ooos::wire::Write32(output, value);
}

void Write64(uint8_t* output, uint64_t value) {
  ooos::wire::Write64(output, value);
}

int HexDigit(char value) {
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'a' && value <= 'f') return value - 'a' + 10;
  if (value >= 'A' && value <= 'F') return value - 'A' + 10;
  return -1;
}

bool ParseUuid(const std::string& text, uint8_t* output) {
  if (text.size() != 32 || output == nullptr) return false;
  bool any_nonzero = false;
  for (uint32_t index = 0; index < 16; ++index) {
    const int high = HexDigit(text[index * 2]);
    const int low = HexDigit(text[index * 2 + 1]);
    if (high < 0 || low < 0) return false;
    output[index] = static_cast<uint8_t>((high << 4) | low);
    any_nonzero = any_nonzero || output[index] != 0;
  }
  return any_nonzero;
}

bool ParseBlockCount(const std::string& text, uint64_t* count) {
  if (text.empty() || count == nullptr) return false;
  uint64_t value = 0;
  for (char digit : text) {
    if (digit < '0' || digit > '9') return false;
    const uint32_t numeric = static_cast<uint32_t>(digit - '0');
    if (value > (std::numeric_limits<uint64_t>::max() - numeric) / 10)
      return false;
    value = value * 10 + numeric;
  }
  if (value <= ooos::module::kOofsV1FirstTreePageBlock ||
      value > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) /
                  kBlockBytes) {
    return false;
  }
  *count = value;
  return true;
}

bool WriteBlock(std::fstream& output, uint64_t index, const Block& block) {
  if (index > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) /
                  kBlockBytes) {
    return false;
  }
  output.seekp(static_cast<std::streamoff>(index * kBlockBytes));
  output.write(reinterpret_cast<const char*>(block.data()), block.size());
  return output.good();
}

bool ReadBlock(std::ifstream& input, uint64_t index, Block* block) {
  if (block == nullptr ||
      index > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) /
                  kBlockBytes) {
    return false;
  }
  input.seekg(static_cast<std::streamoff>(index * kBlockBytes));
  input.read(reinterpret_cast<char*>(block->data()), block->size());
  return input.gcount() == static_cast<std::streamsize>(block->size());
}

void BuildSuperblock(uint64_t block_count, const uint8_t* uuid, Block* block) {
  const uint8_t magic[8] = {'O', 'O', 'F', 'S', 'v', '1', 0, 0};
  for (uint32_t index = 0; index < sizeof(magic); ++index)
    (*block)[index] = magic[index];
  Write32(block->data() + 8, 1);
  Write32(block->data() + 12, kBlockBytes);
  Write64(block->data() + 16, block_count);
  for (uint32_t index = 0; index < 16; ++index)
    (*block)[24 + index] = uuid[index];
  Write64(block->data() + 40, 1);
  Write64(block->data() + 48, 0);
  Write64(block->data() + 56, ooos::module::kOofsV1RootCatalogBlock);
  Write64(block->data() + 64, 1);
}

void BuildRootCatalog(Block* block) {
  (*block)[0] = 'O';
  (*block)[1] = 'O';
  (*block)[2] = 'R';
  (*block)[3] = 'C';
  Write16(block->data() + 4, 1);
  Write16(block->data() + 6,
          ooos::module::kOofsV1RootCatalogHeaderBytes);
  Write64(block->data() + 8, 1);
  Write64(block->data() + 16, 19);
  Write64(block->data() + 24, 20);
}

void BuildObjectRootPage(Block* block) {
  (*block)[0] = 'O';
  (*block)[1] = 'O';
  (*block)[2] = 'B';
  (*block)[3] = 'T';
  Write16(block->data() + 4, 1);
  (*block)[6] = static_cast<uint8_t>(ooos::module::OofsV1TreeKind::kObject);
  (*block)[7] = 0;
  Write16(block->data() + 8, 1);
  Write16(block->data() + 10, 8);
  Write16(block->data() + 12, ooos::module::kOofsV1ObjectValueBytes);
  Write64(block->data() + 16, 1);
  Write64(block->data() + 24, 0);
  Write64(block->data() + 32, 0);
  Write64(block->data() + 40, 1);
  (*block)[48] = 1;
  Write64(block->data() + 56, 1);
}

void BuildEmptyDirectoryPage(Block* block) {
  (*block)[0] = 'O';
  (*block)[1] = 'O';
  (*block)[2] = 'B';
  (*block)[3] = 'T';
  Write16(block->data() + 4, 1);
  (*block)[6] =
      static_cast<uint8_t>(ooos::module::OofsV1TreeKind::kDirectory);
  (*block)[7] = 0;
  Write16(block->data() + 8, 0);
  Write16(block->data() + 10, ooos::module::kOofsV1DirectoryKeyBytes);
  Write16(block->data() + 12,
          ooos::module::kOofsV1DirectoryValueBytes);
  Write64(block->data() + 16, 1);
}

bool Format(const std::string& path, uint64_t block_count,
            const uint8_t* uuid) {
  {
    std::ofstream create(path, std::ios::binary | std::ios::trunc);
    if (!create) {
      std::cerr << "oofs: cannot create " << path << '\n';
      return false;
    }
  }
  std::fstream output(path, std::ios::binary | std::ios::in | std::ios::out);
  if (!output) {
    std::cerr << "oofs: cannot open " << path << " for writing\n";
    return false;
  }
  output.seekp(static_cast<std::streamoff>(block_count * kBlockBytes - 1));
  output.put('\0');
  if (!output.good()) {
    std::cerr << "oofs: cannot size volume image\n";
    return false;
  }

  Block superblock{};
  BuildSuperblock(block_count, uuid, &superblock);
  Block catalog{};
  BuildRootCatalog(&catalog);
  Block object_root{};
  BuildObjectRootPage(&object_root);
  Block directory_root{};
  BuildEmptyDirectoryPage(&directory_root);
  if (!WriteBlock(output, 0, superblock) ||
      !WriteBlock(output, 1, superblock) ||
      !WriteBlock(output, ooos::module::kOofsV1RootCatalogBlock, catalog) ||
      !WriteBlock(output, 19, object_root) ||
      !WriteBlock(output, 20, directory_root)) {
    std::cerr << "oofs: failed while writing format metadata\n";
    return false;
  }
  output.flush();
  if (!output.good()) {
    std::cerr << "oofs: failed to flush formatted image\n";
    return false;
  }
  std::cout << "formatted " << block_count << " OOFS blocks ("
            << block_count * kBlockBytes << " bytes)\n";
  return true;
}

bool Check(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    std::cerr << "oofs: cannot read " << path << '\n';
    return false;
  }
  input.seekg(0, std::ios::end);
  const std::streamoff length = input.tellg();
  if (length < 0 || length % kBlockBytes != 0) {
    std::cerr << "oofs: image size is not a whole number of 4 KiB blocks\n";
    return false;
  }
  const uint64_t physical_block_count =
      static_cast<uint64_t>(length) / kBlockBytes;
  Block first{};
  Block second{};
  Block catalog_block{};
  Block header_block{};
  Block marker_block{};
  if (!ReadBlock(input, 0, &first) || !ReadBlock(input, 1, &second) ||
      !ReadBlock(input, 18, &catalog_block) ||
      !ReadBlock(input, 2, &header_block) ||
      !ReadBlock(input, 17, &marker_block)) {
    std::cerr << "oofs: truncated metadata blocks\n";
    return false;
  }
  ooos::module::OofsV1SuperblockView superblock{};
  if (ooos::module::ValidateOofsV1SuperblockPair(
          first.data(), second.data(), &superblock) !=
          ooos::module::OofsDiskStatus::kOk ||
      superblock.volume_block_count != physical_block_count) {
    std::cerr << "oofs: invalid superblock pair or volume size\n";
    return false;
  }
  ooos::module::OofsV1JournalView journal{};
  if (ooos::module::DecodeOofsV1Journal(
          header_block.data(), marker_block.data(), physical_block_count,
          &journal) != ooos::module::OofsDiskStatus::kOk ||
      journal.committed) {
    std::cerr << "oofs: invalid or committed journal is outside this checker\n";
    return false;
  }
  ooos::module::OofsV1RootCatalogView catalog{};
  if (ooos::module::DecodeOofsV1RootCatalog(
          catalog_block.data(), physical_block_count, &catalog) !=
          ooos::module::OofsDiskStatus::kOk ||
      catalog.object_root != 19 || catalog.directory_root != 20 ||
      catalog.extent_root != 0 || catalog.allocation_bitmap_root != 0) {
    std::cerr << "oofs: invalid or non-bootstrap root catalog\n";
    return false;
  }
  Block object_page_block{};
  Block directory_page_block{};
  if (!ReadBlock(input, catalog.object_root, &object_page_block) ||
      !ReadBlock(input, catalog.directory_root, &directory_page_block)) {
    std::cerr << "oofs: truncated root B+ tree page\n";
    return false;
  }
  ooos::module::OofsV1BtreePageView object_page{};
  ooos::module::OofsV1BtreePageView directory_page{};
  if (ooos::module::DecodeOofsV1BtreePage(
          object_page_block.data(), catalog.object_root, physical_block_count,
          catalog.generation, ooos::module::OofsV1TreeKind::kObject,
          &object_page) != ooos::module::OofsDiskStatus::kOk ||
      object_page.level != 0 || object_page.entry_count != 1 ||
      ooos::wire::Read64(object_page.entries) != 1 ||
      ooos::module::DecodeOofsV1BtreePage(
          directory_page_block.data(), catalog.directory_root,
          physical_block_count, catalog.generation,
          ooos::module::OofsV1TreeKind::kDirectory, &directory_page) !=
          ooos::module::OofsDiskStatus::kOk ||
      directory_page.level != 0 || directory_page.entry_count != 0) {
    std::cerr << "oofs: invalid bootstrap root trees\n";
    return false;
  }
  std::cout << "valid OOFS v1 empty-root image: " << physical_block_count
            << " blocks\n";
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 5 && std::string(argv[1]) == "format") {
    uint64_t block_count = 0;
    uint8_t uuid[16]{};
    if (!ParseBlockCount(argv[3], &block_count) ||
        !ParseUuid(argv[4], uuid)) {
      std::cerr << "usage: oofs format <image> <4KiB-block-count> <32-hex-uuid>\n";
      return 2;
    }
    return Format(argv[2], block_count, uuid) ? 0 : 1;
  }
  if (argc == 3 && std::string(argv[1]) == "check")
    return Check(argv[2]) ? 0 : 1;
  std::cerr << "usage:\n"
            << "  oofs format <image> <4KiB-block-count> <32-hex-uuid>\n"
            << "  oofs check <image>\n";
  return 2;
}
