#include "ooos/elf_loader.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

constexpr uint32_t kElfHeaderSize = 64;
constexpr uint32_t kProgramHeaderSize = 56;
constexpr uint16_t kElfTypeExecutable = 2;
constexpr uint16_t kElfMachineX86_64 = 62;
constexpr uint32_t kProgramLoad = 1;
constexpr uint32_t kFlagExecute = 1;
constexpr uint32_t kFlagWrite = 2;
constexpr uint32_t kFlagRead = 4;

struct Segment {
  uint64_t file_offset;
  uint64_t virtual_address;
  uint64_t file_size;
  uint64_t memory_size;
  uint64_t alignment;
  uint32_t flags;
};

bool RangeFits(uint64_t offset, uint64_t length, uint64_t limit) {
  return offset <= limit && length <= limit - offset;
}

bool CanonicalLow(uint64_t address) { return address < (1ULL << 47); }

bool PageRangesOverlap(const Segment& left, const Segment& right) {
  const uint64_t left_begin = left.virtual_address & ~(kModulePageSize - 1);
  const uint64_t right_begin = right.virtual_address & ~(kModulePageSize - 1);
  const uint64_t left_end =
      (left.virtual_address + left.memory_size + kModulePageSize - 1) &
      ~(kModulePageSize - 1);
  const uint64_t right_end =
      (right.virtual_address + right.memory_size + kModulePageSize - 1) &
      ~(kModulePageSize - 1);
  return left_begin < right_end && right_begin < left_end;
}

ElfLoadStatus ValidateSegment(const Segment& segment, uint32_t image_size) {
  if ((segment.flags & ~(kFlagRead | kFlagWrite | kFlagExecute)) != 0 ||
      (segment.flags & kFlagRead) == 0 ||
      (segment.flags & (kFlagWrite | kFlagExecute)) ==
          (kFlagWrite | kFlagExecute)) {
    return ElfLoadStatus::kUnsupported;
  }
  if (segment.memory_size == 0 || segment.file_size > segment.memory_size ||
      !RangeFits(segment.file_offset, segment.file_size, image_size)) {
    return ElfLoadStatus::kMalformed;
  }
  if (segment.virtual_address < kModuleMinimumAddress ||
      segment.virtual_address >= kModuleMaximumAddress ||
      !CanonicalLow(segment.virtual_address) ||
      segment.memory_size > kModuleMaximumAddress - segment.virtual_address) {
    return ElfLoadStatus::kOutOfRange;
  }
  if (segment.alignment == 0 ||
      (segment.alignment > 1 &&
       ((segment.alignment & (segment.alignment - 1)) != 0 ||
        segment.virtual_address % segment.alignment !=
            segment.file_offset % segment.alignment))) {
    return ElfLoadStatus::kMalformed;
  }
  return ElfLoadStatus::kOk;
}

}  // namespace

ElfLoadStatus LoadElf64Module(const uint8_t* image, uint32_t image_size,
                              const ElfLoadTarget& target, LoadedElf* loaded) {
  if (image == nullptr || loaded == nullptr || target.begin == nullptr ||
      target.load_segment == nullptr || target.commit == nullptr ||
      target.rollback == nullptr) {
    return ElfLoadStatus::kInvalidArgument;
  }
  if (image_size < kElfHeaderSize || image_size > kModuleMaximumImageBytes)
    return ElfLoadStatus::kMalformed;
  if (image[0] != 0x7f || image[1] != 'E' || image[2] != 'L' ||
      image[3] != 'F' || image[4] != 2 || image[5] != 1 || image[6] != 1 ||
      image[7] != 0) {
    return ElfLoadStatus::kUnsupported;
  }
  if (wire::Read16(image + 16) != kElfTypeExecutable ||
      wire::Read16(image + 18) != kElfMachineX86_64 ||
      wire::Read32(image + 20) != 1 || wire::Read16(image + 52) != kElfHeaderSize ||
      wire::Read16(image + 54) != kProgramHeaderSize) {
    return ElfLoadStatus::kUnsupported;
  }

  const uint64_t entry = wire::Read64(image + 24);
  const uint64_t phoff = wire::Read64(image + 32);
  const uint16_t phnum = wire::Read16(image + 56);
  if (phnum == 0 || phnum > kModuleMaximumLoadSegments ||
      !RangeFits(phoff, static_cast<uint64_t>(phnum) * kProgramHeaderSize,
                 image_size)) {
    return ElfLoadStatus::kMalformed;
  }

  Segment segments[kModuleMaximumLoadSegments]{};
  uint32_t segment_count = 0;
  uint64_t total_memory_size = 0;
  uint64_t maximum_address = 0;
  bool entry_executable = false;
  for (uint32_t index = 0; index < phnum; ++index) {
    const uint8_t* header = image + phoff + index * kProgramHeaderSize;
    if (wire::Read32(header) != kProgramLoad) continue;
    Segment segment{};
    segment.flags = wire::Read32(header + 4);
    segment.file_offset = wire::Read64(header + 8);
    segment.virtual_address = wire::Read64(header + 16);
    segment.file_size = wire::Read64(header + 32);
    segment.memory_size = wire::Read64(header + 40);
    segment.alignment = wire::Read64(header + 48);
    const ElfLoadStatus validation = ValidateSegment(segment, image_size);
    if (validation != ElfLoadStatus::kOk) return validation;
    if (segment.memory_size >
        kModuleMaximumMemoryBytes - total_memory_size) {
      return ElfLoadStatus::kOutOfRange;
    }
    total_memory_size += segment.memory_size;
    const uint64_t segment_end = segment.virtual_address + segment.memory_size;
    if (segment_end > maximum_address) maximum_address = segment_end;
    for (uint32_t prior = 0; prior < segment_count; ++prior) {
      const uint64_t prior_end =
          segments[prior].virtual_address + segments[prior].memory_size;
      if (segment.virtual_address < prior_end &&
          segments[prior].virtual_address < segment_end) {
        return ElfLoadStatus::kMalformed;
      }
      if (PageRangesOverlap(segments[prior], segment)) {
        return ElfLoadStatus::kMalformed;
      }
    }
    if ((segment.flags & kFlagExecute) != 0 && entry >= segment.virtual_address &&
        entry < segment_end) {
      entry_executable = true;
    }
    segments[segment_count++] = segment;
  }
  if (segment_count == 0 || !entry_executable) return ElfLoadStatus::kMalformed;

  if (!target.begin(target.context)) return ElfLoadStatus::kTargetFailure;
  for (uint32_t index = 0; index < segment_count; ++index) {
    const Segment& segment = segments[index];
    if (!target.load_segment(target.context, segment.virtual_address,
                             segment.memory_size,
                             image + segment.file_offset, segment.file_size,
                             segment.flags)) {
      target.rollback(target.context);
      return ElfLoadStatus::kTargetFailure;
    }
  }
  if (!target.commit(target.context)) {
    target.rollback(target.context);
    return ElfLoadStatus::kTargetFailure;
  }
  loaded->entry_point = entry;
  loaded->maximum_address = maximum_address;
  loaded->segment_count = segment_count;
  return ElfLoadStatus::kOk;
}

}  // namespace ooos
