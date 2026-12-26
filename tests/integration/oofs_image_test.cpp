#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>

#include "ooos/oofs_volume.h"

namespace {

constexpr uint32_t kBlockBytes = ooos::module::kOofsV1FilesystemBlockBytes;
constexpr uint32_t kFileCount = 26;
constexpr uint32_t kFileBytes =
    static_cast<uint32_t>(ooos::module::kOofsV1MaximumMutableFileBytes);

struct FileDevice {
  std::fstream image;
};

bool ValidRange(uint64_t first_block, uint32_t block_count,
                uint32_t capacity, uint64_t* offset, uint32_t* byte_count) {
  if (block_count == 0 || offset == nullptr || byte_count == nullptr ||
      block_count > capacity / kBlockBytes ||
      first_block > std::numeric_limits<uint64_t>::max() / kBlockBytes) {
    return false;
  }
  const uint64_t bytes = static_cast<uint64_t>(block_count) * kBlockBytes;
  const uint64_t first_byte = first_block * kBlockBytes;
  if (bytes > std::numeric_limits<uint32_t>::max() ||
      first_byte >
          static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) ||
      bytes > static_cast<uint64_t>(
                  std::numeric_limits<std::streamoff>::max()) - first_byte) {
    return false;
  }
  *offset = first_byte;
  *byte_count = static_cast<uint32_t>(bytes);
  return true;
}

bool ReadBlocks(void* context, uint64_t first_block, uint32_t block_count,
                uint8_t* output, uint32_t capacity) {
  auto* device = static_cast<FileDevice*>(context);
  uint64_t offset = 0;
  uint32_t byte_count = 0;
  if (device == nullptr || output == nullptr ||
      !ValidRange(first_block, block_count, capacity, &offset, &byte_count)) {
    return false;
  }
  device->image.clear();
  device->image.seekg(static_cast<std::streamoff>(offset));
  device->image.read(reinterpret_cast<char*>(output), byte_count);
  return device->image.gcount() == byte_count;
}

bool WriteBlocks(void* context, uint64_t first_block, uint32_t block_count,
                 const uint8_t* input, uint32_t input_length) {
  auto* device = static_cast<FileDevice*>(context);
  uint64_t offset = 0;
  uint32_t byte_count = 0;
  if (device == nullptr || input == nullptr ||
      !ValidRange(first_block, block_count, input_length, &offset,
                  &byte_count)) {
    return false;
  }
  device->image.clear();
  device->image.seekp(static_cast<std::streamoff>(offset));
  device->image.write(reinterpret_cast<const char*>(input), byte_count);
  return device->image.good();
}

bool Flush(void* context) {
  auto* device = static_cast<FileDevice*>(context);
  if (device == nullptr) return false;
  device->image.flush();
  return device->image.good();
}

bool Check(bool condition, const char* message) {
  if (condition) return true;
  std::cerr << "oofs image integration: " << message << '\n';
  return false;
}

void MakeName(uint32_t index, uint8_t* name) {
  name[0] = 'f';
  name[1] = 'i';
  name[2] = 'l';
  name[3] = 'e';
  name[4] = static_cast<uint8_t>('0' + (index / 100) % 10);
  name[5] = static_cast<uint8_t>('0' + (index / 10) % 10);
  name[6] = static_cast<uint8_t>('0' + index % 10);
}

uint8_t PayloadByte(uint32_t file_index, uint32_t byte_index) {
  return static_cast<uint8_t>((file_index * 13u + byte_index * 37u + 11u) &
                              0xFFu);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oofs_image_test <write|verify> <formatted-image>\n";
    return 2;
  }
  FileDevice device{};
  device.image.open(argv[2], std::ios::binary | std::ios::in | std::ios::out);
  if (!Check(device.image.is_open(), "could not open formatted image"))
    return 1;

  ooos::module::OofsMutationWorkspace workspace{};
  ooos::module::OofsVolume volume;
  volume.SetMutationWorkspace(&workspace);
  if (!Check(volume.Mount(ReadBlocks, WriteBlocks, Flush, &device, 0, 128,
                          kBlockBytes, 0, 128) ==
                 ooos::module::OofsVolumeStatus::kOk,
             "mount failed")) {
    return 1;
  }

  if (std::string(argv[1]) == "write") {
    uint8_t payload[kFileBytes]{};
    uint64_t first_file_id = 0;
    for (uint32_t file_index = 0; file_index < kFileCount; ++file_index) {
      uint8_t name[7]{};
      MakeName(file_index, name);
      uint64_t object_id = 0;
      uint64_t revision = 0;
      if (!Check(volume.CreateFile(1, name, sizeof(name), &object_id,
                                   &revision) ==
                     ooos::module::OofsVolumeStatus::kOk,
                 "file creation failed")) {
        return 1;
      }
      if (file_index == 0) first_file_id = object_id;
      for (uint32_t byte = 0; byte < kFileBytes; ++byte)
        payload[byte] = PayloadByte(file_index, byte);
      uint64_t new_revision = 0;
      uint64_t size = 0;
      if (!Check(volume.WriteRange(object_id, 0, payload, kFileBytes, revision,
                                   &new_revision, &size) ==
                     ooos::module::OofsVolumeStatus::kOk,
                 "file write failed") ||
          !Check(size == kFileBytes, "write returned wrong size")) {
        return 1;
      }
    }
    uint64_t revision = 0;
    uint64_t size = 0;
    for (uint32_t index = 0; index < kFileBytes; ++index)
      payload[index] = static_cast<uint8_t>(~PayloadByte(0, index));
    const auto full_status = volume.WriteRange(
        first_file_id, 0, payload, kFileBytes, 2, &revision, &size);
    if (!Check(full_status == ooos::module::OofsVolumeStatus::kNoSpace,
               "full-volume rewrite did not fail with no-space")) {
      return 1;
    }
    std::cout << "PASS oofs.formatted_image_write\n";
    return 0;
  }

  if (std::string(argv[1]) == "verify") {
    uint8_t actual[kFileBytes]{};
    for (uint32_t file_index = 0; file_index < kFileCount; ++file_index) {
      uint8_t name[7]{};
      MakeName(file_index, name);
      ooos::module::OofsReadOnlyEntry entry{};
      if (!Check(volume.Lookup(1, name, sizeof(name), &entry) ==
                     ooos::module::OofsVolumeStatus::kOk,
                 "file lookup after process restart failed") ||
          !Check(entry.kind == 2 && entry.logical_size == kFileBytes,
                 "reopened file metadata differs")) {
        return 1;
      }
      uint32_t bytes_read = 0;
      if (!Check(volume.ReadRange(entry.object_id, 0, actual, sizeof(actual),
                                  &bytes_read) ==
                     ooos::module::OofsVolumeStatus::kOk,
                 "read after process restart failed") ||
          !Check(bytes_read == kFileBytes,
                 "reopened file size differs")) {
        return 1;
      }
      for (uint32_t index = 0; index < bytes_read; ++index) {
        if (!Check(actual[index] == PayloadByte(file_index, index),
                   "contents changed across process restart or no-space")) {
          return 1;
        }
      }
    }
    std::cout << "PASS oofs.formatted_image_process_restart\n";
    return 0;
  }
  std::cerr << "oofs image integration: unknown mode\n";
  return 2;
}
