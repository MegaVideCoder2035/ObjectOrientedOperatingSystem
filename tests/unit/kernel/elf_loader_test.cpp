#include <cstdint>
#include <vector>

#include "ooos/elf_loader.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

using ooos::ElfLoadStatus;
using ooos::ElfLoadTarget;
using ooos::LoadedElf;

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

}  // namespace

int main() {
  const TestCase tests[] = {
      {"elf_loader.loads_validated_segments", LoadsValidatedSegments},
      {"elf_loader.rejects_malformed_before_target_mutation",
       RejectsMalformedBeforeTargetMutation},
      {"elf_loader.rejects_overlapping_and_writable_executable_segments",
       RejectsOverlappingAndWritableExecutableSegments},
      {"elf_loader.rolls_back_target_failure", RollsBackTargetFailure},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
