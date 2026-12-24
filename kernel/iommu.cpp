#include "ooos/iommu.h"

#include "ooos/wire.h"

namespace ooos {
namespace {

constexpr uint32_t kAcpiHeaderBytes = 36;
constexpr uint32_t kDmarHeaderBytes = 12;
constexpr uint32_t kDmarMinimumBytes = kAcpiHeaderBytes + kDmarHeaderBytes;
constexpr uint16_t kDrhdStructure = 0;
constexpr uint32_t kDrhdBytes = 16;
constexpr uint64_t kPageMask = 0xFFF;

bool SignatureIsDmar(const uint8_t* bytes) {
  return bytes[0] == 'D' && bytes[1] == 'M' && bytes[2] == 'A' &&
         bytes[3] == 'R';
}

bool ChecksumValid(const uint8_t* bytes, uint32_t length) {
  uint8_t sum = 0;
  for (uint32_t index = 0; index < length; ++index) {
    sum = static_cast<uint8_t>(sum + bytes[index]);
  }
  return sum == 0;
}

}  // namespace

DmarParseStatus ParseDmarTable(const uint8_t* bytes, uint32_t available_bytes,
                               DmarInfo* info) {
  if (bytes == nullptr || info == nullptr) {
    return DmarParseStatus::kInvalidArgument;
  }
  if (available_bytes < kDmarMinimumBytes || !SignatureIsDmar(bytes)) {
    return DmarParseStatus::kMalformed;
  }
  const uint32_t table_bytes = wire::Read32(bytes + 4);
  if (table_bytes < kDmarMinimumBytes || table_bytes > available_bytes ||
      !ChecksumValid(bytes, table_bytes)) {
    return DmarParseStatus::kMalformed;
  }

  DmarInfo parsed{};
  parsed.host_address_width = bytes[kAcpiHeaderBytes];
  parsed.flags = bytes[kAcpiHeaderBytes + 1];
  if (parsed.host_address_width > 63) return DmarParseStatus::kUnsupported;

  uint32_t offset = kDmarMinimumBytes;
  while (offset < table_bytes) {
    if (table_bytes - offset < 4) return DmarParseStatus::kMalformed;
    const uint16_t type = wire::Read16(bytes + offset);
    const uint16_t structure_bytes = wire::Read16(bytes + offset + 2);
    if (structure_bytes < 4 || structure_bytes > table_bytes - offset) {
      return DmarParseStatus::kMalformed;
    }
    if (type == kDrhdStructure) {
      if (structure_bytes < kDrhdBytes) return DmarParseStatus::kMalformed;
      if (parsed.unit_count == kMaximumDmarUnits) {
        return DmarParseStatus::kUnsupported;
      }
      const uint8_t* drhd = bytes + offset;
      const uint64_t register_base = wire::Read64(drhd + 8);
      if (register_base == 0 || (register_base & kPageMask) != 0) {
        return DmarParseStatus::kMalformed;
      }
      parsed.units[parsed.unit_count++] = DmarUnit{
          register_base, wire::Read16(drhd + 6), (drhd[4] & 1u) != 0};
    }
    offset += structure_bytes;
  }
  if (parsed.unit_count == 0) return DmarParseStatus::kUnsupported;
  *info = parsed;
  return DmarParseStatus::kOk;
}

}  // namespace ooos
