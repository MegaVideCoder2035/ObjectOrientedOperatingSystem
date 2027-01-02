# OOOS Architecture

OOOS is a 64-bit x86 operating system built around objects and messages. The
kernel owns protection, scheduling, memory, and message transport. Services,
filesystems, and device drivers run as ring-3 processes and implement most
system policy.

This document records the current boundaries. Wire formats and operation
details live in `docs/protocols/`.

## Source and runtime boundaries

| Directory | Responsibility |
| --- | --- |
| `kernel/` | Boot, address spaces, process lifecycle, syscalls, handles, message transport, interrupts, device capabilities, and the embedded EROFS read adapter |
| `core/` | Freestanding runtime, allocator, serialization, wire helpers, object policy, and reusable EROFS image parsing |
| `module/` | Ring-3 services and drivers, each built as an independent ELF64 image |
| `userspace/` | Native libc, startup code, and applications |
| `tests/` | Host unit tests and file-backed storage integration tests |
| `docs/protocols/` | Message schemas, ownership rules, bounds, errors, and lifetimes |

Core code has no dependency on kernel headers, privileged instructions, or
syscalls. Runtimes provide its allocator callbacks and memory provider.
Serialization returns allocator-owned buffers and documents with explicit
release operations.

## Boot and processes

GRUB loads the kernel. The kernel establishes x86-64 execution, memory,
interrupt, and process state, then reads the embedded OOOS EROFS image to load
essential modules. EROFS is the first filesystem exposed through VFS. Its
format is a compact OOOS boot-image format described in
`docs/protocols/erofs.md`.

The kernel starts services as ring-3 processes. It validates static ELF64
images, creates isolated address spaces, and provides process-local heaps,
stacks, handles, and startup data. `ProcessCreate` accepts bounded ELF bytes
from a caller and creates a ring-3 child; VFS and userspace own file lookup and
reading. Processes can also sleep through the timer syscall.

The native ABI uses process-local handles for endpoints and device
capabilities. Message bytes are explicitly encoded little-endian. Services
receive trusted sender identity from the kernel, outside the message frame.
The event dispatcher delivers private kernel events for process exit and
trusted service bindings to selected owners.

## Objects, users, and permissions

Objects have identities, fields, and containment. Persisted files and folders
are passive records: they do not create processes, threads, endpoints, or
mailboxes. Shared service code implements behavior for each object kind.

User credentials and process token sets are trusted kernel state. Child
processes inherit their parent user's identity; launch metadata carries a
private credential snapshot to authorized services. Permission tokens form a
partial order with configured weakest and strongest tokens. A request must be
allowed for both the process and its user.

File and directory grants live in each object's managed `oo.permissions`
field, and `oo.owner` is immutable. VFS checks target grants and directory
EXECUTE while resolving paths. A process with the strongest configured token,
or the object owner, may update grants through the dedicated revision-checked
operation. Ordinary field writes cannot change managed fields.

Public user and permission configuration is stored under `/configuration`.
EROFS supplies bootstrap seeds; a writable OOFS mount is the live source after
the first seed. The account database is a versioned account list, separate
from permission policy. Persisted account records contain password hashes,
never plaintext passwords.

## Services, VFS, and filesystems

Discovery is a ring-3 service. Modules register owned endpoints, and clients
resolve service names through the discovery message protocol. A service type
has one process that can serve many requests or mounts.

One ring-3 VFS process owns the global folder tree, mount table, caller
sessions, and application filesystem endpoint. It routes to one process per
filesystem type. Filesystem-local object IDs stay behind VFS; applications use
VFS-scoped identities and sender-bound open tokens. Folder and mount state is
not kept in the kernel.

Kernel-issued private bindings identify a filesystem endpoint's verified
owner and authorized protocol version. Block bindings also carry the identity
of the assigned device capability. Discovery names and endpoint numbers do
not grant device authority. VFS rejects writable OOFS ranges that overlap on
the same device, including ranges named through service aliases.

EROFS provides boot-image reads. OOFS is the native writable filesystem. A
single ring-3 OOFS process serves all OOFS volumes; it owns records, indexes,
allocation, journal recovery, and transactions. Filesystem v2 carries
mount-local IDs, revisions, and transaction IDs between VFS and drivers.

OOFS stores objects in B+ trees for objects, directory entries, extents,
allocation bitmaps, and save receipts. Large file contents and serialized
metadata use extents; small metadata is stored inline. A 4 KiB-block redo
journal admits at most 14 distinct metadata replacement images per commit.
Commit and abort receipts retain the newest 128 SaveIDs with their VFS
fingerprints and outcomes, in the same journal transaction as the result.

OOFS has bounded storage behavior: each mutation can create at most one new
bitmap group, extent records for one file must fit within one extent leaf, and
mutations exceeding the journal image budget fail intact. Writable mounts
require successful block flush support. Structural validation is implemented;
checksums and device-level power-loss qualification are separate work.

## Device drivers and DMA

Drivers run at ring 3 and access hardware only through kernel-assigned,
per-device capabilities. The kernel bounds PCI configuration, MMIO, port I/O,
and DMA operations. Device DMA pages are kernel allocated and mapped only to
the owning process and assigned IOMMU domain. The kernel validates virtqueue
memory and queue size before enabling PCI bus mastering.

The virtio-blk service owns queue policy and serves bounded geometry, read,
write, and flush requests to its trusted OOFS peer. QEMU exercises the real
VFS-to-OOFS-to-virtio path and verifies persisted data after a guest restart.

## Display, keyboard, and userspace

The VGA text service owns text-mode output. The virtual terminal handles text
requests and canonical input. A PS/2 driver reports raw Set 1 scan transitions
to the logical keyboard service; the keyboard service loads the basic QWERTY
layout through VFS and publishes translated events. The kernel routes IRQ1 but
does not interpret keys or layouts.

The static userspace library includes allocator-backed C runtime functions,
file descriptors, streams, directory iteration, file metadata, terminal I/O,
transaction helpers, and process creation. Its file metadata exposes fixed-
width file identity and mount instance fields that can map to POSIX or Windows
compatibility structures. Applications are native ELF64 programs.

## OOSH (planned)

The [Object Oriented Shell](../docs/oosh.md) is a ring-3 application in
`userspace/`. Its REPL and script runner share an interpreter. The OOSH
standard library implements commands over typed values, VTerm, VFS object
operations and native messages. Scripts run with the shell's credentials.
Services enforce access even when a script skips the library wrappers.

Each interpreter loads one system-wide, superuser-managed library source
into private memory. Interactive sessions load the user's profile by default.
Scripts opt in. Hygienic macros expand before evaluation. Pipelines pass
typed results between commands. Only unresolved command names trigger
executable search along the configured path.

## Build and evidence

The repository uses Make, the checked-out LLVM/LLD toolchain, GRUB, and QEMU.
`make test` runs host tests; `make check` builds modules and exercises the
kernel and persistent storage in QEMU. `make demo-check` validates a disk ELF
console application, and `make keyboard-input-check` exercises canonical
keyboard input through a disk-loaded application.

The kernel remains the protection and mechanism layer. Keep filesystem,
keyboard, display, and device policy in ring-3 modules. Put shared algorithms
in `core/`, application and library source in `userspace/`, and keep each
cross-process contract explicit in `docs/protocols/`.
