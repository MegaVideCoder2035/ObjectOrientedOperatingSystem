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

int ParseDirectDeviceScope() {
  std::vector<uint8_t> image = DmarImage();
  image.resize(72, 0);
  ooos::wire::Write32(image.data() + 4, image.size());
  ooos::wire::Write16(image.data() + 50, 24);
  image[52] = 0;
  image[64] = 1;
  image[65] = 8;
  image[69] = 0;
  image[70] = 3;
  image[71] = 0;
  FixChecksum(&image, 0, image.size(), 9);

  ooos::DmarInfo info{};
  OOOS_CHECK(ooos::ParseDmarTable(image.data(), image.size(), &info) ==
             ooos::DmarParseStatus::kOk);
  OOOS_CHECK(info.unit_count == 1);
  OOOS_CHECK(info.units[0].scope_count == 1);
  OOOS_CHECK(info.scopes[0].type == 1);
  OOOS_CHECK(info.scopes[0].start_bus == 0);
  OOOS_CHECK(info.scopes[0].device == 3);
  OOOS_CHECK(info.scopes[0].function == 0);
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
  OOOS_CHECK(decoded.iotlb_register_offset_units == 0);
  OOOS_CHECK(!ooos::DecodeVtdCapabilities(0, capability, extended, &decoded));
  OOOS_CHECK(!ooos::DecodeVtdCapabilities(0x10, 1, extended, &decoded));
  return 0;
}

struct VtdTestPages {
  uint64_t physical[8]{};
  uint64_t entries[8][512]{};
  uint32_t count = 0;
};

uint64_t AllocateVtdPage(void* context) {
  auto* pages = static_cast<VtdTestPages*>(context);
  if (pages->count == 8) return 0;
  const uint32_t index = pages->count++;
  pages->physical[index] = 0x400000 + static_cast<uint64_t>(index) * 4096;
  for (uint32_t entry = 0; entry < 512; ++entry) {
    pages->entries[index][entry] = 0;
  }
  return pages->physical[index];
}

uint64_t* VtdPageEntries(void* context, uint64_t physical_address) {
  auto* pages = static_cast<VtdTestPages*>(context);
  for (uint32_t index = 0; index < pages->count; ++index) {
    if (pages->physical[index] == physical_address) {
      return pages->entries[index];
    }
  }
  return nullptr;
}

int BuildLegacyContextEntries() {
  uint64_t low = 0;
  uint64_t high = 1;
  OOOS_CHECK(ooos::BuildVtdRootEntry(0x200000, &low, &high));
  OOOS_CHECK(low == 0x200001 && high == 0);
  OOOS_CHECK(ooos::BuildVtdContextEntry(0x300000, 1, 1, &low, &high));
  OOOS_CHECK(low == 0x300001 && high == 0x101);
  OOOS_CHECK(!ooos::BuildVtdRootEntry(0x200001, &low, &high));
  OOOS_CHECK(!ooos::BuildVtdContextEntry(0x300000, 0, 1, &low, &high));
  OOOS_CHECK(!ooos::BuildVtdContextEntry(0x300000, 1, 2, &low, &high));
  return 0;
}

int MapApprovedVtdPages() {
  VtdTestPages pages{};
  const ooos::VtdPageMemory memory{&pages, AllocateVtdPage, VtdPageEntries};
  const uint64_t root = AllocateVtdPage(&pages);
  constexpr uint64_t kIova = 0x12345000;
  constexpr uint64_t kPhysical = 0x9000;
  OOOS_CHECK(ooos::MapVtdSecondLevelPage(memory, root, kIova, kPhysical,
                                         ooos::kVtdDmaReadWrite) ==
             ooos::VtdMapStatus::kOk);
  uint64_t* top = VtdPageEntries(&pages, root);
  const uint64_t pdpt_address = top[(kIova >> 30) & 0x1FF] &
                                0x000FFFFFFFFFF000ULL;
  uint64_t* pdpt = VtdPageEntries(&pages, pdpt_address);
  const uint64_t pd_address = pdpt[(kIova >> 21) & 0x1FF] &
                              0x000FFFFFFFFFF000ULL;
  uint64_t* pd = VtdPageEntries(&pages, pd_address);
  OOOS_CHECK(pd[(kIova >> 12) & 0x1FF] == (kPhysical | 3));
  OOOS_CHECK(ooos::MapVtdSecondLevelPage(memory, root, kIova, kPhysical,
                                         ooos::kVtdDmaRead) ==
             ooos::VtdMapStatus::kAlreadyMapped);
  OOOS_CHECK(ooos::MapVtdSecondLevelPage(memory, root, 1ULL << 39, kPhysical,
                                         ooos::kVtdDmaRead) ==
             ooos::VtdMapStatus::kOutOfRange);
  OOOS_CHECK(ooos::MapVtdSecondLevelPage(memory, root, kIova, kPhysical + 1,
                                         ooos::kVtdDmaRead) ==
             ooos::VtdMapStatus::kInvalidArgument);
  OOOS_CHECK(ooos::MapVtdSecondLevelPage(memory, root, kIova, kPhysical, 0) ==
             ooos::VtdMapStatus::kInvalidArgument);
  OOOS_CHECK(ooos::UnmapVtdSecondLevelPage(memory, root, kIova) ==
             ooos::VtdMapStatus::kOk);
  OOOS_CHECK(pd[(kIova >> 12) & 0x1FF] == 0);
  OOOS_CHECK(ooos::UnmapVtdSecondLevelPage(memory, root, kIova) ==
             ooos::VtdMapStatus::kNotMapped);
  OOOS_CHECK(ooos::UnmapVtdSecondLevelPage(memory, root, kIova + 1) ==
             ooos::VtdMapStatus::kInvalidArgument);
  OOOS_CHECK(ooos::UnmapVtdSecondLevelPage(memory, root, 1ULL << 39) ==
             ooos::VtdMapStatus::kOutOfRange);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"iommu.parse_valid_remapping_unit", ParseValidRemappingUnit},
      {"iommu.reject_bad_length_checksum_unit", RejectBadLengthChecksumAndUnit},
      {"iommu.parse_direct_device_scope", ParseDirectDeviceScope},
      {"iommu.reject_unsupported_and_invalid", RejectUnsupportedAndInvalidArguments},
      {"iommu.discover_dmar_through_acpi_roots", DiscoverDmarThroughAcpiRoots},
      {"iommu.decode_vtd_capabilities", DecodeVtdCapabilities},
      {"iommu.build_legacy_context_entries", BuildLegacyContextEntries},
      {"iommu.map_approved_pages", MapApprovedVtdPages},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
