#include <cstdint>
#include <vector>

#include "ooos/elf_loader.h"
#include "ooos/module_memory_target.h"
#include "ooos/memory.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

using ooos::ElfLoadStatus;
using ooos::ElfLoadTarget;
using ooos::LoadedElf;
using ooos::ModuleMemoryOperations;
using ooos::ModuleMemoryTarget;

constexpr uint64_t kEntry = 0x0000008000000001ULL;
constexpr uint64_t kTextAddress = 0x0000008000000000ULL;
constexpr uint64_t kDataAddress = 0x0000008000001000ULL;

struct TargetState {
  uint32_t begins = 0;
  uint32_t loads = 0;
  uint32_t commits = 0;
  uint32_t rollbacks = 0;
  bool fail_load = false;
  uint64_t addresses[2]{};
  uint64_t memory_sizes[2]{};
  uint64_t file_sizes[2]{};
  uint32_t flags[2]{};
  uint8_t first_bytes[4]{};
};

bool Begin(void* context) {
  ++static_cast<TargetState*>(context)->begins;
  return true;
}

bool LoadSegment(void* context, uint64_t address, uint64_t memory_size,
                 const uint8_t* data, uint64_t file_size, uint32_t flags) {
  auto* state = static_cast<TargetState*>(context);
  const uint32_t index = state->loads++;
  if (state->fail_load) return false;
  state->addresses[index] = address;
  state->memory_sizes[index] = memory_size;
  state->file_sizes[index] = file_size;
  state->flags[index] = flags;
  for (uint32_t byte = 0; byte < file_size && byte < 4; ++byte)
    state->first_bytes[byte] = data[byte];
  return true;
}

bool Commit(void* context) {
  ++static_cast<TargetState*>(context)->commits;
  return true;
}

void Rollback(void* context) {
  ++static_cast<TargetState*>(context)->rollbacks;
}

ElfLoadTarget Target(TargetState* state) {
  return ElfLoadTarget{state, Begin, LoadSegment, Commit, Rollback};
}

void WriteHeader(std::vector<uint8_t>* image, uint64_t entry = kEntry) {
  (*image)[0] = 0x7f;
  (*image)[1] = 'E';
  (*image)[2] = 'L';
  (*image)[3] = 'F';
  (*image)[4] = 2;
  (*image)[5] = 1;
  (*image)[6] = 1;
  ooos::wire::Write16(image->data() + 16, 2);
  ooos::wire::Write16(image->data() + 18, 62);
  ooos::wire::Write32(image->data() + 20, 1);
  ooos::wire::Write64(image->data() + 24, entry);
  ooos::wire::Write64(image->data() + 32, 64);
  ooos::wire::Write16(image->data() + 52, 64);
  ooos::wire::Write16(image->data() + 54, 56);
  ooos::wire::Write16(image->data() + 56, 2);
}

void WriteProgram(std::vector<uint8_t>* image, uint32_t index, uint32_t flags,
                  uint64_t offset, uint64_t address, uint64_t file_size,
                  uint64_t memory_size, uint64_t alignment = 1) {
  uint8_t* header = image->data() + 64 + index * 56;
  ooos::wire::Write32(header, 1);
  ooos::wire::Write32(header + 4, flags);
  ooos::wire::Write64(header + 8, offset);
  ooos::wire::Write64(header + 16, address);
  ooos::wire::Write64(header + 32, file_size);
  ooos::wire::Write64(header + 40, memory_size);
  ooos::wire::Write64(header + 48, alignment);
}

std::vector<uint8_t> ValidImage() {
  std::vector<uint8_t> image(0x204, 0);
  WriteHeader(&image);
  WriteProgram(&image, 0, 5, 0x200, kTextAddress, 4, 8);
  WriteProgram(&image, 1, 6, 0x200, kDataAddress, 4, 16);
  image[0x200] = 0x11;
  image[0x201] = 0x22;
  image[0x202] = 0x33;
  image[0x203] = 0x44;
  return image;
}

int LoadsValidatedSegments() {
  std::vector<uint8_t> image = ValidImage();
  TargetState state{};
  LoadedElf loaded{};
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kOk);
  OOOS_CHECK(loaded.entry_point == kEntry && loaded.segment_count == 2);
  OOOS_CHECK(state.begins == 1 && state.loads == 2 && state.commits == 1 &&
             state.rollbacks == 0);
  OOOS_CHECK(state.addresses[0] == kTextAddress &&
             state.addresses[1] == kDataAddress);
  OOOS_CHECK(state.memory_sizes[0] == 8 && state.file_sizes[0] == 4 &&
             state.flags[0] == 5);
  OOOS_CHECK(state.first_bytes[0] == 0x11 && state.first_bytes[3] == 0x44);
  return 0;
}

int RejectsMalformedBeforeTargetMutation() {
  std::vector<uint8_t> image = ValidImage();
  ooos::wire::Write64(image.data() + 32, image.size() - 10);
  TargetState state{};
  LoadedElf loaded{};
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kMalformed);
  OOOS_CHECK(state.begins == 0 && state.loads == 0 && state.rollbacks == 0);
  return 0;
}

int RejectsOverlappingAndWritableExecutableSegments() {
  std::vector<uint8_t> image = ValidImage();
  WriteProgram(&image, 1, 6, 0x200, kTextAddress + 4, 4, 16);
  TargetState state{};
  LoadedElf loaded{};
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kMalformed);
  OOOS_CHECK(state.begins == 0);

  WriteProgram(&image, 1, 6, 0x200, kTextAddress + 8, 4, 8);
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kMalformed);

  WriteProgram(&image, 1, 7, 0x200, kDataAddress, 4, 16);
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kUnsupported);

  WriteProgram(&image, 1, 6, 0x200, kDataAddress, 4, 16, 0);
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kMalformed);

  WriteProgram(&image, 0, 5, 0x200, 0x0000008040000000ULL, 4, 8);
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kOutOfRange);
  return 0;
}

int RejectsOversizedMemoryImage() {
  std::vector<uint8_t> image = ValidImage();
  WriteProgram(&image, 0, 5, 0x200, kTextAddress, 4,
               ooos::kModuleMaximumMemoryBytes + 1);
  TargetState state{};
  LoadedElf loaded{};
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kOutOfRange);
  OOOS_CHECK(state.begins == 0);
  return 0;
}

int RollsBackTargetFailure() {
  std::vector<uint8_t> image = ValidImage();
  TargetState state{};
  state.fail_load = true;
  LoadedElf loaded{};
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), Target(&state),
                                   &loaded) == ElfLoadStatus::kTargetFailure);
  OOOS_CHECK(state.begins == 1 && state.loads == 1 && state.commits == 0 &&
             state.rollbacks == 1);
  return 0;
}

struct MockMemory {
  uint64_t root = 0x4000;
  uint32_t allocations = 0;
  uint32_t map_calls = 0;
  uint32_t fail_map_call = 0;
  uint32_t mapping_count = 0;
  uint64_t virtual_pages[4]{};
  uint64_t physical_pages[4]{};
  uint64_t flags[4]{};
  bool allocated[4]{};
  uint8_t contents[4][ooos::kPageSize]{};
};

uint64_t AllocateMockPage(void* context) {
  auto* memory = static_cast<MockMemory*>(context);
  if (memory->allocations == 4) return 0;
  const uint32_t index = memory->allocations++;
  memory->allocated[index] = true;
  return 0x100000 + index * ooos::kPageSize;
}

bool MapMockPage(void* context, uint64_t root, uint64_t virtual_address,
                 uint64_t physical_address, uint64_t flags) {
  auto* memory = static_cast<MockMemory*>(context);
  ++memory->map_calls;
  if (root != memory->root || memory->map_calls == memory->fail_map_call ||
      memory->mapping_count == 4) {
    return false;
  }
  const uint32_t index = memory->mapping_count++;
  memory->virtual_pages[index] = virtual_address;
  memory->physical_pages[index] = physical_address;
  memory->flags[index] = flags;
  return true;
}

bool UnmapMockPage(void* context, uint64_t root, uint64_t virtual_address) {
  auto* memory = static_cast<MockMemory*>(context);
  if (root != memory->root || memory->mapping_count == 0 ||
      memory->virtual_pages[memory->mapping_count - 1] != virtual_address) {
    return false;
  }
  --memory->mapping_count;
  return true;
}

bool FreeMockPage(void* context, uint64_t physical_address) {
  auto* memory = static_cast<MockMemory*>(context);
  const uint32_t index = (physical_address - 0x100000) / ooos::kPageSize;
  if (physical_address < 0x100000 || index >= 4 || !memory->allocated[index])
    return false;
  memory->allocated[index] = false;
  return true;
}

uint8_t* MockPageBytes(void* context, uint64_t physical_address) {
  auto* memory = static_cast<MockMemory*>(context);
  const uint32_t index = (physical_address - 0x100000) / ooos::kPageSize;
  if (physical_address < 0x100000 || index >= 4 || !memory->allocated[index])
    return nullptr;
  return memory->contents[index];
}

ModuleMemoryOperations MockOperations(MockMemory* memory) {
  return ModuleMemoryOperations{memory, AllocateMockPage, MapMockPage,
                                UnmapMockPage, FreeMockPage, MockPageBytes};
}

int MapsSegmentsAndZeroFillsMemory() {
  std::vector<uint8_t> image = ValidImage();
  MockMemory memory{};
  ModuleMemoryTarget target;
  target.Initialize(memory.root, MockOperations(&memory));
  LoadedElf loaded{};
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), target.Target(),
                                   &loaded) == ElfLoadStatus::kOk);
  OOOS_CHECK(memory.mapping_count == 2 && loaded.segment_count == 2);
  OOOS_CHECK(memory.virtual_pages[0] == kTextAddress &&
             memory.virtual_pages[1] == kDataAddress);
  OOOS_CHECK((memory.flags[0] & ooos::kPageUser) != 0 &&
             (memory.flags[0] & ooos::kPageWritable) == 0);
  OOOS_CHECK((memory.flags[1] & ooos::kPageWritable) != 0);
  OOOS_CHECK(memory.contents[0][0] == 0x11 &&
             memory.contents[0][3] == 0x44 && memory.contents[0][7] == 0);
  OOOS_CHECK(memory.contents[1][0] == 0x11 &&
             memory.contents[1][15] == 0);
  return 0;
}

int RollsBackPartiallyMappedImage() {
  std::vector<uint8_t> image = ValidImage();
  MockMemory memory{};
  memory.fail_map_call = 2;
  ModuleMemoryTarget target;
  target.Initialize(memory.root, MockOperations(&memory));
  LoadedElf loaded{};
  OOOS_CHECK(ooos::LoadElf64Module(image.data(), image.size(), target.Target(),
                                   &loaded) == ElfLoadStatus::kTargetFailure);
  OOOS_CHECK(memory.mapping_count == 0);
  for (bool allocated : memory.allocated) OOOS_CHECK(!allocated);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"elf_loader.loads_validated_segments", LoadsValidatedSegments},
      {"elf_loader.rejects_malformed_before_target_mutation",
       RejectsMalformedBeforeTargetMutation},
      {"elf_loader.rejects_overlapping_and_writable_executable_segments",
       RejectsOverlappingAndWritableExecutableSegments},
      {"elf_loader.rejects_oversized_memory_image",
       RejectsOversizedMemoryImage},
      {"elf_loader.rolls_back_target_failure", RollsBackTargetFailure},
      {"elf_loader.maps_segments_and_zero_fills_memory",
       MapsSegmentsAndZeroFillsMemory},
      {"elf_loader.rolls_back_partially_mapped_image",
       RollsBackPartiallyMappedImage},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
