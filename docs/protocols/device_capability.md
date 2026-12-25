# Device Capability (initial design)

## Authority

Drivers run at ring 3 and receive a per-device handle from the kernel. The
handle bounds PCI configuration, port I/O, MMIO register access, and DMA
operations to one assigned function and its approved resources. A driver never
gets an unrestricted physical address or bus-mastering capability.

The kernel allocates DMA pages. Each allocation is mapped into the assigned
device's IOMMU domain and into the driver's address space; freeing it removes
the device mapping before releasing the pages. The IOMMU must be enabled and
the device's translation context installed before a capability is granted. If
translation is unavailable, the device remains unavailable to ring-3 drivers.

The kernel mediates privileged configuration and register access through
bounded operations. The module owns device policy and protocol state, including
virtqueue layout and request scheduling. Interrupt completion is delivered to
the owning process through a waitable kernel event associated with the
capability.

## First implementation target

The first IOMMU target is QEMU Intel VT-d. The kernel now discovers and parses
the ACPI DMAR table through the firmware RSDP/RSDT/XSDT chain; translation is
enabled at boot with empty root tables, so all devices are denied DMA until a
per-device translated context and approved buffer mappings are installed. The
kernel scans PCI config space and finds QEMU's virtio-blk function at 00:03.0;
it has no context yet and bus mastering remains disabled.
The first device module is PCI `virtio-blk`; it consumes the existing block
protocol v1 and is launched as a ring-3 process. The QEMU test image includes an
explicit block backend and VT-d. No PCI bus-mastering capability is issued
until IOMMU translation and per-device isolation have passed boot checks.

The exact syscall numbers and wire layouts will be added with the first
capability implementation. Host tests cover table parsing, range checks,
domain setup policy, and DMA mapping bookkeeping; QEMU checks that an approved
buffer can be used and an unapproved physical address cannot.
