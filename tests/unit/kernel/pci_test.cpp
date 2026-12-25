#include <cstdint>

#include "ooos/pci.h"
#include "test_harness.h"

namespace {

struct FakeFunction {
  uint8_t bus;
  uint8_t device;
  uint8_t function;
  uint32_t identity;
  uint32_t class_revision;
  uint32_t header;
};

struct FakeConfig {
  FakeFunction functions[3];
  uint32_t count;
};

bool ReadConfig(void* context, uint8_t bus, uint8_t device, uint8_t function,
                uint8_t offset, uint32_t* value) {
  auto* config = static_cast<FakeConfig*>(context);
  for (uint32_t index = 0; index < config->count; ++index) {
    const FakeFunction& entry = config->functions[index];
    if (entry.bus != bus || entry.device != device ||
        entry.function != function) {
      continue;
    }
    if (offset == 0) *value = entry.identity;
    else if (offset == 8) *value = entry.class_revision;
    else if (offset == 12) *value = entry.header;
    else return false;
    return true;
  }
  *value = 0xFFFFFFFF;
  return true;
}

int ScanSingleAndMultifunctionDevices() {
  FakeConfig config{{
      {0, 1, 0, 0x10011AF4, 0x01000001, 0x00800000},
      {0, 1, 2, 0x20011AF4, 0x02000001, 0x00000000},
      {2, 4, 0, 0x12348086, 0x06040001, 0x00000000},
  }, 3};
  ooos::PciDeviceInfo devices[4]{};
  uint32_t count = 0;
  OOOS_CHECK(ooos::ScanPciDevices(ReadConfig, &config, devices, 4, &count) ==
             ooos::PciScanStatus::kOk);
  OOOS_CHECK(count == 3);
  OOOS_CHECK(devices[0].bus == 0 && devices[0].device == 1 &&
             devices[0].function == 0);
  OOOS_CHECK(devices[0].vendor_id == 0x1AF4 &&
             devices[0].device_id == 0x1001);
  OOOS_CHECK(devices[0].header_type == 0x80);
  OOOS_CHECK(devices[1].function == 2 && devices[1].device_id == 0x2001);
  OOOS_CHECK(devices[2].bus == 2 && devices[2].base_class == 0x06 &&
             devices[2].subclass == 0x04);
  return 0;
}

int RejectInvalidOutputAndCapacity() {
  FakeConfig config{{{0, 0, 0, 0x12348086, 0, 0}}, 1};
  ooos::PciDeviceInfo devices[1]{};
  uint32_t count = 0;
  OOOS_CHECK(ooos::ScanPciDevices(ReadConfig, &config, devices, 1, &count) ==
             ooos::PciScanStatus::kOk);
  OOOS_CHECK(count == 1);
  config.functions[1] = {0, 1, 0, 0x12348086, 0, 0};
  config.count = 2;
  OOOS_CHECK(ooos::ScanPciDevices(ReadConfig, &config, devices, 1, &count) ==
             ooos::PciScanStatus::kCapacityExceeded);
  OOOS_CHECK(ooos::ScanPciDevices(nullptr, &config, devices, 1, &count) ==
             ooos::PciScanStatus::kInvalidArgument);
  return 0;
}

int DecodeMemoryBars() {
  ooos::PciMemoryBar bar{};
  OOOS_CHECK(ooos::DecodePciMemoryBar(0xF0000000, 0, 0xFFF00000, 0, &bar));
  OOOS_CHECK(bar.base == 0xF0000000 && bar.size == 0x100000);
  OOOS_CHECK(!bar.address_64_bit);
  OOOS_CHECK(ooos::DecodePciMemoryBar(0x0000000C, 0x00000012,
                                     0xFFFFF00C, 0xFFFFFFFF, &bar));
  OOOS_CHECK(bar.base == 0x0000001200000000ULL);
  OOOS_CHECK(bar.size == 0x1000 && bar.address_64_bit);
  OOOS_CHECK(!ooos::DecodePciMemoryBar(0x00000001, 0, 0xFFFFFF01, 0, &bar));
  OOOS_CHECK(!ooos::DecodePciMemoryBar(0x00000004, 0, 0xFFFFF004, 0, &bar));
  OOOS_CHECK(!ooos::DecodePciMemoryBar(0x00000000, 0, 0x00000000, 0, &bar));
  OOOS_CHECK(!ooos::DecodePciMemoryBar(0xF0000000, 0, 0xFFF00000, 0,
                                     nullptr));
  return 0;
}

struct PciConfigImage {
  uint32_t dwords[64];
};

bool ReadImage(void* context, uint8_t bus, uint8_t device, uint8_t function,
               uint8_t offset, uint32_t* value) {
  if (bus != 0 || device != 3 || function != 0 || offset > 252 ||
      (offset & 3u) != 0 || value == nullptr) {
    return false;
  }
  *value = static_cast<PciConfigImage*>(context)->dwords[offset / 4];
  return true;
}

void SetVirtioCapability(PciConfigImage* image, uint8_t pointer,
                         uint8_t next, uint8_t length, uint8_t type,
                         uint8_t bar, uint32_t offset, uint32_t region_length,
                         uint32_t notify_multiplier = 0) {
  image->dwords[pointer / 4] = 0x09u | (static_cast<uint32_t>(next) << 8) |
                              (static_cast<uint32_t>(length) << 16) |
                              (static_cast<uint32_t>(type) << 24);
  image->dwords[pointer / 4 + 1] = bar;
  image->dwords[pointer / 4 + 2] = offset;
  image->dwords[pointer / 4 + 3] = region_length;
  if (length >= 20) image->dwords[pointer / 4 + 4] = notify_multiplier;
}

PciConfigImage ValidVirtioCapabilities() {
  PciConfigImage image{};
  image.dwords[4 / 4] = 1u << 20;
  image.dwords[0x34 / 4] = 0x40;
  SetVirtioCapability(&image, 0x40, 0x50, 16, 1, 1, 0x000, 0x038);
  SetVirtioCapability(&image, 0x50, 0x68, 20, 2, 4, 0x000, 0x100, 4);
  SetVirtioCapability(&image, 0x68, 0x80, 16, 3, 1, 0x100, 1);
  SetVirtioCapability(&image, 0x80, 0, 16, 4, 1, 0x200, 0x100);
  return image;
}

int ParseAndBoundVirtioCapabilityWindows() {
  const ooos::PciDeviceInfo device{0, 3, 0, 0, 0, 0, 2, 0x1AF4, 0x1042};
  ooos::PciMemoryBar bars[6]{};
  bars[1] = ooos::PciMemoryBar{0xF0000000, 0x1000, false};
  bars[4] = ooos::PciMemoryBar{0xE0000000, 0x4000, false};
  ooos::VirtioPciRegion regions[4]{};
  uint32_t count = 0;
  PciConfigImage image = ValidVirtioCapabilities();
  OOOS_CHECK(ooos::ParseVirtioPciRegions(ReadImage, &image, device, bars, 6,
                                         regions, 4, &count) ==
             ooos::VirtioPciStatus::kOk);
  OOOS_CHECK(count == 4);
  OOOS_CHECK(regions[0].config_type == 1 && regions[0].bar_index == 1 &&
             regions[0].length == 0x38);
  OOOS_CHECK(regions[1].config_type == 2 && regions[1].bar_index == 4 &&
             regions[1].notify_multiplier == 4);

  image = ValidVirtioCapabilities();
  image.dwords[0x40 / 4] = 0x09u | (0x40u << 8) | (16u << 16) | (1u << 24);
  OOOS_CHECK(ooos::ParseVirtioPciRegions(ReadImage, &image, device, bars, 6,
                                         regions, 4, &count) ==
             ooos::VirtioPciStatus::kMalformed);

  image = ValidVirtioCapabilities();
  image.dwords[0x40 / 4 + 2] = 0xFF0;
  image.dwords[0x40 / 4 + 3] = 0x20;
  OOOS_CHECK(ooos::ParseVirtioPciRegions(ReadImage, &image, device, bars, 6,
                                         regions, 4, &count) ==
             ooos::VirtioPciStatus::kBarOutOfRange);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"pci.scan_single_and_multifunction", ScanSingleAndMultifunctionDevices},
      {"pci.reject_invalid_and_capacity", RejectInvalidOutputAndCapacity},
      {"pci.decode_memory_bars", DecodeMemoryBars},
      {"pci.parse_bounded_virtio_regions",
       ParseAndBoundVirtioCapabilityWindows},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
