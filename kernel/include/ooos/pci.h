#ifndef OOOS_KERNEL_PCI_H_
#define OOOS_KERNEL_PCI_H_

#include <stdint.h>

namespace ooos {

struct PciDeviceInfo {
  uint8_t bus;
  uint8_t device;
  uint8_t function;
  uint8_t header_type;
  uint8_t programming_interface;
  uint8_t subclass;
  uint8_t base_class;
  uint16_t vendor_id;
  uint16_t device_id;
};

struct PciMemoryBar {
  uint64_t base;
  uint64_t size;
  bool address_64_bit;
};

struct VirtioPciRegion {
  uint8_t config_type;
  uint8_t bar_index;
  uint32_t offset;
  uint32_t length;
  uint32_t notify_multiplier;
};

using PciConfigRead = bool (*)(void* context, uint8_t bus, uint8_t device,
                               uint8_t function, uint8_t offset,
                               uint32_t* value);

enum class PciScanStatus : uint8_t {
  kOk,
  kInvalidArgument,
  kCapacityExceeded,
  kConfigReadFailed,
};

// Scans conventional PCI configuration space. `devices` is filled in
// bus/device/function order up to the caller-provided fixed capacity.
PciScanStatus ScanPciDevices(PciConfigRead read_config, void* context,
                             PciDeviceInfo* devices, uint32_t capacity,
                             uint32_t* device_count);

// Decodes a memory BAR and the mask returned by an all-ones sizing probe.
// Rejects I/O BARs, unsupported encodings, zero/non-power-of-two sizes, and
// base addresses that are not aligned to the decoded size.
bool DecodePciMemoryBar(uint32_t original_low, uint32_t original_high,
                        uint32_t mask_low, uint32_t mask_high,
                        PciMemoryBar* bar);

enum class VirtioPciStatus : uint8_t {
  kOk,
  kInvalidArgument,
  kConfigReadFailed,
  kMalformed,
  kBarOutOfRange,
  kCapacityExceeded,
  kUnsupported,
};

// Parses virtio PCI vendor capabilities and verifies each standard MMIO
// window against a kernel-probed memory BAR size. Requires one common,
// notify, ISR, and device window.
VirtioPciStatus ParseVirtioPciRegions(PciConfigRead read_config, void* context,
                                      const PciDeviceInfo& device,
                                      const PciMemoryBar* bars,
                                      uint32_t bar_count,
                                      VirtioPciRegion* regions,
                                      uint32_t capacity,
                                      uint32_t* region_count);

}  // namespace ooos

#endif  // OOOS_KERNEL_PCI_H_
