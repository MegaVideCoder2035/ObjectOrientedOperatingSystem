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

}  // namespace

int main() {
  const TestCase tests[] = {
      {"pci.scan_single_and_multifunction", ScanSingleAndMultifunctionDevices},
      {"pci.reject_invalid_and_capacity", RejectInvalidOutputAndCapacity},
      {"pci.decode_memory_bars", DecodeMemoryBars},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
