// Host tool that builds an OOOS EROFS version 1 boot image.
// The format is documented in docs/protocols/erofs.md.
//
// Usage:
//   mkerois --output <image> [--file <image-path>=<host-path>]...

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kVersion = 1;
constexpr uint32_t kSuperblockSize = 64;
constexpr uint32_t kEntrySize = 80;
constexpr uint32_t kMaximumImageSize = 16U * 1024U * 1024U;
constexpr uint32_t kMaximumEntries = 128;
constexpr uint32_t kMaximumPath = 63;
constexpr uint32_t kMaximumFileSize = 4U * 1024U * 1024U;
constexpr uint32_t kFlagReadOnly = 1;
constexpr uint8_t kMagic[8] = {'O', 'O', 'O', 'E', 'R', 'O', 'F', 'S'};

struct InputFile {
  std::string image_path;
  std::vector<uint8_t> content;
};

void Write32(std::vector<uint8_t>& buffer, uint32_t offset, uint32_t value) {
  buffer[offset] = static_cast<uint8_t>(value & 0xFF);
  buffer[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
  buffer[offset + 2] = static_cast<uint8_t>((value >> 16) & 0xFF);
  buffer[offset + 3] = static_cast<uint8_t>((value >> 24) & 0xFF);
}

bool ValidPath(const std::string& path) {
  if (path.empty() || path.size() > kMaximumPath) return false;
  if (path.front() == '/' || path.back() == '/') return false;
  for (unsigned char character : path) {
    if (character == '\\' || character < 0x20 || character == 0x7F)
      return false;
  }
  size_t start = 0;
  while (start <= path.size()) {
    const size_t slash = path.find('/', start);
    const size_t end = slash == std::string::npos ? path.size() : slash;
    const size_t length = end - start;
    if (length == 0) return false;
    if (length == 1 && path[start] == '.') return false;
    if (length == 2 && path[start] == '.' && path[start + 1] == '.')
      return false;
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  return true;
}

bool ParseFileArgument(const std::string& argument, InputFile* file) {
  const size_t separator = argument.find('=');
  if (separator == std::string::npos || separator == 0 ||
      separator + 1 == argument.size()) {
    return false;
  }
  file->image_path = argument.substr(0, separator);
  const std::string host_path = argument.substr(separator + 1);
  if (!ValidPath(file->image_path)) {
    std::cerr << "mkerois: invalid image path: " << file->image_path << "\n";
    return false;
  }
  std::ifstream input(host_path, std::ios::binary);
  if (!input) {
    std::cerr << "mkerois: cannot read host file: " << host_path << "\n";
    return false;
  }
  input.seekg(0, std::ios::end);
  const std::streamoff size = input.tellg();
  if (size < 0 || static_cast<uint64_t>(size) > kMaximumFileSize) {
    std::cerr << "mkerois: host file is too large: " << host_path << "\n";
    return false;
  }
  input.seekg(0, std::ios::beg);
  file->content.resize(static_cast<size_t>(size));
  if (size > 0 && !input.read(reinterpret_cast<char*>(file->content.data()),
                              size)) {
    std::cerr << "mkerois: cannot read host file: " << host_path << "\n";
    return false;
  }
  return true;
}

uint32_t AlignUp(uint32_t value, uint32_t alignment) {
  return (value + alignment - 1) / alignment * alignment;
}

bool BuildImage(std::vector<InputFile>& files, std::vector<uint8_t>* output) {
  if (files.size() > kMaximumEntries) {
    std::cerr << "mkerois: too many entries\n";
    return false;
  }
  std::sort(files.begin(), files.end(),
            [](const InputFile& left, const InputFile& right) {
              return left.image_path < right.image_path;
            });
  for (size_t index = 1; index < files.size(); ++index) {
    if (files[index - 1].image_path == files[index].image_path) {
      std::cerr << "mkerois: duplicate image path: " << files[index].image_path
                << "\n";
      return false;
    }
  }

  const uint32_t entry_table_offset = kSuperblockSize;
  const uint32_t entry_table_bytes =
      static_cast<uint32_t>(files.size()) * kEntrySize;
  const uint32_t data_offset =
      AlignUp(entry_table_offset + entry_table_bytes, kSuperblockSize);
  uint64_t cursor = data_offset;
  for (const InputFile& file : files) {
    if (cursor + file.content.size() > kMaximumImageSize) {
      std::cerr << "mkerois: image is too large\n";
      return false;
    }
    cursor += file.content.size();
  }
  const uint32_t image_size = static_cast<uint32_t>(cursor);
  if (image_size > kMaximumImageSize) {
    std::cerr << "mkerois: image is too large\n";
    return false;
  }

  std::vector<uint8_t> image(image_size, 0);
  std::memcpy(image.data(), kMagic, sizeof(kMagic));
  Write32(image, 8, kVersion);
  Write32(image, 12, kSuperblockSize);
  Write32(image, 16, image_size);
  Write32(image, 20, static_cast<uint32_t>(files.size()));
  Write32(image, 24, entry_table_offset);
  Write32(image, 28, data_offset);
  Write32(image, 32, kFlagReadOnly);

  uint32_t data_cursor = data_offset;
  for (size_t index = 0; index < files.size(); ++index) {
    const InputFile& file = files[index];
    const uint32_t entry_offset =
        entry_table_offset + static_cast<uint32_t>(index) * kEntrySize;
    std::memcpy(image.data() + entry_offset, file.image_path.data(),
                file.image_path.size());
    Write32(image, entry_offset + 64, data_cursor);
    Write32(image, entry_offset + 68,
            static_cast<uint32_t>(file.content.size()));
    if (!file.content.empty()) {
      std::memcpy(image.data() + data_cursor, file.content.data(),
                  file.content.size());
    }
    data_cursor += static_cast<uint32_t>(file.content.size());
  }
  *output = std::move(image);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::string output_path;
  std::vector<InputFile> files;
  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--output") {
      if (++index >= argc) {
        std::cerr << "mkerois: --output requires a path\n";
        return 1;
      }
      output_path = argv[index];
    } else if (argument == "--file") {
      if (++index >= argc) {
        std::cerr << "mkerois: --file requires <image-path>=<host-path>\n";
        return 1;
      }
      InputFile file;
      if (!ParseFileArgument(argv[index], &file)) return 1;
      files.push_back(std::move(file));
    } else {
      std::cerr << "mkerois: unknown argument: " << argument << "\n";
      return 1;
    }
  }
  if (output_path.empty()) {
    std::cerr << "mkerois: missing --output\n";
    return 1;
  }
  std::vector<uint8_t> image;
  if (!BuildImage(files, &image)) return 1;
  std::ofstream output(output_path, std::ios::binary | std::ios::trunc);
  if (!output ||
      !output.write(reinterpret_cast<const char*>(image.data()),
                    static_cast<std::streamsize>(image.size()))) {
    std::cerr << "mkerois: cannot write image: " << output_path << "\n";
    return 1;
  }
  return 0;
}
