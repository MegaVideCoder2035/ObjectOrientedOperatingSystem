#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "ooos/oofs_volume.h"
#include "ooos/serialization.h"

namespace {

constexpr uint32_t kBlockBytes = ooos::module::kOofsV2FilesystemBlockBytes;
constexpr uint32_t kFileCount = 25;
constexpr uint32_t kFileBytes = 16 * 1024;
constexpr uint32_t kLargeFileBytes = 64 * 1024;
constexpr uint32_t kPersistentMetadataValueBytes = 96;
constexpr uint32_t kSecondGroupFileBlocks =
    static_cast<uint32_t>(ooos::module::kOofsV2BitmapGroupBlocks) - 22;
constexpr uint64_t kSecondGroupFileBytes =
    static_cast<uint64_t>(kSecondGroupFileBlocks) * kBlockBytes;

struct FileDevice {
  std::fstream image;
  uint32_t flush_count = 0;
  uint32_t fail_flush_at = 0;
};

void* AllocateMutationMemory(void*, uint64_t size) {
  return std::malloc(static_cast<size_t>(size));
}

void FreeMutationMemory(void*, void* memory, uint64_t) {
  std::free(memory);
}

void* AllocateValueMemory(void*, uint64_t size, uint64_t) {
  return std::malloc(static_cast<size_t>(size));
}

void FreeValueMemory(void*, void* memory, uint64_t, uint64_t) {
  std::free(memory);
}

bool MatchesPersistentMetadata(const ooos::Value& metadata) {
  constexpr uint8_t kFieldName[] = "demo.note";
  constexpr uint8_t kOwnerFieldName[] = "oo.owner";
  if (metadata.type != ooos::ValueType::kMap || metadata.entry_count != 2 ||
      metadata.entries == nullptr) {
    return false;
  }
  const ooos::Value* note = nullptr;
  const ooos::Value* owner = nullptr;
  for (uint32_t index = 0; index < metadata.entry_count; ++index) {
    const ooos::ValueMapEntry& entry = metadata.entries[index];
    if (entry.key == nullptr || entry.value == nullptr) return false;
    if (entry.key_length == sizeof(kFieldName) - 1) {
      bool matches_name = true;
      for (uint32_t key_index = 0; key_index < sizeof(kFieldName) - 1;
           ++key_index) {
        if (entry.key[key_index] != kFieldName[key_index]) matches_name = false;
      }
      if (matches_name) note = entry.value;
    } else if (entry.key_length == sizeof(kOwnerFieldName) - 1) {
      bool matches_name = true;
      for (uint32_t key_index = 0; key_index < sizeof(kOwnerFieldName) - 1;
           ++key_index) {
        if (entry.key[key_index] != kOwnerFieldName[key_index])
          matches_name = false;
      }
      if (matches_name) owner = entry.value;
    }
  }
  if (note == nullptr || owner == nullptr ||
      note->type != ooos::ValueType::kBytes ||
      note->length != kPersistentMetadataValueBytes || note->bytes == nullptr ||
      owner->type != ooos::ValueType::kBytes || owner->length != 8 ||
      owner->bytes == nullptr)
    return false;
  for (uint32_t index = 0; index < kPersistentMetadataValueBytes; ++index) {
    if (note->bytes[index] != static_cast<uint8_t>('A' + index % 26))
      return false;
  }
  return true;
}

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
  ++device->flush_count;
  return device->image.good() && device->flush_count != device->fail_flush_at;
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
  if ((argc != 3 && argc != 4) ||
      (argc == 4 && std::string(argv[1]) != "seed-console") ||
      (argc == 3 && std::string(argv[1]) == "seed-console")) {
    std::cerr << "usage: oofs_image_test <write|verify> <formatted-image>\n"
                 "       oofs_image_test seed-console <formatted-image> <elf>\n";
    return 2;
  }
  FileDevice device{};
  device.image.open(argv[2], std::ios::binary | std::ios::in | std::ios::out);
  if (!Check(device.image.is_open(), "could not open formatted image"))
    return 1;

  const std::string mode(argv[1]);
  const bool fault_image = mode.find("fault") != std::string::npos ||
                           mode.find("interrupt") != std::string::npos ||
                           mode.find("metadata-") == 0 ||
                           mode == "verify-old" || mode == "verify-new" ||
                           mode == "verify-remove-old" ||
                           mode == "verify-remove-new";
  const bool group_image = mode.find("group-") == 0;
  const bool multi_extent_image = mode.find("multi-") == 0;
  const uint64_t image_blocks =
      fault_image ? 32
                  : multi_extent_image ? 98304
                                       : group_image ? 65536 : 128;
  ooos::module::OofsMutationWorkspace workspace{};
  workspace.allocate = AllocateMutationMemory;
  workspace.free = FreeMutationMemory;
  ooos::module::OofsVolume volume;
  volume.SetMutationWorkspace(&workspace);
  const auto mount_status = volume.Mount(
      ReadBlocks, WriteBlocks, Flush, &device, 0, image_blocks, kBlockBytes,
      0, image_blocks);
  if (!Check(mount_status == ooos::module::OofsVolumeStatus::kOk,
             "mount failed")) {
    return 1;
  }

  if (mode == "seed-console") {
    std::ifstream executable(argv[3], std::ios::binary | std::ios::ate);
    if (!Check(executable.is_open(), "could not open console demo ELF"))
      return 1;
    const std::streamoff size = executable.tellg();
    if (!Check(size > 0 &&
                   static_cast<uint64_t>(size) <=
                       std::numeric_limits<uint32_t>::max(),
               "console demo ELF has invalid size")) {
      return 1;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    executable.seekg(0);
    executable.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!Check(executable.good(), "could not read console demo ELF"))
      return 1;
    constexpr uint8_t kName[] = {'c', 'o', 'n', 's', 'o', 'l', 'e', '.',
                                 'e', 'l', 'f'};
    uint64_t object_id = 0;
    uint64_t revision = 0;
    uint64_t new_revision = 0;
    uint64_t new_size = 0;
    if (!Check(volume.CreateFile(1, kName, sizeof(kName), &object_id,
                                 &revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "could not create console ELF record") ||
        !Check(volume.WriteRange(object_id, 0, bytes.data(),
                                 static_cast<uint32_t>(bytes.size()), revision,
                                 &new_revision, &new_size) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "could not persist console ELF") ||
        !Check(new_size == bytes.size(),
               "persisted console ELF size differs")) {
      return 1;
    }
    std::cout << "PASS oofs.console_elf_seeded bytes=" << new_size << '\n';
    return 0;
  }

  if (mode == "move-write") {
    constexpr uint8_t kSourceName[] = {'s', 'o', 'u', 'r', 'c', 'e'};
    constexpr uint8_t kDestinationName[] = {'d', 'e', 's', 't'};
    constexpr uint8_t kChildName[] = {'c', 'h', 'i', 'l', 'd'};
    constexpr uint8_t kOldFileName[] = {'o', 'l', 'd'};
    constexpr uint8_t kNewFileName[] = {'n', 'e', 'w'};
    constexpr uint8_t kEmptyDirectoryName[] = {'e', 'm', 'p', 't', 'y', '-', 'd', 'i', 'r'};
    constexpr uint8_t kRemovedFileName[] = {
        'r', 'e', 'm', 'o', 'v', 'e', 'd', '-', 'f', 'i', 'l', 'e'};
    uint64_t source_id = 0;
    uint64_t destination_id = 0;
    uint64_t child_id = 0;
    uint64_t file_id = 0;
    uint64_t directory_revision = 0;
    uint64_t file_revision = 0;
    uint64_t moved_revision = 0;
    const auto source_create = volume.CreateDirectory(
        1, kSourceName, sizeof(kSourceName), &source_id, &directory_revision);
    if (!Check(source_create == ooos::module::OofsVolumeStatus::kOk,
               ("move source directory create failed status=" +
                std::to_string(static_cast<uint32_t>(source_create))).c_str()) ||
        !Check(volume.CreateDirectory(1, kDestinationName,
                                      sizeof(kDestinationName), &destination_id,
                                      &directory_revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "move destination directory create failed") ||
        !Check(volume.CreateDirectory(source_id, kChildName, sizeof(kChildName),
                                      &child_id, &directory_revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "move child directory create failed") ||
        !Check(volume.CreateFile(source_id, kOldFileName, sizeof(kOldFileName),
                                 &file_id, &file_revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "move source file create failed")) {
      return 1;
    }
    const auto cycle_status = volume.Move(
        1, kSourceName, sizeof(kSourceName), child_id, kSourceName,
        sizeof(kSourceName), source_id, directory_revision, &moved_revision);
    uint64_t file_moved_revision = 0;
    const auto file_move_status = volume.Move(
        source_id, kOldFileName, sizeof(kOldFileName), destination_id,
        kNewFileName, sizeof(kNewFileName), file_id, file_revision,
        &file_moved_revision);
    uint64_t directory_moved_revision = 0;
    const auto directory_move_status = volume.Move(
        1, kSourceName, sizeof(kSourceName), 1,
        reinterpret_cast<const uint8_t*>("renamed-source"),
        sizeof("renamed-source") - 1, source_id, directory_revision,
        &directory_moved_revision);
    if (!Check(cycle_status ==
                   ooos::module::OofsVolumeStatus::kInvalidArgument,
               "directory cycle was not rejected") ||
        !Check(file_move_status ==
                   ooos::module::OofsVolumeStatus::kOk &&
                   file_moved_revision == file_revision + 1,
               "file move failed") ||
        !Check(directory_move_status == ooos::module::OofsVolumeStatus::kOk,
               ("directory move failed status=" +
                std::to_string(static_cast<uint32_t>(directory_move_status)))
                   .c_str())) {
      return 1;
    }
    constexpr uint8_t kMovedDirectoryName[] = {
        'm', 'o', 'v', 'e', 'd', '-', 's', 'o', 'u', 'r', 'c', 'e'};
    uint64_t nested_directory_revision = 0;
    const auto nested_directory_status = volume.Move(
        1, reinterpret_cast<const uint8_t*>("renamed-source"),
        sizeof("renamed-source") - 1, destination_id, kMovedDirectoryName,
        sizeof(kMovedDirectoryName), source_id, directory_moved_revision,
        &nested_directory_revision);
    if (!Check(nested_directory_status ==
                   ooos::module::OofsVolumeStatus::kOk &&
                   nested_directory_revision == directory_moved_revision + 1,
               ("nested directory move failed status=" +
                std::to_string(static_cast<uint32_t>(nested_directory_status)))
                   .c_str())) {
      return 1;
    }
    uint64_t empty_directory_id = 0;
    uint64_t empty_directory_revision = 0;
    uint64_t empty_file_id = 0;
    uint64_t empty_file_revision = 0;
    if (!Check(volume.CreateDirectory(1, kEmptyDirectoryName,
                                      sizeof(kEmptyDirectoryName),
                                      &empty_directory_id,
                                      &empty_directory_revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "empty directory setup failed") ||
        !Check(volume.CreateFile(1, kRemovedFileName,
                                 sizeof(kRemovedFileName),
                                 &empty_file_id, &empty_file_revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "empty file setup failed")) {
      return 1;
    }
    uint8_t removed_file_contents[5000]{};
    for (uint32_t index = 0; index < sizeof(removed_file_contents); ++index)
      removed_file_contents[index] = static_cast<uint8_t>(index * 37u);
    uint64_t populated_file_revision = 0;
    uint64_t populated_file_size = 0;
    if (!Check(volume.WriteRange(empty_file_id, 0, removed_file_contents,
                                 sizeof(removed_file_contents),
                                 empty_file_revision, &populated_file_revision,
                                 &populated_file_size) ==
                   ooos::module::OofsVolumeStatus::kOk &&
                   populated_file_size == sizeof(removed_file_contents),
               "remove file population failed")) {
      return 1;
    }
    const auto nonempty_remove_status = volume.Remove(
        destination_id, kMovedDirectoryName, sizeof(kMovedDirectoryName),
        source_id, nested_directory_revision);
    if (!Check(volume.Remove(1, kRemovedFileName,
                             sizeof(kRemovedFileName), empty_file_id,
                             populated_file_revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "empty file remove failed") ||
        !Check(volume.Remove(1, kEmptyDirectoryName,
                             sizeof(kEmptyDirectoryName), empty_directory_id,
                             empty_directory_revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "empty directory remove failed") ||
        !Check(nonempty_remove_status ==
                   ooos::module::OofsVolumeStatus::kDirectoryNotEmpty,
               ("nonempty directory remove returned status=" +
                std::to_string(static_cast<uint32_t>(nonempty_remove_status)))
                   .c_str())) {
      return 1;
    }
    std::cout << "PASS oofs.journaled_file_and_directory_move\n";
    return 0;
  }

  if (mode == "move-verify") {
    constexpr uint8_t kSourceName[] = {'s', 'o', 'u', 'r', 'c', 'e'};
    constexpr uint8_t kRenamedSourceName[] = {
        'r', 'e', 'n', 'a', 'm', 'e', 'd', '-', 's', 'o', 'u', 'r', 'c', 'e'};
    constexpr uint8_t kDestinationName[] = {'d', 'e', 's', 't'};
    constexpr uint8_t kNewFileName[] = {'n', 'e', 'w'};
    constexpr uint8_t kMovedDirectoryName[] = {
        'm', 'o', 'v', 'e', 'd', '-', 's', 'o', 'u', 'r', 'c', 'e'};
    constexpr uint8_t kEmptyDirectoryName[] = {'e', 'm', 'p', 't', 'y', '-', 'd', 'i', 'r'};
    constexpr uint8_t kRemovedFileName[] = {
        'r', 'e', 'm', 'o', 'v', 'e', 'd', '-', 'f', 'i', 'l', 'e'};
    ooos::module::OofsReadOnlyEntry source{};
    ooos::module::OofsReadOnlyEntry destination{};
    ooos::module::OofsReadOnlyEntry moved_file{};
    ooos::module::OofsReadOnlyEntry moved_directory{};
    if (!Check(volume.Lookup(1, kSourceName, sizeof(kSourceName), &source) ==
                   ooos::module::OofsVolumeStatus::kNotFound,
               "old source path survived move") ||
        !Check(volume.Lookup(1, kRenamedSourceName,
                             sizeof(kRenamedSourceName), &source) ==
                   ooos::module::OofsVolumeStatus::kNotFound,
               "old directory path survived nested move") ||
        !Check(volume.Lookup(1, kEmptyDirectoryName,
                             sizeof(kEmptyDirectoryName), &source) ==
                   ooos::module::OofsVolumeStatus::kNotFound,
               "removed directory survived restart") ||
        !Check(volume.Lookup(1, kRemovedFileName, sizeof(kRemovedFileName),
                             &source) ==
                   ooos::module::OofsVolumeStatus::kNotFound,
               "removed file survived restart") ||
        !Check(volume.Lookup(1, kDestinationName, sizeof(kDestinationName),
                             &destination) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "destination directory did not persist") ||
        !Check(volume.Lookup(destination.object_id, kNewFileName,
                             sizeof(kNewFileName), &moved_file) ==
                   ooos::module::OofsVolumeStatus::kOk &&
                   moved_file.kind == 2 && moved_file.revision == 2,
               "moved file did not persist")) {
      return 1;
    }
    if (!Check(volume.Lookup(destination.object_id, kMovedDirectoryName,
                             sizeof(kMovedDirectoryName), &moved_directory) ==
                   ooos::module::OofsVolumeStatus::kOk &&
                   moved_directory.kind == 1 && moved_directory.revision == 3,
               "nested directory did not persist")) {
      return 1;
    }
    std::cout << "PASS oofs.journaled_move_restart\n";
    return 0;
  }

  if (mode == "verify-persistent") {
    constexpr uint8_t kProofName[] = {'p', 'r', 'o', 'o', 'f'};
    constexpr char kProofContents[] = "OOOS disk survived restart\n";
    ooos::module::OofsReadOnlyEntry entry{};
    uint8_t contents[sizeof(kProofContents) - 1]{};
    uint32_t bytes_read = 0;
    if (!Check(volume.Lookup(1, kProofName, sizeof(kProofName), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "VFS proof file missing from formatted image") ||
        !Check(entry.kind == 2 &&
                   entry.logical_size == sizeof(kProofContents) - 1,
               "VFS proof file metadata differs") ||
        !Check(volume.ReadRange(entry.object_id, 0, contents, sizeof(contents),
                                &bytes_read) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "VFS proof file read failed") ||
        !Check(bytes_read == sizeof(contents),
               "VFS proof file read was short")) {
      return 1;
    }
    for (uint32_t index = 0; index < sizeof(contents); ++index) {
      if (!Check(contents[index] == static_cast<uint8_t>(kProofContents[index]),
                 "VFS proof contents differ after QEMU restart")) {
        return 1;
      }
    }
    std::cout << "PASS oofs.qemu_persistent_proof\n";
    return 0;
  }

  if (mode == "verify-vfs-move") {
    constexpr uint8_t kSourceName[] = {
        'm', 'o', 'v', 'e', '-', 's', 'o', 'u', 'r', 'c', 'e'};
    constexpr uint8_t kDestinationName[] = {
        'm', 'o', 'v', 'e', '-', 'd', 'e', 's', 't', 'i', 'n', 'a', 't', 'i',
        'o', 'n'};
    ooos::module::OofsReadOnlyEntry entry{};
    if (!Check(volume.Lookup(1, kSourceName, sizeof(kSourceName), &entry) ==
                   ooos::module::OofsVolumeStatus::kNotFound,
               "VFS Move left the source directory entry") ||
        !Check(volume.Lookup(1, kDestinationName, sizeof(kDestinationName),
                             &entry) ==
                   ooos::module::OofsVolumeStatus::kOk &&
                   entry.kind == 1,
               "VFS Move destination directory did not persist")) {
      return 1;
    }
    std::cout << "PASS oofs.vfs_move_restart\n";
    return 0;
  }

  if (mode == "verify-vfs-metadata") {
    constexpr uint8_t kProofName[] = {
        'v', 'f', 's', '-', 'p', 'r', 'o', 'o', 'f'};
    ooos::module::OofsReadOnlyEntry entry{};
    uint8_t metadata_bytes[256]{};
    uint32_t metadata_length = 0;
    const auto lookup = volume.Lookup(1, kProofName, sizeof(kProofName),
                                      &entry);
    if (!Check(lookup == ooos::module::OofsVolumeStatus::kOk,
               "VFS metadata proof object missing") ||
        !Check(volume.ReadMetadata(entry.object_id, metadata_bytes,
                                   sizeof(metadata_bytes), &metadata_length) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "VFS external metadata read failed") ||
        !Check(metadata_length >
                   ooos::module::kOofsV2ObjectInlineMetadataBytes,
               "VFS metadata proof did not use external storage")) {
      return 1;
    }
    const ooos::ValueAllocator allocator{nullptr, AllocateValueMemory,
                                         FreeValueMemory};
    ooos::ValueDocument document{};
    if (!Check(ooos::DeserializeValue(metadata_bytes, metadata_length,
                                      allocator, &document) ==
                   ooos::SerializationStatus::kOk,
               "VFS metadata map decode failed")) {
      return 1;
    }
    const bool matches = MatchesPersistentMetadata(document.root);
    ooos::ReleaseValueDocument(allocator, &document);
    if (!Check(matches, "VFS external metadata differs after restart"))
      return 1;
    std::cout << "PASS oofs.vfs_external_metadata_restart\n";
    return 0;
  }

  const uint8_t fault_name[] = {'f', 'a', 'u', 'l', 't'};
  if (mode == "prepare-remove-fault") {
    uint64_t object_id = 0;
    uint64_t revision = 0;
    uint64_t new_revision = 0;
    uint64_t size = 0;
    uint8_t contents[5000]{};
    for (uint32_t index = 0; index < sizeof(contents); ++index)
      contents[index] = static_cast<uint8_t>(index * 19u + 5u);
    if (!Check(volume.CreateFile(1, fault_name, sizeof(fault_name), &object_id,
                                 &revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "remove fault fixture create failed") ||
        !Check(volume.WriteRange(object_id, 0, contents, sizeof(contents),
                                 revision, &new_revision, &size) ==
                   ooos::module::OofsVolumeStatus::kOk &&
                   size == sizeof(contents),
               "remove fault fixture write failed")) {
      return 1;
    }
    std::cout << "PASS oofs.remove_fault_fixture\n";
    return 0;
  }

  if (mode == "interrupt-remove-before" ||
      mode == "interrupt-remove-after") {
    ooos::module::OofsReadOnlyEntry entry{};
    if (!Check(volume.Lookup(1, fault_name, sizeof(fault_name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "remove fault file lookup failed")) {
      return 1;
    }
    device.flush_count = 0;
    device.fail_flush_at = mode == "interrupt-remove-before" ? 2 : 3;
    const auto status = volume.Remove(1, fault_name, sizeof(fault_name),
                                      entry.object_id, entry.revision);
    const auto expected = device.fail_flush_at == 2
                              ? ooos::module::OofsVolumeStatus::kIoError
                              : ooos::module::OofsVolumeStatus::kOutcomeUnknown;
    if (!Check(status == expected, "remove fault boundary returned wrong status"))
      return 1;
    std::cout << "PASS oofs.remove_journal_interruption\n";
    return 0;
  }

  if (mode == "verify-remove-old" || mode == "verify-remove-new") {
    ooos::module::OofsReadOnlyEntry entry{};
    const auto status = volume.Lookup(1, fault_name, sizeof(fault_name), &entry);
    if (mode == "verify-remove-old") {
      uint8_t byte = 0;
      uint32_t bytes_read = 0;
      if (!Check(status == ooos::module::OofsVolumeStatus::kOk,
                 "pre-commit removal lost the file") ||
          !Check(volume.ReadRange(entry.object_id, 0, &byte, 1, &bytes_read) ==
                     ooos::module::OofsVolumeStatus::kOk &&
                     bytes_read == 1 && byte == 5,
                 "pre-commit removal changed file data")) {
        return 1;
      }
    } else if (!Check(status == ooos::module::OofsVolumeStatus::kNotFound,
                      "committed removal was not recovered")) {
      return 1;
    }
    std::cout << "PASS oofs.remove_journal_recovery\n";
    return 0;
  }

  if (mode == "prepare-fault") {
    uint64_t object_id = 0;
    uint64_t revision = 0;
    uint64_t size = 0;
    const uint8_t initial = 'A';
    uint64_t new_revision = 0;
    if (!Check(volume.CreateFile(1, fault_name, sizeof(fault_name), &object_id,
                                 &revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "fault fixture create failed") ||
        !Check(volume.WriteRange(object_id, 0, &initial, 1, revision,
                                 &new_revision, &size) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "fault fixture initial write failed")) {
      return 1;
    }
    std::cout << "PASS oofs.file_backed_fault_fixture\n";
    return 0;
  }

  if (mode == "interrupt-before" || mode == "interrupt-after") {
    ooos::module::OofsReadOnlyEntry entry{};
    if (!Check(volume.Lookup(1, fault_name, sizeof(fault_name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "fault file lookup failed")) {
      return 1;
    }
    const uint8_t replacement = 'B';
    uint64_t revision = 0;
    uint64_t size = 0;
    device.flush_count = 0;
    device.fail_flush_at = mode == "interrupt-before" ? 3 : 4;
    const auto status = volume.WriteRange(entry.object_id, 0, &replacement, 1,
                                          entry.revision, &revision, &size);
    const auto expected = device.fail_flush_at == 3
                              ? ooos::module::OofsVolumeStatus::kIoError
                              : ooos::module::OofsVolumeStatus::kOutcomeUnknown;
    if (!Check(status == expected, "fault boundary returned wrong status"))
      return 1;
    std::cout << "PASS oofs.file_backed_journal_interruption\n";
    return 0;
  }

  if (mode == "verify-old" || mode == "verify-new") {
    ooos::module::OofsReadOnlyEntry entry{};
    uint8_t actual = 0;
    uint32_t bytes_read = 0;
    const uint8_t expected =
        mode == "verify-old" ? 'A' : 'B';
    if (!Check(volume.Lookup(1, fault_name, sizeof(fault_name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "recovered fault file lookup failed") ||
        !Check(volume.ReadRange(entry.object_id, 0, &actual, 1, &bytes_read) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "recovered fault file read failed") ||
        !Check(bytes_read == 1 && actual == expected,
               "recovery exposed neither the expected complete view")) {
      return 1;
    }
    std::cout << "PASS oofs.file_backed_journal_recovery\n";
    return 0;
  }

  if (mode == "large-write") {
    const uint8_t large_name[] = {'l', 'a', 'r', 'g', 'e'};
    uint64_t object_id = 0;
    uint64_t revision = 0;
    if (!Check(volume.CreateFile(1, large_name, sizeof(large_name), &object_id,
                                 &revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "large file create failed")) {
      return 1;
    }
    uint64_t size = 0;
    if (!Check(volume.Resize(object_id, kLargeFileBytes, revision, &revision,
                             &size) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "large file resize failed") ||
        !Check(size == kLargeFileBytes, "large file size differs")) {
      return 1;
    }
    const uint8_t crossing_write[] = {'X', 'Y'};
    if (!Check(volume.WriteRange(object_id, kBlockBytes - 1, crossing_write,
                                 sizeof(crossing_write), revision, &revision,
                                 &size) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "large file cross-block write failed")) {
      return 1;
    }
    std::cout << "PASS oofs.formatted_large_file_write\n";
    return 0;
  }

  if (mode == "large-verify") {
    const uint8_t large_name[] = {'l', 'a', 'r', 'g', 'e'};
    ooos::module::OofsReadOnlyEntry entry{};
    if (!Check(volume.Lookup(1, large_name, sizeof(large_name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "large file lookup after restart failed") ||
        !Check(entry.logical_size == kLargeFileBytes,
               "large file size after restart differs")) {
      return 1;
    }
    uint8_t chunk[kBlockBytes]{};
    for (uint32_t offset = 0; offset < kLargeFileBytes; offset += sizeof(chunk)) {
      uint32_t bytes_read = 0;
      if (!Check(volume.ReadRange(entry.object_id, offset, chunk,
                                  sizeof(chunk), &bytes_read) ==
                     ooos::module::OofsVolumeStatus::kOk,
                 "large file chunk read failed") ||
          !Check(bytes_read == sizeof(chunk), "large file chunk was short")) {
        return 1;
      }
      for (uint32_t index = 0; index < bytes_read; ++index) {
        const uint64_t file_offset = offset + index;
        const uint8_t expected =
            file_offset == kBlockBytes - 1
                ? 'X'
                : file_offset == kBlockBytes ? 'Y' : 0;
        if (!Check(chunk[index] == expected,
                   "large file contents differ after restart")) {
          return 1;
        }
      }
    }
    std::cout << "PASS oofs.formatted_large_file_restart\n";
    return 0;
  }

  if (mode == "group-write") {
    const uint8_t group_name[] = {'g', 'r', 'o', 'u', 'p'};
    uint64_t object_id = 0;
    uint64_t revision = 0;
    uint64_t size = 0;
    if (!Check(volume.CreateFile(1, group_name, sizeof(group_name), &object_id,
                                 &revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "second-group file create failed") ||
        !Check(volume.Resize(object_id, kSecondGroupFileBytes, revision,
                             &revision, &size) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "second-group allocation failed") ||
        !Check(size == kSecondGroupFileBytes,
               "second-group file size differs")) {
      return 1;
    }
    std::cout << "PASS oofs.bitmap_group_scan_write\n";
    return 0;
  }

  if (mode == "group-verify") {
    const uint8_t group_name[] = {'g', 'r', 'o', 'u', 'p'};
    ooos::module::OofsReadOnlyEntry entry{};
    if (!Check(volume.Lookup(1, group_name, sizeof(group_name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "second-group file lookup after restart failed") ||
        !Check(entry.logical_size == kSecondGroupFileBytes,
               "second-group file size after restart differs")) {
      return 1;
    }
    uint8_t chunk[kBlockBytes]{};
    uint32_t bytes_read = 0;
    if (!Check(volume.ReadRange(entry.object_id, kSecondGroupFileBytes -
                                                     sizeof(chunk),
                                chunk, sizeof(chunk), &bytes_read) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "second-group tail read failed") ||
        !Check(bytes_read == sizeof(chunk), "second-group tail was short")) {
      return 1;
    }
    for (uint8_t byte : chunk) {
      if (!Check(byte == 0, "second-group tail was not zero-filled"))
        return 1;
    }
    std::cout << "PASS oofs.bitmap_group_scan_restart\n";
    return 0;
  }

  if (mode == "multi-write") {
    const uint8_t multi_name[] = {'m', 'u', 'l', 't', 'i'};
    uint64_t object_id = 0;
    uint64_t revision = 0;
    uint64_t size = 0;
    const uint8_t crossing_write[] = {'M', 'N'};
    const uint64_t boundary = ooos::module::kOofsV2BitmapGroupBlocks *
                              ooos::module::kOofsV2FilesystemBlockBytes;
    const uint64_t write_offset = 2 * boundary - 1;
    if (!Check(volume.CreateFile(1, multi_name, sizeof(multi_name), &object_id,
                                 &revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "multi-extent file create failed") ||
        !Check(volume.WriteRange(object_id, write_offset, crossing_write,
                                 sizeof(crossing_write), revision, &revision,
                                 &size) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "three-extent write failed") ||
        !Check(size == 2 * boundary + 1, "three-extent file size differs")) {
      return 1;
    }
    std::cout << "PASS oofs.three_extent_write\n";
    return 0;
  }

  if (mode == "multi-shrink") {
    const uint8_t multi_name[] = {'m', 'u', 'l', 't', 'i'};
    const uint64_t boundary = ooos::module::kOofsV2BitmapGroupBlocks *
                              ooos::module::kOofsV2FilesystemBlockBytes;
    const uint64_t write_offset = 2 * boundary - 1;
    ooos::module::OofsReadOnlyEntry entry{};
    uint8_t crossing_read[2]{};
    uint32_t bytes_read = 0;
    if (!Check(volume.Lookup(1, multi_name, sizeof(multi_name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "multi-extent file lookup after restart failed") ||
        !Check(entry.logical_size == 2 * boundary + 1,
               "three-extent file size after restart differs") ||
        !Check(volume.ReadRange(entry.object_id, write_offset, crossing_read,
                                sizeof(crossing_read), &bytes_read) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "three-extent boundary read failed") ||
        !Check(bytes_read == sizeof(crossing_read) && crossing_read[0] == 'M' &&
                   crossing_read[1] == 'N',
               "three-extent boundary data differs")) {
      return 1;
    }
    uint64_t revision = entry.revision;
    uint64_t size = entry.logical_size;
    constexpr uint64_t kShrinkSize = 64 * 1024;
    if (!Check(volume.Resize(entry.object_id, kShrinkSize, revision, &revision,
                             &size) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "three-extent shrink failed") ||
        !Check(size == kShrinkSize, "three-extent shrink size differs")) {
      return 1;
    }
    std::cout << "PASS oofs.three_extent_shrink\n";
    return 0;
  }

  if (mode == "multi-verify") {
    const uint8_t multi_name[] = {'m', 'u', 'l', 't', 'i'};
    constexpr uint64_t kShrinkSize = 64 * 1024;
    ooos::module::OofsReadOnlyEntry entry{};
    uint8_t tail[kBlockBytes]{};
    uint32_t bytes_read = 0;
    if (!Check(volume.Lookup(1, multi_name, sizeof(multi_name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "shrunk file lookup after restart failed") ||
        !Check(entry.logical_size == kShrinkSize,
               "shrunk file size after restart differs") ||
        !Check(volume.ReadRange(entry.object_id, kShrinkSize - sizeof(tail),
                                tail, sizeof(tail), &bytes_read) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "shrunk file tail read failed") ||
        !Check(bytes_read == sizeof(tail), "shrunk file tail was short")) {
      return 1;
    }
    for (uint8_t byte : tail) {
      if (!Check(byte == 0, "shrunk file retained unexpected data")) return 1;
    }
    std::cout << "PASS oofs.multi_extent_restart\n";
    return 0;
  }

  if (mode == "write") {
    uint8_t payload[kFileBytes]{};
    uint64_t first_file_id = 0;
    uint64_t first_file_revision = 0;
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
      if (file_index == 0) {
        const uint8_t metadata[] = {6, 11, 0, 0, 0, 1, 0, 0,
                                    0, 'x', 1, 1, 0, 0, 0, 1};
        uint64_t metadata_revision = 0;
        if (!Check(volume.SetMetadata(object_id, metadata, sizeof(metadata),
                                      revision, &metadata_revision) ==
                       ooos::module::OofsVolumeStatus::kOk,
                   "inline object metadata update failed")) {
          return 1;
        }
        revision = metadata_revision;
      }
      for (uint32_t byte = 0; byte < kFileBytes; ++byte)
        payload[byte] = PayloadByte(file_index, byte);
      uint64_t new_revision = 0;
      uint64_t size = 0;
      const auto write_status = volume.WriteRange(
          object_id, 0, payload, kFileBytes, revision, &new_revision, &size);
      if (!Check(write_status == ooos::module::OofsVolumeStatus::kOk,
                 ("file write failed status=" +
                  std::to_string(static_cast<uint32_t>(write_status)))
                     .c_str()) ||
          !Check(size == kFileBytes, "write returned wrong size")) {
        return 1;
      }
      if (file_index == 0) first_file_revision = new_revision;
    }
    uint64_t revision = 0;
    uint64_t size = 0;
    for (uint32_t index = 0; index < kFileBytes; ++index)
      payload[index] = static_cast<uint8_t>(~PayloadByte(0, index));
    const auto full_status = volume.WriteRange(
        first_file_id, 0, payload, kFileBytes, first_file_revision, &revision,
        &size);
    if (!Check(full_status == ooos::module::OofsVolumeStatus::kNoSpace,
               "full-volume rewrite did not fail with no-space")) {
      return 1;
    }
    std::cout << "PASS oofs.formatted_image_write\n";
    return 0;
  }

  if (mode == "verify") {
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
      if (file_index == 0) {
        uint8_t metadata[16]{};
        uint32_t metadata_bytes = 0;
        if (!Check(volume.ReadMetadata(entry.object_id, metadata,
                                       sizeof(metadata), &metadata_bytes) ==
                       ooos::module::OofsVolumeStatus::kOk,
                   "inline metadata read after restart failed") ||
            !Check(metadata_bytes == sizeof(metadata),
                   "external metadata length changed after restart") ||
            !Check(metadata[0] == 6 && metadata[1] == 11 &&
                       metadata[9] == 'x' && metadata[10] == 1 &&
                       metadata[15] == 1,
                   "inline metadata changed after restart")) {
          return 1;
        }
      }
    }
    std::cout << "PASS oofs.formatted_image_process_restart\n";
    return 0;
  }
  if (mode == "metadata-write") {
    const uint8_t name[] = {'m', 'e', 't', 'a'};
    uint64_t object_id = 0;
    uint64_t revision = 0;
    if (!Check(volume.CreateFile(1, name, sizeof(name), &object_id, &revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "metadata file creation failed")) {
      return 1;
    }
    uint8_t metadata[47]{};
    metadata[0] = 6;
    metadata[1] = 42;
    metadata[5] = 1;
    metadata[9] = 'x';
    metadata[10] = 4;
    metadata[11] = 32;
    for (uint32_t index = 0; index < 32; ++index)
      metadata[15 + index] = static_cast<uint8_t>(index + 1);
    uint64_t next_revision = 0;
    const auto metadata_status = volume.SetMetadata(
        object_id, metadata, sizeof(metadata), revision, &next_revision);
    if (!Check(metadata_status == ooos::module::OofsVolumeStatus::kOk,
               "external metadata update failed")) {
      return 1;
    }
    std::cout << "PASS oofs.external_metadata_write\n";
    return 0;
  }
  if (mode == "metadata-verify") {
    const uint8_t name[] = {'m', 'e', 't', 'a'};
    ooos::module::OofsReadOnlyEntry entry{};
    uint8_t metadata[47]{};
    uint32_t metadata_bytes = 0;
    if (!Check(volume.Lookup(1, name, sizeof(name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "metadata file lookup after restart failed") ||
        !Check(volume.ReadMetadata(entry.object_id, metadata,
                                   sizeof(metadata), &metadata_bytes) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "external metadata read after restart failed") ||
        !Check(metadata_bytes == sizeof(metadata) && metadata[0] == 6 &&
                   metadata[1] == 42 && metadata[9] == 'x' &&
                   metadata[10] == 4 && metadata[11] == 32 &&
                   metadata[46] == 32,
               "external metadata differs after restart")) {
      return 1;
    }
    std::cout << "PASS oofs.external_metadata_restart\n";
    return 0;
  }
  if (mode == "metadata-remove") {
    const uint8_t name[] = {'m', 'e', 't', 'a'};
    ooos::module::OofsReadOnlyEntry entry{};
    if (!Check(volume.Lookup(1, name, sizeof(name), &entry) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "external metadata object lookup before remove failed") ||
        !Check(volume.Remove(1, name, sizeof(name), entry.object_id,
                             entry.revision) ==
                   ooos::module::OofsVolumeStatus::kOk,
               "external metadata object remove failed") ||
        !Check(volume.Lookup(1, name, sizeof(name), &entry) ==
                   ooos::module::OofsVolumeStatus::kNotFound,
               "removed external metadata object remains visible")) {
      return 1;
    }
    std::cout << "PASS oofs.external_metadata_remove\n";
    return 0;
  }
  std::cerr << "oofs image integration: unknown mode\n";
  return 2;
}
