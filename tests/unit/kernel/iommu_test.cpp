#include <cstdint>
#include <cstring>
#include <vector>

#include "ooos/iommu.h"
#include "ooos/wire.h"
#include "test_harness.h"

namespace {

bool ReadMemory(void* context, uint64_t address, uint8_t* output,
                uint32_t length) {
  const auto& memory = *static_cast<const std::vector<uint8_t>*>(context);
  if (address > memory.size() || length > memory.size() - address) return false;
  std::memcpy(output, memory.data() + address, length);
  return true;
}

void FixChecksum(std::vector<uint8_t>* memory, uint32_t address,
                 uint32_t length, uint32_t checksum_offset) {
  (*memory)[address + checksum_offset] = 0;
  uint8_t sum = 0;
  for (uint32_t index = 0; index < length; ++index) {
    sum = static_cast<uint8_t>(sum + (*memory)[address + index]);
  }
  (*memory)[address + checksum_offset] = static_cast<uint8_t>(0 - sum);
}

std::vector<uint8_t> DmarImage() {
  std::vector<uint8_t> image(64, 0);
  image[0] = 'D';
  image[1] = 'M';
  image[2] = 'A';
  image[3] = 'R';
  ooos::wire::Write32(image.data() + 4, image.size());
  image[36] = 0x2F;
  image[37] = 0;
  ooos::wire::Write16(image.data() + 48, 0);
  ooos::wire::Write16(image.data() + 50, 16);
  image[52] = 1;
  ooos::wire::Write16(image.data() + 54, 2);
  ooos::wire::Write64(image.data() + 56, 0xFED90000);
  uint8_t sum = 0;
  for (uint8_t byte : image) sum = static_cast<uint8_t>(sum + byte);
  image[9] = static_cast<uint8_t>(0 - sum);
  return image;
}

int ParseValidRemappingUnit() {
  const std::vector<uint8_t> image = DmarImage();
  ooos::DmarInfo info{};
  OOOS_CHECK(ooos::ParseDmarTable(image.data(), image.size(), &info) ==
             ooos::DmarParseStatus::kOk);
  OOOS_CHECK(info.host_address_width == 0x2F);
  OOOS_CHECK(info.unit_count == 1);
  OOOS_CHECK(info.units[0].register_base == 0xFED90000);
  OOOS_CHECK(info.units[0].segment == 2);
  OOOS_CHECK(info.units[0].include_all_devices);
  return 0;
}

int RejectBadLengthChecksumAndUnit() {
  ooos::DmarInfo info{};
  std::vector<uint8_t> image = DmarImage();
  OOOS_CHECK(ooos::ParseDmarTable(image.data(), 63, &info) ==
             ooos::DmarParseStatus::kMalformed);
  image[63] ^= 1;
  OOOS_CHECK(ooos::ParseDmarTable(image.data(), image.size(), &info) ==
             ooos::DmarParseStatus::kMalformed);
  image = DmarImage();
  ooos::wire::Write16(image.data() + 50, 15);
  uint8_t sum = 0;
  image[9] = 0;
  for (uint8_t byte : image) sum = static_cast<uint8_t>(sum + byte);
  image[9] = static_cast<uint8_t>(0 - sum);
  OOOS_CHECK(ooos::ParseDmarTable(image.data(), image.size(), &info) ==
             ooos::DmarParseStatus::kMalformed);
  return 0;
}

int RejectUnsupportedAndInvalidArguments() {
  std::vector<uint8_t> image = DmarImage();
  ooos::DmarInfo info{};
  image[36] = 64;
  image[9] = 0;
  uint8_t sum = 0;
  for (uint8_t byte : image) sum = static_cast<uint8_t>(sum + byte);
  image[9] = static_cast<uint8_t>(0 - sum);
  OOOS_CHECK(ooos::ParseDmarTable(image.data(), image.size(), &info) ==
             ooos::DmarParseStatus::kUnsupported);
  OOOS_CHECK(ooos::ParseDmarTable(nullptr, image.size(), &info) ==
             ooos::DmarParseStatus::kInvalidArgument);
  OOOS_CHECK(ooos::ParseDmarTable(image.data(), image.size(), nullptr) ==
             ooos::DmarParseStatus::kInvalidArgument);
  return 0;
}

int DiscoverDmarThroughAcpiRoots() {
  constexpr uint32_t kRsdpAddress = 0xE0000;
  constexpr uint32_t kXsdtAddress = 0x1000;
  constexpr uint32_t kDmarAddress = 0x2000;
  std::vector<uint8_t> memory(1024 * 1024, 0);
  uint8_t* dmar = memory.data() + kDmarAddress;
  std::vector<uint8_t> image = DmarImage();
  std::memcpy(dmar, image.data(), image.size());

  uint8_t* xsdt = memory.data() + kXsdtAddress;
  std::memcpy(xsdt, "XSDT", 4);
  ooos::wire::Write32(xsdt + 4, 44);
  ooos::wire::Write64(xsdt + 36, kDmarAddress);
  FixChecksum(&memory, kXsdtAddress, 44, 9);

  uint8_t* rsdp = memory.data() + kRsdpAddress;
  std::memcpy(rsdp, "RSD PTR ", 8);
  rsdp[15] = 2;
  ooos::wire::Write32(rsdp + 20, 36);
  ooos::wire::Write64(rsdp + 24, kXsdtAddress);
  FixChecksum(&memory, kRsdpAddress, 20, 8);
  FixChecksum(&memory, kRsdpAddress, 36, 32);

  uint8_t scratch[128]{};
  ooos::DmarInfo info{};
  OOOS_CHECK(ooos::DiscoverDmarTable(ReadMemory, &memory, scratch,
                                     sizeof(scratch), &info) ==
             ooos::DmarParseStatus::kOk);
  OOOS_CHECK(info.unit_count == 1);
  OOOS_CHECK(info.units[0].register_base == 0xFED90000);
  return 0;
}

int DecodeVtdCapabilities() {
  ooos::VtdCapabilities decoded{};
  const uint64_t capability = 0x2FULL << 16 | (1ULL << 8) | (1ULL << 9) |
                              (1ULL << 10) | 7;
  const uint64_t extended = (1ULL << 1) | (1ULL << 6);
  OOOS_CHECK(ooos::DecodeVtdCapabilities(0x10, capability, extended,
                                         &decoded));
  OOOS_CHECK(decoded.version_major == 1);
  OOOS_CHECK(decoded.version_minor == 0);
  OOOS_CHECK(decoded.max_guest_address_width == 0x2F);
  OOOS_CHECK(decoded.domain_count_exponent == 7);
  OOOS_CHECK(decoded.supports_39_bit_addressing);
  OOOS_CHECK(decoded.supports_48_bit_addressing);
  OOOS_CHECK(decoded.supports_queued_invalidation);
  OOOS_CHECK(decoded.supports_pass_through);
  OOOS_CHECK(!ooos::DecodeVtdCapabilities(0, capability, extended, &decoded));
  OOOS_CHECK(!ooos::DecodeVtdCapabilities(0x10, 1, extended, &decoded));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"iommu.parse_valid_remapping_unit", ParseValidRemappingUnit},
      {"iommu.reject_bad_length_checksum_unit", RejectBadLengthChecksumAndUnit},
      {"iommu.reject_unsupported_and_invalid", RejectUnsupportedAndInvalidArguments},
      {"iommu.discover_dmar_through_acpi_roots", DiscoverDmarThroughAcpiRoots},
      {"iommu.decode_vtd_capabilities", DecodeVtdCapabilities},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
