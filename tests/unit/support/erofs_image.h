#ifndef OOOS_TESTS_EROFS_IMAGE_H_
#define OOOS_TESTS_EROFS_IMAGE_H_

#include <cstdint>
#include <string>
#include <vector>

#include "ooos/erofs.h"

namespace ooos_test {

struct ErofsTestFile {
  std::string path;
  std::vector<uint8_t> data;
};

inline void WriteU32(std::vector<uint8_t>* image, uint32_t offset,
                     uint32_t value) {
  (*image)[offset] = static_cast<uint8_t>(value);
  (*image)[offset + 1] = static_cast<uint8_t>(value >> 8);
  (*image)[offset + 2] = static_cast<uint8_t>(value >> 16);
  (*image)[offset + 3] = static_cast<uint8_t>(value >> 24);
}

inline std::vector<uint8_t> BuildErofsImage(
    const std::vector<ErofsTestFile>& files) {
  const uint32_t count = static_cast<uint32_t>(files.size());
  const uint32_t table_offset = ooos::kErofsSuperblockSize;
  const uint32_t data_offset = table_offset + count * ooos::kErofsEntrySize;
  uint32_t data_end = data_offset;
  for (const ErofsTestFile& file : files)
    data_end += static_cast<uint32_t>(file.data.size());
  const uint32_t image_size = (data_end + 63U) & ~63U;
  std::vector<uint8_t> image(image_size, 0);
  for (uint32_t index = 0; index < 8; ++index)
    image[index] = ooos::kErofsMagic[index];
  WriteU32(&image, 8, ooos::kErofsVersion);
  WriteU32(&image, 12, ooos::kErofsSuperblockSize);
  WriteU32(&image, 16, image_size);
  WriteU32(&image, 20, count);
  WriteU32(&image, 24, table_offset);
  WriteU32(&image, 28, data_offset);
  WriteU32(&image, 32, ooos::kErofsFlagReadOnly);
  uint32_t file_offset = data_offset;
  for (uint32_t index = 0; index < count; ++index) {
    const ErofsTestFile& file = files[index];
    const uint32_t entry = table_offset + index * ooos::kErofsEntrySize;
    for (uint32_t position = 0; position < file.path.size(); ++position)
      image[entry + position] = static_cast<uint8_t>(file.path[position]);
    image[entry + file.path.size()] = 0;
    WriteU32(&image, entry + 64, file_offset);
    WriteU32(&image, entry + 68, static_cast<uint32_t>(file.data.size()));
    for (uint32_t position = 0; position < file.data.size(); ++position)
      image[file_offset + position] = file.data[position];
    file_offset += static_cast<uint32_t>(file.data.size());
  }
  return image;
}

inline std::vector<uint8_t> Bytes(const char* text) {
  std::vector<uint8_t> bytes;
  while (text != nullptr && *text != '\0') {
    bytes.push_back(static_cast<uint8_t>(*text));
    ++text;
  }
  return bytes;
}

}  // namespace ooos_test

#endif  // OOOS_TESTS_EROFS_IMAGE_H_
