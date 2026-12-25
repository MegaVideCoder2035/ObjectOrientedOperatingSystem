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

The kernel assigns a device capability when it launches the driver and places
it in the process's ordered initial handle list. Device handles are opaque,
process-scoped entries and cannot be used by endpoint syscalls. The launch
handoff is implemented. Syscalls 12 and 13 define one-page allocation and
release: the driver supplies an aligned user virtual address, and the kernel
returns only an IOVA. Dispatch validates the device handle, alignment, and
output pointer. The QEMU ABI smoke exercises the real kernel callbacks,
including process and device mapping plus release. PCI config reads are also
available through the handle, bounded to aligned 1, 2, or 4-byte reads within
that assigned function's 256-byte config space. The smoke reads its vendor and
device IDs. PCI writes and MMIO operations are not connected yet.

Before granting MMIO access, boot disables I/O/memory decode and bus mastering,
probes the target's memory BAR sizes, restores the BARs, and restores the
command register with bus mastering off. The QEMU check verifies two BAR sizes
and restored configuration. The kernel now parses virtio's common, notify,
ISR, and device capability windows and requires each to fit inside a probed
memory BAR. MMIO access through those validated windows is the next step.

## First implementation target

The first IOMMU target is QEMU Intel VT-d. The kernel discovers and parses the
ACPI DMAR table through the firmware RSDP/RSDT/XSDT chain, including bounded
device scopes. Translation starts with empty root tables. Boot finds QEMU's
virtio-blk function at 00:03.0, matches its direct endpoint scope, installs a
per-device context, and maps one kernel-allocated page at IOVA 0x100000. The
page is not exposed to a driver process and bus mastering remains disabled;
this is a hardware setup check, not yet a usable driver capability.
The first device module is PCI `virtio-blk`; it consumes the existing block
protocol v1 and is launched as a ring-3 process. The QEMU test image includes an
explicit block backend and VT-d. No PCI bus-mastering capability is issued
until IOMMU translation and per-device isolation have passed boot checks.

The exact syscall numbers and wire layouts will be added with the first
capability implementation. Host tests cover table parsing, direct endpoint
scopes, range checks, and DMA mapping. QEMU currently confirms context setup
and one kernel-approved mapping; testing driver-visible approved and denied
buffers remains future work.
