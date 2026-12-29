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

Legacy device ports use the same per-process handle boundary. Syscalls 23 and
24 dispatch byte or word-sized port requests through the assigned capability's
adapter. The initial PS/2 adapter permits byte reads and writes only at ports
`0x60` and `0x64`; it does not grant general user I/O privilege. PS/2 IRQ1
delivery is still future work, so the current boundary can be exercised before
the driver is launched but cannot yet provide live input.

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
device IDs. Syscalls 15 and 16 read or write a 1, 2, or 4-byte value in one of
the capability's common, notify, ISR, or device regions. The kernel accepts
only validated region types, checks the offset plus width against the parsed
capability length and probed BAR, and rejects misaligned accesses. Reads write
a u32 result to a validated writable user address. Device register pages are
mapped with write-through and cache-disable flags. The ring-3 `virtio-blk`
service first confirms that invalid queue setup is rejected. The kernel
verifies that each descriptor, available, and used ring fits within the
driver's approved DMA allocations when it intercepts a write of 1 to the
virtio common-config `queue_enable` field. It validates a nonzero power-of-two
queue size up to 256 entries, queue index, required ring alignment, overflow,
and the full byte range for the descriptor, available, and used rings. A range
must be covered by active DMA mappings owned by the calling process and device
capability, and the three ranges must not overlap. Invalid queue-enable writes
are not forwarded to the device. The smoke confirms that bus-master enable is
denied before queue validation and that the PCI command bit remains clear. It
then configures an eight-entry split queue from three approved pages and
enables bus mastering. The driver reads capacity from the virtio device config,
registers its block endpoint, and answers bounded geometry, read, write, and
flush requests. Each request uses a descriptor chain and validates the
used-ring completion. The QEMU smoke writes one sector, verifies the full
readback, and requests a flush (accepting an explicit unsupported result when
the device lacks it).

Syscall 17 changes only bit 2 (bus master) in the assigned PCI function's
command register. Enable requires a validated queue owned by the calling
process and capability. The driver must disable its queue before disabling bus
mastering. The kernel rejects DMA-page frees while bus mastering is enabled;
on process exit it disables bus mastering and releases pages after a recorded
queue disable. If the process exits with a queue active, the pages and IOMMU
mappings stay reserved until a safe stop path is available.

Before granting MMIO access, boot disables I/O/memory decode and bus mastering,
probes the target's memory BAR sizes, restores the BARs, and restores the
command register with bus mastering off. The QEMU check verifies two BAR sizes
and restored configuration. The kernel now parses virtio's common, notify,
ISR, and device capability windows and requires each to fit inside a probed
memory BAR. MMIO operations use only those validated windows.

## First implementation target

The first IOMMU target is QEMU Intel VT-d. The kernel discovers and parses the
ACPI DMAR table through the firmware RSDP/RSDT/XSDT chain, including bounded
device scopes. Translation starts with empty root tables. Boot finds QEMU's
virtio-blk function at 00:03.0, matches its direct endpoint scope, installs a
per-device context, and maps one kernel-allocated page at IOVA 0x100000. The
per-device context is the basis for a driver capability. At boot the kernel
launches the ring-3 PCI `virtio-blk` module with its process-scoped handle only
after IOMMU translation and per-device isolation pass. The QEMU test image
includes an explicit block backend and VT-d.

The syscall numbers and register layouts are defined in
`native_message_abi.md`. Host tests cover table parsing, direct endpoint
scopes, range checks, and syscall dispatch. QEMU confirms context setup,
driver-visible approved DMA allocation/release, PCI config reads, bounded MMIO,
rejection of unowned queue rings, and an active split queue with bus mastering
gated by its DMA ranges. The QEMU smoke discovers the service and checks block
geometry, data transfer, and flush behavior. Hardware error injection and
recovery under real device failure remain future work.
