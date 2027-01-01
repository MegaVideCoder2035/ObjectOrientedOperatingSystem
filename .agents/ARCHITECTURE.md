# OOOS Architecture

## Purpose and status

OOOS is a 64-bit x86 operating system built around objects that communicate by
messages. The kernel provides protection, scheduling, memory management, and a
small message-oriented native API. Most operating-system policy belongs in
processes, including device drivers, filesystems, the VFS, and window manager.

This document describes the intended architecture and marks implemented
prototype boundaries. The current repository is a bootable freestanding C++20
kernel with GRUB/Multiboot boot, CPU exception dispatch, physical and virtual
memory management, ring-3 processes, handle-based message endpoints, bounded
serialization, versioned service protocols, a ring-3 VFS, ring-3 filesystem
and device services, a bounded EROFS reader, and a host EROFS image builder.
The kernel embeds EROFS for boot modules. A bounded ELF64 module loader and
module entry ABI are implemented. QEMU smoke covers discovery, VFS mount and
path reads, and VFS/OOFS-backed virtio-blk I/O. General module process
supervision is not yet wired into boot.

## Architectural boundaries

### Hardware and boot

The initial target is x86-64 under GRUB and QEMU. The boot assembly establishes
the CPU state required by the kernel entry point and passes boot information to
the kernel. Kernel initialization validates that information, initializes
serial diagnostics, memory management, interrupt handling, and the scheduler,
then creates the root kernel process and initial system processes.

Hardware-specific code is isolated behind kernel interfaces. Every device
driver is a separately built kernel module under `module/`, delivered as an
ELF or PE executable and loaded as a ring-3 process. Drivers own a device or
coherent device class. The kernel grants per-device capability handles, and
drivers request only the privileged operations allowed by those handles while
exchanging messages with clients.
Driver code is not integrated into the kernel implementation. Early boot may
use only minimum hardware setup and must hand off to module drivers.

The first hardware path uses a per-device capability with bounded PCI
configuration, port/MMIO access, and DMA operations. DMA pages are allocated by
the kernel and mapped only into that device's IOMMU domain; modules never
receive arbitrary physical DMA authority. QEMU Intel VT-d is the first IOMMU
target. A ring-3 virtio-blk module owns virtqueue policy and accepts block
requests only from its kernel-selected OOFS peer. OOFS serves VFS through the
filesystem protocol. Until IOMMU translation is active, no bus-mastering
device capability may be granted.

The process handle table can carry opaque kernel-assigned device capabilities
alongside endpoint handles. The launcher writes both kinds into the existing
ordered startup handle list; endpoint operations reject a device handle. The
kernel passes the QEMU capability to the dedicated ring-3
`module/services/virtio_blk.cpp` process. The driver allocates kernel-owned DMA
pages for its split queue, configures the queue, reads device capacity, and
registers a `virtio-blk` endpoint through discovery. It serves bounded block
geometry, read, write, and flush requests to OOFS and denies direct client
requests. QEMU verifies direct denial and exercises block I/O through the
VFS/OOFS persistence path. Syscall 14 reads aligned values only from the
assigned function's PCI configuration
space; syscalls 15 and 16 read and write aligned 1, 2, or 4-byte values in the
validated virtio capability regions. The kernel keeps PCI bus mastering
disabled until the ring-3 driver has configured a virtqueue and the kernel has
verified that its descriptor, available, and used rings lie in DMA pages
allocated to that process and device capability. Syscall 17 changes only the
PCI bus-master command bit, and enable is gated on that validation. Disable is
permitted after the driver has disabled its queue; DMA page release is
rejected while bus mastering remains enabled. The kernel intercepts writes to
the
virtio common-config `queue_enable` field, checks queue index and size,
alignment, non-overlap, and all three split-ring ranges, then permits the write
only when the ranges are backed by active approved DMA mappings.
At boot, the kernel probes the target's memory BAR sizes with decode disabled,
restores each BAR and the command register, and forces bus mastering off. QEMU
reports valid 4 KiB and 16 KiB memory BARs. The kernel parses the virtio common,
notify, ISR, and device capability windows and checks each against those BAR
bounds. MMIO callbacks recheck the region-relative range, width, alignment, and
BAR extent before touching the register. Device register pages use uncached
page-table flags. Queue policy remains in the ring-3 module.
The kernel can now parse ACPI DMAR through the firmware RSDP and RSDT/XSDT
tables and map/read the remapping-unit version and capabilities. VT-d
translation starts with empty root tables (deny-all). Boot scans conventional
PCI config space, finds QEMU virtio-blk at 00:03.0, and matches it to its
bounded direct endpoint scope in DMAR. It installs that device's context and
maps one kernel-allocated page at IOVA 0x100000, then invalidates context and
IOTLB caches. Ordinary RAM mapping remains limited to allocator-managed
memory; authorized device mappings use a separate API. The page is not mapped
into a driver process, and PCI bus mastering remains disabled. Finding 31
tracks the missing store fence before VT-d invalidation commands.

Boot initializes minimum kernel mechanisms and uses the embedded EROFS image
reader to load the VFS and essential filesystem driver modules. The VFS process
then mounts EROFS as the first filesystem through the kernel read capability.
EROFS (Essential Read-Only Filesystem) carries essential boot modules and their
dependencies. Only after EROFS is mounted by VFS may other filesystems be
initialized and mounted. Optional modules may be loaded from any later mounted
filesystem. The ring-3 VFS now owns its namespace and mount table; legacy
kernel folder and file services remain transitional.

The EROFS on-disk format is an OOOS-defined minimal read-only format, not the
Linux EROFS format. Version 1 uses a fixed superblock, a flat entry table of
normalized relative paths, and file data offsets. The format is documented in
`docs/protocols/erofs.md`. The bounded reusable reader in
`core/include/ooos/erofs.h` and `core/erofs_image.cpp` validates the whole
image before use. Kernel boot-image
access and address-space loading remain kernel adapters. The
host builder `tools/mkerois.cpp` creates version 1 images from checked-in boot
files under `boot/`. The build embeds the generated image in the kernel as
read-only data. A private kernel-owned read capability endpoint gives selected
ring-3 processes bounded access to raw image byte ranges. The current boot
mount remains transitional; namespace and mount ownership move to the ring-3
VFS process.

### Shared core logic

Pure logic shared by the kernel and userspace lives in `core/`. Core code does
not depend on kernel headers, privileged instructions, hardware, or syscalls.
Generic serialization, little-endian wire helpers, the abstract object model
(`ObjectId`, object records, and field policy), and the reusable EROFS image
reader belong here alongside the freestanding runtime helpers. General ELF64
parsing is also intended to become a reusable core library. Kernel code retains
boot, address-space, and image-access adapters. The image-access adapter is a
private read capability endpoint that returns bounded raw bytes; it does not
resolve paths or own filesystem state. Service implementations that migrate
to ring 3 move under the existing `module/` tree. The VFS process will own
namespace and mount state there, while core may hold only general, reusable
logic.

The generic value codec uses allocator callbacks supplied by each runtime.
Encoded buffers and decoded value documents have explicit release operations;
core does not assume a kernel heap or userspace runtime. The wire format uses
u32 payload and map-key lengths, while callers can choose a lower node budget
and decoding has a hard nesting limit.

It contains the freestanding runtime helpers (`memcpy`, `memmove`, `memset`,
`memcmp`, `memchr`, and the common `str*` functions) and the abstract memory
allocator. Both kernel and userspace targets now compile the same runtime and
allocator sources; userspace adds only its syscall-backed heap adapter.

The abstract allocator manages one contiguous arena supplied through a
`MemoryProvider` callback, so it does not know how pages are requested. It
tracks 1 KiB and 1 MiB chunks with bitsets. Requests up to 800 bytes use a small
portion ledger without rounding request sizes to chunk size. Requests above 800
bytes and below 900 KiB round up to whole KiB chunks and use linear search over
the KiB bitset. Requests at or above 900 KiB round up to whole MiB chunks and
use linear search over the MiB bitset. Ledger memory comes from the large
allocator in 4 KiB slabs. The ledger defragments by merging adjacent free
portions when its portion count grows to at least twice the count after the
previous defragmentation, or when no suitable portion exists. If defragmentation
fails, the ledger adds another large slab. The bitsets themselves are reserved
from the start of the arena. Currently the kernel adapter
(`kernel/kernel_allocator.cpp`) uses a fixed 8 MiB BSS arena; a later increment
can reserve the arena from Multiboot-managed physical memory. ELF-launched user
processes have a separate contiguous heap range below their reserved device
DMA and user-stack region. The launcher maps an eight-page user stack, with a
guard page between the stack and the fixed seven-page device-DMA window.
Syscall 18 maps page-rounded growth only into the caller's address space and
stops before that reserved region.
`userspace/libc/stdlib.cpp` uses `core::Allocator` to manage MiB-sized arenas
inside that range and implements `malloc`, `calloc`, `realloc`, `free`, and the
in-place `qsort`/`bsearch` routines. `make -C userspace` packages the shared
runtime and allocator objects in `build/userspace/libooos_userspace.a`. Each
arena has a userspace-resident
allocator control page; the kernel knows only the process heap break and
mapped pages.

### Kernel

The kernel is a small mechanism layer. Its responsibilities are:

- CPU setup, interrupt and exception dispatch, and context switching.
- Physical and virtual memory allocation and address-space isolation.
- Process creation, process identity, parent relationships, and privilege
  enforcement.
- `ProcessCreate` validation and mapping for caller-supplied user ELF images.
- Message endpoint ownership, buffered message transport, event notification,
  polling, waiting, and message delivery.
- Object metadata and field access checks, including immutable fields.
- Basic synchronization objects needed to coordinate processes.
- The discovery service endpoint and kernel-supplied registrations for
  bootstrap services.
- A minimal boot service manager that starts bootstrap services. Discovery,
  VFS, and EROFS filesystem service run at ring 3; legacy kernel folder/file
  services are transitional. VFS mounts embedded read-only EROFS at `/erofs`.
- A minimal boot-time system process launcher and fatal-error reporting.

The kernel should not own filesystem namespace or mount policy, parse ordinary
filesystem formats, implement window policy, or expose a growing collection
of operation-specific system calls. Those belong in separately loaded service
modules and are reached through messages. The ring-3 VFS service owns folder
and mount state. The kernel retains EROFS reading only to load essential boot
modules; its built-in folder and file services are transitional implementations
to remove. The in-memory dictionary driver exists only for host tests. OOFS
now has a ring-3 read/write path, journal recovery, create/write/resize routing
through VFS, and a persistent virtio restart check. Its extent and bitmap B+
trees still lack split and growth support.
Format parsing for compatibility filesystems and optional drivers belongs in
modules. The reusable EROFS parser lives in `core/`; the kernel uses it only to
load essential boot modules and a ring-3 EROFS service exposes the embedded
image through the filesystem protocol. A transitional kernel EROFS adapter
remains for old boot smoke coverage and is scheduled for removal.

Userspace process creation uses syscall 21. A caller reads an executable
through VFS, supplies bounded image bytes and startup vectors, and receives
the child process ID. The kernel validates and maps the ELF image into a new
ring-3 address space, parents the child to the caller, and schedules it. The
kernel does not open files or load ordinary applications from OOFS. Ring-0
creation remains kernel-only; process quotas and user authorization remain
future policy work.

### Processes and objects

Every process, file, device, synchronization primitive, and other addressable
entity is represented as an object. An object has an identity, a parent (except
the root kernel thread), fields, and message endpoints as appropriate. A
process is an object with executable state, an address space, scheduling state,
and a privilege level.

Fields have JSON-like values: integers, byte strings, lists, or maps whose keys
are strings and whose values are objects/values. Public fields can be read by
all processes. Private fields are readable by the object itself and by
kernel-level processes. An object process may update its own mutable fields;
its parent may update its fields as well. Immutable fields reject later
updates. The kernel enforces these rules at the field access boundary rather
than relying on service cooperation.

This object model does not require every object to be a process. A file or
device may be represented by metadata in the kernel while a process owns its
behavior. The kernel must define object identity and lifetime independently
from any particular in-memory C++ class layout.

## Native message API

The native process interface has four message operations: send, receive, poll,
and wait. Yield, close, exit, process creation, and timer-based sleep are also
native syscalls. Sending and receiving are the only operations that transfer
message bytes. Poll reports whether events are available without sleeping.
Wait blocks the caller until a relevant message event is available.
`SleepMilliseconds` blocks until the monotonic timer reaches its deadline.
Message receipt and successful message delivery each produce an event. The
kernel schedules a waiting process when its event becomes available. Add new
message protocols instead of service-specific syscalls; generic process,
memory, and timer mechanisms can use syscalls.

Messages are byte sequences. The kernel transports and bounds them; it does not
interpret application payloads. Protocols define their own encoding and
versioning. Higher-level system services use a compact binary encoding of the
JSON-like values described above. Raw byte messages remain available for
streaming data and compatibility interfaces.

Handles are process-scoped integers like Unix file descriptors. Each process
has a handle table that grows dynamically, and handle numbers are never reused.
Each handle holds an endpoint reference and a rights set: send, receive, close,
and wait. Handles cannot be sent to another process. An endpoint has one
receiver, which owns the receive handle and can close the endpoint. Other
processes create send handles only when the endpoint is public to userspace or
the process is kernel-level.

Each endpoint is a group of Go-like channels: every sender connects to the
single reader by its own channel, and space is reserved per sender. Buffers
grow dynamically up to 64 MiB. When a channel is full, Send blocks until the
receiver receives a message or an error occurs. Many writers can wait; only one
reader can wait. Wakeup order is round-robin. If the buffer is too small for
the next message, Receive blocks. The exact syscall register layout, status
values, and wire rules are in `docs/protocols/native_message_abi.md`.

All syscalls return one status value in `rax`: zero for success, or a stable
error code. Auxiliary output goes to validated user buffers. System services
define request identifiers and payload schemas. Low-level message payloads use
a length-prefixed byte layout; higher-level payloads use the bounded
serialization format. Sender identity is not part of the wire layout;
`ReceiveWithSender` returns it separately as kernel metadata when a service
needs to authorize a request.

The kernel now implements handle-based endpoints and syscalls 1-24, including
`CreateEndpoint` and `OpenSendHandle`, per-sender 64 KiB channels, dynamic
message storage, endpoint teardown, blocking `Send` with a sender waitlist,
and blocking `Receive` with copy into the receiver address space. The
`ReceiveWithSender` variant also writes the sender process ID for both
immediate and blocked receives. The process
context now saves all user general registers and the iretq fields so a blocked
syscall resumes with its result in `rax`. Syscall argument checks and handle
dispatch live in `kernel/syscall_handler.cpp`, with host tests. The
`OpenSendHandleWithOwner` returns the endpoint owner's process ID after the
public-endpoint or kernel-privilege check, allowing discovery to verify
registrations without a service-specific syscall. The
kernel-only boot launch contract is implemented: the launcher installs initial
handles in the child table, writes a startup info block, and starts the child
with only `rdi` set to that block address. Syscall 21 adds ring-3 child
creation from a caller-provided ELF image and startup vectors; it cannot
request ring-0 privilege. `SleepMilliseconds` provides a blocking timer wait
with 10 ms resolution and a one-day maximum. The caller obtains image bytes through VFS, keeping
filesystem access on the userspace side of that boundary.

## Privilege and object hierarchy

Processes have an object parent, a privilege level, and a kernel-owned user
identity. `ProcessTable` assigns the bootstrap superuser identity 1 to the root
kernel process; every child inherits its parent's identity. `ProcessCreate`
does not accept a user ID, so a ring-3 caller cannot select another identity
through startup data or the create request. All boot-launched services
currently descend from the root and therefore run under this bootstrap
identity. There is not yet an account table, identity switch, user-token set,
or authorization enforcement; this bootstrap inheritance is identity tracking,
not a completed user security model.

`core/permissions.cpp` now validates configured token dominance relations,
evaluates token-based permission grants, removes weaker tokens from held sets,
validates monotone resource-share tables, and computes the lesser of user and
process shares. `HasEffectivePermission` requires both user and process token
sets to satisfy a resource grant independently. The order is a caller-owned
row-major byte matrix with a 128-token implementation limit. These helpers
have host coverage. `ObjectRecord` carries READ, WRITE, and EXECUTE grant
lists. The managed `oo.permissions` field is a map with exactly `read`,
`write`, and `execute` token lists for every object kind. Missing metadata
defaults to the configured weakest token; empty explicit lists deny, and
malformed values or unknown tokens fail closed. Core decodes and validates
this shape. This is a VFS object metadata contract, independent of the backing
filesystem: each filesystem adapter must read and update metadata associated
with the same logical object, while choosing storage suitable to that format.
OOFS v2 uses an 80-byte B+ tree descriptor with up to 32 serialized metadata
bytes inline and larger metadata in copy-on-write extents. This permits
variable-size logical objects while keeping index pages bounded. The high bit
of extent stream IDs identifies metadata, so object IDs stay below `2^63`.
`OofsVolume::ReadMetadata` and `SetMetadata` support inline and external
streams, including journaled replacement and restart. Filesystem v2 and VFS
v4 Get/Set now read or replace individual user fields through caller-scoped
open tokens, check expected revisions, and protect managed `oo.*` fields.
The QEMU two-boot check writes a 96-byte field through VFS, verifies that the
object uses external metadata extents, then checks the same serialized map in
the extracted configuration volume after both boots.
VFS also assigns each new OOFS object's immutable `oo.owner` field from the
creator's trusted user snapshot as part of the same journaled create. Records
without that field are treated as owned by bootstrap user ID 1. A dedicated
revision-checked SetPermissions operation permits the owner or a caller whose
user and process snapshots both satisfy the strongest configured token to
change only `oo.permissions`; ordinary Set still rejects managed `oo.*` fields.
v1 is deprecated and no v1 runtime decoder remains. Object removal gathers the
file-data and external-metadata extent leaves, updates changed separators,
unlinks empty leaves, allows sparse nonempty leaves, and collapses unary roots
in the same journal transaction as object, directory, and bitmap changes.
Mutations that exceed the 14-image journal budget fail before commit. Concrete
VFS grant checks are active for OOFS v2. The userspace disk smoke now contains
owner-authorized grant removal, denial, restoration, and cleanup. Its
`demo-check` currently times out before reporting process completion, so that
runtime path remains unverified. The host tests cover metadata persistence and
managed-field protection. The
build embeds the serialized
`/erofs/configuration/permissions.oov` policy described
in `docs/protocols/permissions.md`, and the kernel validates it before
launching the first ring-3 process. VFS reads EROFS as the bootstrap source,
then uses the writable OOFS `/configuration` mount as its live source and
retains the decoded documents in a core-managed allocator arena. Temporary
serialized read buffers are released after decoding, including on failed
reads. File and v4 object requests fail closed if
either persistent file fails validation. Credentialed namespace setup remains
available so the EROFS mount can be established. All user and permission
configuration is public under `/configuration`, and account records may store
password hashes only. The build embeds the bootstrap seed in EROFS. VFS has a
mount hook that copies missing seed files into a writable OOFS volume mounted at global
`/configuration`, preserves existing files, and validates the persistent
values. A QEMU two-volume check now verifies seeded and preserved configuration
files plus VFS-created proof files across a guest restart.
Account data is separate from permission policy:
`/configuration/users.oov` stores versioned user records, and
`/configuration/permissions.oov` stores token order and permission policy.
Core validates the account-list shape, parent tree, token normalization, and
delegation; kernel validates the EROFS bootstrap seed, and VFS validates the
OOFS configuration files after seeding. Account creation, database updates,
session assignment, and password verification are not implemented. Boot-time
mount policy still needs to supply a persistent configuration volume.
`ProcessTable`
initializes the kernel root
with the configured strongest token and stores bounded normalized token sets
in each process record. Each private process-table slot also holds a
kernel-owned snapshot of its attached user's token set; ordinary process
creation inherits both identity and user-token snapshot. Keeping user tokens
out of `ProcessInfo` avoids copying them on scheduler and syscall paths.
`ProcessTable::CanAccessObject` checks the snapshot and process tokens
together. At present only bootstrap user ID 1 is
attached to processes; account records and session assignment are not yet
implemented. Users use monotonic persistent u64 IDs, are never reused, and
form an immutable single-parent tree. VFS enforces its operation-to-right
mapping against trusted user and process snapshots, but explicit grants have
not yet been connected to concrete objects. No resource quota is currently
enforced.
After VFS subscribes to kernel events, it receives an initial snapshot for
each live user process and a new snapshot after later launches. The event is
bound to the kernel sender and carries the immutable user and process token
sets; process-exit delivery removes the cached snapshot. VFS connects these
snapshots to READ/WRITE/EXECUTE operation enforcement.

The initial policy is now fixed and VFS enforces its operation mapping: an
object without explicit persisted grants uses the configured weakest token as
its implicit grant. Directory EXECUTE gates lookup and traversal; listing
requires both EXECUTE and READ. File reads require READ. Creation, removal,
move, and content mutation require WRITE and directory EXECUTE. For OOFS v2,
VFS loads each object's managed `oo.permissions` field and checks both trusted
user and process snapshots against its concrete grant. Missing metadata uses
the weakest-token default; malformed policy fails closed. SetPermissions is
separately authorized for the object's owner or strongest-token superuser.
EROFS and v1 mounts still use the default grant until their filesystem
protocols expose object metadata.

Services, modules, and drivers run at ring 3 with separate address spaces.
They request hardware operations from the kernel through per-device capability
handles, which limit access to the assigned device and allowed operations. The
kernel performs privileged access. Ring-0 process creation is kernel-only in
the current process table; no ring-0 driver exception is planned. Process
token sets use parent-authorized delegation, and VFS now receives trusted
launch-time user and process snapshots. VFS checks both subjects against
concrete OOFS object grants at its request boundary. OOFS and EROFS
accept filesystem requests only from their kernel-selected VFS peer. EROFS's
direct-call denial is covered in the ABI smoke before filesystem access is
tested through VFS. The root kernel thread is the root of the process object
tree.
Children do not automatically inherit mutable access to unrelated objects.
Eventually every process may create processes and threads, subject to those
authorization rules. Thread creation remains future work.

Handles are capabilities scoped by the kernel. Possessing a handle grants only
the operations and visibility represented by that handle; object field rules
and privilege checks are still enforced. The implementation must avoid
exposing kernel pointers or treating object IDs as authorization by themselves.

## System services

### Service model and discovery

Services are message servers. A service owns one public listening endpoint,
like a server socket bound to a port. A client finds a service by name through
the ring-3 discovery service and its message protocol, like DNS, then opens a
send handle to the service's public endpoint. A request names the client's
reply endpoint until connection objects exist. The service can handle
many clients; the current service loop handles one request per step, and later
work can add polling, asynchronous state, threads, or subprocesses.

The registry and discovery contract are in
`docs/protocols/service_discovery.md`. Boot starts discovery as a ring-3 EROFS
module. The kernel sends standard registration requests for the folder and
file bootstrap endpoints before scheduling clients. The kernel root process
may register those endpoints on behalf of their kernel bootstrap owners;
ordinary registrations still require endpoint ownership.

The kernel sends typed process-exit events to subscribed bootstrap and ring-3
service endpoints. The bounded event format is in
`docs/protocols/process_events.md`. Ring-3 discovery uses these events to
reclaim registrations for exited owners without adding process-lifecycle rules
to the discovery request wire protocol.

The kernel implements the service process lifecycle with `ensure_alive`
backoff, the discovery protocol codec, and
`BootServiceManager::StartProcesses` for the folder and file bootstrap
services. Failure and stop side effects close the service endpoint,
wake waiting clients, unregister the service name, mark mounts unavailable,
and emit one bounded line through a log sink. The service clock reads the PIT
timer tick count.

Discovery, VFS, EROFS, and virtio-blk run as ring-3 processes loaded from
embedded EROFS. Legacy kernel folder and file services remain transitional.
The timer interrupt calls
`ServiceProcessManager::Poll` to restart failed `ensure_alive` services. User
processes receive the discovery endpoint ID in startup info version 2 (or the
same prefix in version 3 when a trusted peer is bound), open a
send handle, create a public reply endpoint, and receive the discovery reply.
A QEMU user process uses this path to discover the folder service, resolve
`/erofs/etc` to the mounted EROFS file endpoint, look up and read
`boot.conf`, and check that create and write return `kReadOnly`.

### Bootstrap services and the service manager

The VFS is one ring-3 service process. It owns the folder namespace and mount
table and routes filesystem requests to filesystem-type driver processes.
There is one process for each filesystem implementation, not one process per
mount; a driver can serve multiple mounted instances. A mount request selects
the driver type and carries mount parameters such as a partition identifier.
The ring-3 VFS process and discovery service now run from embedded EROFS.
Transitional kernel folder and file bootstrap services remain for existing
clients; the new VFS process owns its own namespace and mount table. The
in-memory dictionary filesystem driver is kept only for host tests. The kernel
retains EROFS read access needed by the module loader, not VFS namespace or
mount state.

The kernel boot service manager starts these services and tracks their
lifecycle state. A service may be marked `ensure_alive`. The manager restarts
an `ensure_alive` service after a failure with exponential backoff capped at
15 seconds. A service without `ensure_alive` is disabled when it fails or
exits. Failure side effects wake waiting clients, unregister the service, mark
its mounts unavailable, and log one bounded COM1 line. The full lifecycle and
failure rules are in `docs/protocols/service_lifecycle.md`. Journaling and a
dmesg-style log are long-term goals; COM1 is the diagnostic channel today.

### VFS and filesystems
The VFS is one ring-3 service and owns the folder tree and mount table. A mount
request is sent to the VFS at the folder where the mount is to appear. It
selects a filesystem-type service and supplies parameters for that mounted
instance. The VFS keeps mount-point state and routes later operations to the
selected driver process. Each filesystem type has one process that can serve
multiple mount instances. Filesystem drivers parse their own formats and
answer VFS messages; the kernel contains no per-format logic.

Protocol selection is part of a kernel-issued trusted mount binding. A
filesystem driver receives its protocol version from kernel launch metadata
and registers an endpoint it owns with syscall 19. The kernel verifies the
owner and sends VFS a private binding event associating endpoint, owner, and
protocol version. Discovery names and endpoint numbers alone do not establish
version or authority. VFS v1 filesystem calls now require a matching binding.

The ring-3 block service registers its public endpoint with syscall 20 and
the device handle assigned at launch. The kernel checks that the handle is a
device capability in that process's table, derives the device identity from
it, and verifies endpoint ownership. It publishes a private binding event to
VFS containing endpoint, owner, block protocol version, device identity, and
binding ID. VFS accepts an OOFS v2 mount only when its block endpoint matches
a live binding; an exiting block owner makes those mounts unavailable. Device
identity is kernel metadata and is never accepted from mount parameters.

For OOFS, all application operations target one VFS public endpoint. Folder
and file records are passive dictionaries; creating one does not create a
process, thread, endpoint, mailbox, discovery entry, or permanent IPC handle.
The object protocol v4 envelope and dispatcher share the VFS listener with
the current folder v3 and VFS file v1 codecs without changing their wire
formats. V4 implements directory and file lookup, paged listing, staged
create-directory routing, file open tokens, describe, bounded range reads,
and close. File lookup identities are opaque, VFS-scoped mappings to
filesystem-local IDs; the bounded table preserves identity across repeated
lookups during one mount instance. Open tokens are sender-bound and tied to a
mount instance. The kernel passes
VFS a private receive handle for kernel events so it can release tokens and
listing cursors when a client exits, mark mounts unavailable when a filesystem
owner exits, and cache trusted filesystem bindings. Filesystem v2 now has a separate 16 KiB-bounded common
envelope with 64-bit mount-local IDs, revisions, range offsets, and transaction
IDs. Field, namespace, range, save-ID, and mount payload helpers are encoded;
typed values use the shared `core` serialization format. The OOFS read path,
journal admission/replay, bitmap-backed allocation, create/write/resize
operations, and VFS mutation routing are implemented. Writes stage
copy-on-write data through one 4 KiB buffer. The service uses `core::Allocator`
for exact-sized extent descriptors and per-mutation bitmap images, then frees
those buffers after the request. A file-backed integration test verifies three
extents across restart and a later shrink. Extent leaves now split and
propagate separators through internal pages; a full root grows by one level.
Split pages, changed ancestors, bitmap allocations, object state, and catalog
roots are admitted in one journal plan. At most 14 distinct metadata images
can be journaled; a mutation that exceeds that bound returns
`TransactionTooLarge`. Bitmap-index leaves and full internal pages now split
with parent propagation. Lazy formatting seeds group 0, and a mutation can
create one missing group with its bitmap page in that group. Bitmap and index
changes commit with the file mutation. `oofs format` seeds only group 0, while
`format-eager` initializes all groups up front. A second new group in one
mutation exceeds the current staging bound. Object and directory index leaves
split with parent propagation and root growth; new tree pages and bitmap bits
commit together. Same-volume Move is routed through VFS and verified across
QEMU restart. Multi-object transactions and device-level power-loss
validation remain incomplete.
The current fixed namespace and eager mount
enumeration are prototype behavior; native mounts are planned to load the root
and page children on demand.

The VFS separates the folder namespace (`vfs_namespace.h`), mount table
(`mount_table.h`), and filesystem driver interface (`filesystem_driver.h`).
The namespace and mount table implementation live under `module/` with the
ring-3 VFS process. Folder protocol version 3 carries bounded opaque mount
parameters. The filesystem service protocol is implemented under `module/`;
the ring-3 EROFS process is launched with a private boot-image capability and
serves mount, enumeration, lookup, and chunked reads. Its image staging area is
bounded to 8 MiB. The VFS sends mount requests to the selected service and
recursively copies enumerated directories into its global tree using a staged
namespace update. File entries and object IDs remain in the filesystem service;
VFS routes path-based reads by deriving a path relative to the nearest mount
and issuing filesystem-local lookup/read requests. Client-facing create and
write/resize use v2 through sender-bound tokens. Legacy kernel folder/file
retirement remains unfinished. The old kernel EROFS adapter remains
transitional. Requester
capability tokens and per-driver namespaces are open work; see
`docs/protocols/vfs.md` and `docs/protocols/filesystem_service.md`.

OOFS is the native durable filesystem. Its v2 design uses passive
dictionary records, B+ tree indexes, 4 KiB blocks, and a 64 KiB redo journal
with at most 14 replacement metadata blocks per transaction. The ring-3 OOFS
service supports lookup/list/range reads, create-directory/file, write/resize,
and journal recovery. Host tests cover persistence and interrupted commits;
the QEMU check exercises VFS-to-OOFS-to-virtio-blk persistence across restart.
Allocation uses a journaled B+ tree of bitmap block records. Extent and bitmap
tree splits, on-demand group creation, multi-object transactions, and
device-level power-loss validation remain future work. Its format and failure
boundaries are in `docs/protocols/oofs.md`.
Compatibility filesystems can project foreign file
contents as one byte-string field. Object fields are public; permission checks are
single-user policy and do not provide application confidentiality.

EROFS is mounted first and supplies executable bytes to the module loader.
After it is available, the VFS can start filesystem modules and mount their
volumes. Native, FAT, and EXT filesystem implementations are modules and own
format parsing; EROFS is the only in-kernel filesystem subsystem.

### Modules and source layout

`module/` contains separately built ring-3 services and device drivers.
Each module has an explicit entry point and message protocol, is linked as a
static little-endian x86-64 ELF64 `ET_EXEC` initially (PE may be supported by
the loader later), and is loaded from EROFS when essential or another
filesystem when optional. `userspace/` contains user-level applications and
libraries. The initial loader validates bounded `PT_LOAD` segments and hands
them to a transactional address-space target. It rejects dynamic linking,
relocations, overlapping segments, and segments requesting both write and
execute access. Page tables do not yet enforce NX; EFER.NXE and per-page
execute permissions are a long-term memory-protection goal. The version 1
entry receives startup-info version 2, or version 3 with an optional trusted
peer binding, in `RDI` and runs in ring 3. Startup-info version 4 retains this
entry contract and adds bounded `argc`/`argv` and environment vectors for C
applications. Syscall 7 accepts a u32 exit status in `RDI`; the kernel includes
it in private process-exit events. A parent-facing wait/reap API remains future
work. `userspace/` owns libc and the C entry shim; reusable allocation, memory,
and string primitives remain in `core/`. libc routes `stdout`, `stderr`, and
canonical `stdin` reads through the VTerm service.
Modules terminate through the process exit
syscall; returning from the entry function is not a supported exit path. The
smoke module exercises this syscall. Loaded
modules request privileged operations through kernel syscalls or message
protocols; they cannot access hardware directly.

Loaded modules call kernel services through message syscalls. They do not link
against kernel symbols and do not receive a kernel function pointer table.
Modules register and unregister named public endpoints through the discovery
service protocol. General service lifecycle is still open. Ring-3 process
launch from EROFS is implemented for the smoke module only.

### Drivers and devices

Each driver module process owns one device or a coherent device class. It
receives requests from kernel services and, where appropriate, user processes.
The kernel grants a capability handle for that device and mediates privileged
operations; a driver cannot access arbitrary hardware. Driver protocols
describe initialization, capabilities, request/reply formats, timeouts, and
device failure reporting. COM1 remains the standard debug log path and must be
usable before the general logging service is available.

The initial text display uses one ring-3 VGA service and one ring-3 virtual
terminal service. Applications send bounded text requests to VTerm. VTerm owns
the 80×25 character buffer, cursor, scrolling, and basic control-character
policy, then sends cell and cursor requests to the VGA service. The VGA service
is the only process with a send capability for the kernel's private VGA
endpoint. At startup it asks the kernel to initialize 80×25 VGA text mode
before clearing the display. It relays requests using the existing `Send`
syscall and validates that replies came from the kernel. The kernel validates
the VGA process, request bounds, and reply-endpoint ownership before
programming VGA registers, writing text cells, or programming the cursor. No
text-specific syscall or direct ring-3 hardware access is added. COM1 remains
the early diagnostic path. Keyboard input uses a ring-3 concrete device driver
(initially PS/2), a logical ring-3 keyboard service that loads layouts through
VFS and translates physical transitions to key events, and consumers such as
VTerm and window services. The kernel owns IRQ routing and capability checks,
not scan-code or layout policy. The PS/2 driver receives a private IRQ1 event
from the kernel and reads controller status/data through its assigned bounded
port capability. Other IRQ lines remain unhandled. The keyboard
service loads `/etc/input/layouts/us-qwerty.kbd` from EROFS through VFS and
publishes translated events. VTerm consumes events for canonical input, with
ASCII echo, Enter, and backspace. It handles one event per request and returns
NoInput between events, leaving the service available to other clients. libc
routes descriptor 0 and `stdin` through that input protocol. IRQ1 delivery,
input injection tests, and additional layouts remain future work.

### Window system

The window system is a set of message-driven services. A window manager accepts
application requests and coordinates display and input drivers. Layout is
tiling-based rather than desktop-based. Window management policy belongs in
the window manager; device programming belongs in drivers. Window creation,
focus, resize, input, and close are events/messages with documented payloads.
The window manager is a userspace service module supporting terminal-emulator
and graphical windows. Creating a terminal-emulator window starts a shell
process attached to that window's terminal streams. Graphical windows expose
drawing and input events through a documented protocol; applications do not
program VGA hardware directly.

### Executables and compatibility

ELF is the primary executable format. PE is a secondary format handled by a
loader service or a clearly isolated loader component. Executable loading
validates headers, segments, address ranges, and entry points before a process
can run.

POSIX compatibility is provided by C/C++ wrappers over the native message API.
WinAPI compatibility is a longer-term goal. Compatibility layers must not
become alternate kernel APIs; they translate established compatibility
semantics into native objects and messages.

## Build and runtime structure

The current build uses the in-repository LLVM/LLD toolchain, Make, GRUB, and
QEMU. Keep boot assembly and kernel mechanisms under `kernel/`, pure shared
logic under `core/`, module sources under `module/`, and userspace application
sources under `userspace/`. Build
modules as independent ELF or PE executables and package essential modules in
EROFS. The kernel image and debug
symbols should be emitted as separate build artifacts. COM1 output is the
early diagnostic channel; later logging may route messages to a log service
while retaining a low-level panic path.

## Decisions to settle during implementation

The philosophy establishes the model but not every ABI detail. The version 1
native message ABI is decided and recorded in
`docs/protocols/native_message_abi.md`: handle model, rights, per-sender
channels, blocking and close behavior, status values, and message wire rules.
The service model and the initial boot-service discovery contract are decided
in `docs/protocols/service_discovery.md`, including registration and
unregistration operations. The service process lifecycle and
restart policy are in `docs/protocols/service_lifecycle.md`. The EROFS format
is decided in `docs/protocols/erofs.md`: a custom minimal OOOS read-only format,
not Linux EROFS. Loaded modules use message syscalls to call kernel services;
service registration and unregistration use discovery messages. Record later
choices in protocol documentation and cover them with tests.

### Kernel event delivery

Kernel-originated service notifications use a shared typed event envelope and
a kernel-owned subscription dispatcher. Subscriptions bind an event mask to a
verified service endpoint owner. Delivery is deferred and nonblocking so a
slow service cannot stall process exit or another subscriber. Process exit,
filesystem binding availability, block-service binding availability, and
private process-credential snapshots are implemented event kinds. Credential
and binding subscriptions are installed by the kernel for VFS, not requested
by ordinary processes.
Ordinary processes cannot subscribe themselves to private kernel events.
