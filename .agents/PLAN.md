# OOOS Development Plan

This plan turns the current GRUB-loaded x86-64 prototype into the
message-oriented operating system described by `PHILOSOPHY.md` and
`ARCHITECTURE.md`. It distinguishes code that is present and smoke-tested from
the work required to make it a real, isolated operating system.

Each milestone has a concrete implementation path, an explicit boundary for
what is not yet complete, and a reviewable completion condition.

Current priority: continue Milestone 7 toward a module-owned filesystem path
and block-device services, then reach the first QEMU `virtio-blk` driver.
Generic serialization, wire helpers, object policy, and reusable EROFS image
parsing live in `core/`; reusable ELF64 parsing is still a core extraction
goal. The kernel passes selected ring-3 processes a private endpoint
capability for bounded raw reads from embedded boot EROFS. Fix correctness
bugs before adding dependent features.

## Current state at a glance

| Area | State | Main evidence | Next boundary |
|---|---|---|---|
| Boot/build | Prototype complete; shared `core/` runtime and allocator compiled into the kernel | `kernel/boot.S`, `kernel/Makefile`, `core/`, QEMU check | Validate more boot failure modes |
| CPU/interrupts | Basic setup only | `kernel/cpu.cpp`, `kernel/timer.cpp` | Real exception and IRQ dispatch |
| Memory | Physical allocator/mapping with page ownership metadata, safe freeing, address-space teardown; shared core allocator with bitset chunks and small-portion ledger wired to a fixed kernel arena | `kernel/memory.cpp`, `kernel/kernel.cpp`, `core/allocator.cpp`, `kernel/kernel_allocator.cpp` | Multiboot memory-map parsing, dynamic arena backing, fault teardown, broader mapping tests; long-term EFER.NXE and per-page execute permissions |
| Processes | Ring-3 discovery, VFS namespace, and ABI smoke modules launch from embedded EROFS in separate address spaces; exited processes are destroyed; ring-0 creation is kernel-only; legacy folder/file services remain transitional kernel processes | `kernel/process.cpp`, `kernel/process_launch.cpp`, `kernel/service_process.cpp`, `kernel/service_manager.cpp`, `module/services/`, `kernel/kernel.cpp`, `tests/unit/kernel/` | Complete service lifecycle/supervision; process/thread creation by processes and user identity authorization |
| Objects | Generic object IDs, policy types, and field access helpers are in shared core; process-scoped handle tables with rights have host tests | `core/object.cpp`, `kernel/handle.cpp`, `tests/unit/object/`, `tests/unit/kernel/handle_test.cpp` | Actual object store, fields, IDs, and wired capabilities |
| Messages | Handle-based endpoints with per-sender 64 KiB channels, 64 MiB endpoint limit, dynamic storage, and syscalls 1-11; `CreateEndpoint` returns the receive handle and endpoint ID; blocking send with sender waitlist, blocking receive with kernel copy and optional sender identity; host tests for handles, endpoints, blocking, access rights, and syscall validation; QEMU smoke checks for rejected syscall arguments and discovery/folder routing | `kernel/message.cpp`, `kernel/native_messages.cpp`, `kernel/syscall_handler.cpp`, `kernel/handle.cpp`, `kernel/process_launch.cpp`, `tests/unit/kernel/`, `docs/protocols/native_message_abi.md` | Real service processes over native messages |
| Serialization | Bounded scalar values, lists, and string-keyed maps with explicit wire encoding; shared little-endian helpers; host unit tests under `tests/unit/serialization/` and `tests/unit/protocol/` | `core/serialization.cpp`, `core/include/ooos/wire.h`, `tests/unit/` | Versioned protocol values |
| Services/VFS | Ring-3 VFS owns the global folder tree and mount table, calls selected filesystem processes for mount/enumeration, and provides path-based chunked reads through EROFS; create/write/flush client routing and transitional kernel folder/file retirement remain | `module/services/vfs.cpp`, `module/services/erofs.cpp`, `module/services/vfs_namespace.cpp`, `module/services/mount_table.cpp`, `module/protocols/filesystem_protocol.cpp`, `module/protocols/vfs_file_protocol.cpp`, `kernel/folder_service.cpp`, `kernel/file_service.cpp`, `docs/protocols/filesystem_service.md`, `docs/protocols/vfs_file_service.md`, `tests/unit/protocol/` | Add VFS create/write/flush paths and retire transitional kernel file paths |
| Storage | EROFS parser is in core and its ring-3 service is mounted/read through VFS; block protocol v1 is consumed by a ring-3 RAM service with QEMU geometry/write/read coverage; no hardware block driver exists | `core/erofs_image.cpp`, `module/services/erofs.cpp`, `module/services/ram_block.cpp`, `module/include/ooos/block_protocol.h`, `module/protocols/block_protocol.cpp`, `kernel/kernel.cpp`, `docs/protocols/block_device.md`, `docs/protocols/boot_image_capability.md`, `docs/protocols/erofs.md`, `docs/protocols/filesystem_service.md` | Implement QEMU VT-d-backed per-device capabilities, then a ring-3 `virtio-blk` module |
| Drivers/windowing | No hardware driver modules; ring-3 ABI, discovery, native messages, and service endpoints are available; interrupt handling remains limited and unexpected interrupts/exceptions are fatal | `module/`, `kernel/cpu.cpp`, `kernel/timer.cpp`, `docs/protocols/module_abi.md` | Add block-device service protocol and QEMU `virtio-blk`; display/input are later Milestone 8 work |
| Executables/compatibility | Partial | Bounded static ELF64 loader and ring-3 EROFS smoke-process launch | General process lifecycle, POSIX layer, later PE/WinAPI |

Comprehensive test coverage, led by integration tests of real kernel behavior,
is an essential long-term goal. Unit tests for pure logic are also important
where practical. `tests/unit/` now holds host tests for core runtime helpers,
the allocator, serialization, and the folder/file protocol codecs. Most
existing tests are still boot-time smoke functions inside `kernel/kernel.cpp`;
they provide useful early integration checks but do not amount to comprehensive
coverage. Building the kernel skeleton remains the primary near-term goal, so
test infrastructure and coverage should grow alongside implemented components
without becoming a prerequisite for foundational kernel work.

## Long-term testing path

This work proceeds incrementally alongside the implementation milestones. Keep
kernel skeleton progress first; add tests at boundaries that already exist and
expand integration coverage as the system gains real process and service
boundaries.

1. Continue the existing QEMU boot checks and add stable serial assertions for
   observable behavior as the skeleton evolves.
2. Add integration scenarios for each implemented subsystem, then extend them
   to cover interactions across processes, syscalls, messages, and services.
3. Introduce host-independent unit tests for pure logic when components can be
   built and tested independently, including serialization, object policy,
   queues, paths, and protocol codecs.
4. Expand success, invalid-input, boundary, and failure coverage for implemented
   behavior; keep tests deterministic and document prerequisites.
5. Treat comprehensive coverage as a long-term completion goal, not a gate that
   delays the initial kernel skeleton.

## Milestone 0: Establish testable project boundaries (incremental)

Recent boundary increments: moved generic serialization, wire helpers, the
abstract object policy model, and the reusable EROFS image reader from `kernel/`
into `core/`. Added a private kernel-owned raw-image read capability endpoint;
the ring-3 ABI smoke module receives its send handle and verifies a bounded
read. General ELF64 parsing remains in the kernel for now and is planned for
later extraction into core; ring-3 service implementation sources belong under
`module/`.

### Implementation path

1. [partial] When the first useful independent boundaries are available, create `tests/`
   with a freestanding-independent target for pure logic.
   `tests/unit/` and `make test` now build and run host tests for `core/`
   runtime helpers and the abstract allocator with the host C++ compiler.
2. [done] Core, serialization, protocol codec, object policy, message queue,
   process/scheduler, and service/folder tests live under `tests/unit/`. Path
   lookup tests moved from `kernel/kernel.cpp` into
   `tests/unit/kernel/service_test.cpp`.
3. [done] Add `make test` while retaining `make check` for image validation and QEMU
   integration checks.
4. Add `tests/qemu/` scripts that match serial markers and fail if QEMU exits
   early or times out.
5. [partial] Add protocol decision documents under `docs/protocols/`.
   Prototype documents exist for the native message ABI, folder protocol, and
   file protocol. Versioned protocol documents and VFS documents remain.

### Completion condition

Pure logic can be tested without booting QEMU, while `make check` remains the
integration test for the actual kernel image. Every new protocol has documented
participants, wire format, limits, errors, and lifetime rules.

## Milestone 1: Reliable C++20 kernel foundation

### Already present

- Freestanding C++20 Clang/LLD build.
- Multiboot header and `boot.S` to `kmain` ABI.
- BSS clearing before use of global C++ state.
- COM1 initialization, VGA output, panic/halt path, linker layout, and debug
  symbols.
- GRUB validation and QEMU serial-output checks.
- Multiboot hand-off validation before dereferencing boot info
  (`kernel/boot_info.cpp`): checks magic, missing info pointer, missing memory
  flag, and malformed `memory_upper_kib == 0`; invalid states panic with a
  bounded COM1 diagnostic.

### Remaining work

1. Add explicit boot-failure integration tests for invalid magic, missing info,
   malformed memory information, and unavailable serial hardware (current
   coverage is an in-kernel smoke test of the validation logic plus the normal
   QEMU boot path).
2. Separate early diagnostics from the later logging interface in
   `kernel/serial.cpp` and document the panic guarantee. A small guard/comment
   was added so serial writes are ignored before initialization, but there is
   no structured logging interface or explicit panic-path contract test yet.

### Completion condition

The kernel boots and reports success, while every invalid early-boot state
tested by the harness produces a bounded COM1 diagnostic and halts safely.

## Milestone 2: CPU, interrupts, and memory management

The implementation installs tables and programs the timer, but
`InterruptDispatch()` still treats every interrupt/exception as fatal. The
allocator also assumes one contiguous region below 1 GiB.

### 2A. Interrupt and exception dispatch

1. [partial] Add a common interrupt-frame definition in `kernel/include/ooos/cpu.h` and
   make the assembly stubs normalize error-code and non-error-code exceptions.
   Done for CPU exception vectors 0-31 via `kernel/boot.S` ISR stubs and
   `InterruptFrame`; timer/syscall still use dedicated stubs.
2. [partial] Replace the unconditional halt in `kernel/cpu.cpp` with a dispatch table for
   exceptions, page faults, timer IRQs, and later device IRQs.
   Done for CPU exceptions (0-31) with named/vector-aware dispatch and a
   default stub for unexpected vectors; IRQ/device IRQ dispatch table is still
   pending (timer remains a dedicated stub at vector 0x20).
3. [done for page faults] Add page-fault reporting containing CR2, error code, process ID, and the
   faulting instruction address.
4. [done] Keep fatal faults on COM1, but distinguish kernel faults from user faults.

### 2B. Physical memory

1. Parse the Multiboot memory map in a new `kernel/boot_memory.cpp` rather than
   deriving availability only from `memory_upper_kib`.
2. Reserve the kernel image, boot tables, bootstrap stack, and firmware/reserved
   ranges explicitly.
3. [done] Extend `kernel/memory.cpp` with allocation metadata/ownership and reject freeing page-table pages or mapped pages without an explicit teardown path.
   Per-page table flags and mapping counts now make `FreePage()` return `kPageInUse` for page-table or mapped pages.
4. [done] Add `UnmapPageInAddressSpace()` and an address-space destruction routine (`DestroyAddressSpace()`).
   Non-kernel address spaces cannot map or unmap into the shared pml4[0] kernel identity entry.

### 2C. User mappings

1. [partial] Make page translation return permission bits, not only physical addresses.
   `TranslatePageInAddressSpace(..., uint64_t* flags)` added; existing
   address-only overload remains.
2. [done] Update `UserRangeMapped()` in `kernel/kernel.cpp` to require present,
   user-accessible pages and to check overflow before rounding the range.
3. [done] Validate address-space roots and canonical virtual addresses in every mapping API.
4. Add tests for supervisor-page access, unmapped ranges, cross-page ranges,
   overflow, duplicate mappings, and teardown.
5. Long-term: detect and enable EFER.NXE, add page-level execute permission,
   and enforce ELF `PT_LOAD` execute flags. The module loader currently rejects
   writable-executable segments, but page tables do not enforce NX.

### Completion condition

Exceptions are dispatched, user page faults are reported without silently
continuing, memory comes from the Multiboot map, and allocation/mapping tests
cover ownership, permissions, invalid addresses, and cleanup.

## Milestone 3: Object model, capabilities, and process execution

The current `ObjectRecord` and field-policy functions are only helpers. Process
records and manually assembled byte-code smoke programs are not a general
process system.

### 3A. Stable object and handle model

1. Add `kernel/include/ooos/object_store.h` and `kernel/object_store.cpp` with
   object allocation, generation-safe IDs, parent links, type, lifetime, and
   destruction.
2. Add field values for null, boolean, integer, bytes, string, list, and map.
3. Store field metadata and enforce public/private, immutable, self, parent, and
   kernel access at one boundary in the object store.
4. Add capability handles scoped to a process. A raw object ID must not grant
   access by itself.
5. Add tests for stale handles, unauthorized reads/writes, parent access,
   immutable fields, object destruction, and capability revocation.

### 3B. Process lifecycle

1. [partial] Extend `kernel/process.cpp` with explicit process creation, teardown, parent exit policy, address-space destruction, and resource cleanup.
   `ProcessTable::Destroy()` now requires an exited non-root process and releases its address space and slot; `ExitUserProcess()` switches away before destroying the old address space. Parent exit policy and general creation images remain open.
2. Fix scheduler wakeup so `Wake()` reinserts a blocked process into the
   runnable queue; remove exited processes from scheduling state.
3. [done] Define kernel/user context frames in one shared header and implement a real
   context-switch path rather than only saving user `iretq` fields.
   `ProcessInfo::UserContext` now holds all 15 general registers plus the
   iretq fields. Syscall and timer context switches save and restore the full
   frame.
4. [done] Add process states and transitions with rejection of invalid transitions.
   `ProcessTable::SetState()` validates an explicit transition table; exited and empty processes reject all transitions. `Scheduler::Enqueue()` accepts an already-runnable process without a self-transition.
5. [partial] Define the initial process and service-launch contract.
   The kernel-only process launch contract is implemented in
   `kernel/include/ooos/process_launch.h`: the launcher installs initial
   handles in the child table, writes the startup info block, sets the first
   user context with only `rdi` set to the block address, and enqueues the
   process. The kernel creates initial handles for the child before launch.
   Version 1 has no user launch syscall. The initial boot-service discovery
   contract is decided in `docs/protocols/service_discovery.md`. The registry
   query, discovery protocol codec, discovery service handler, client handoff,
   and QEMU discovery/folder routing are implemented with host and boot tests.

### Completion condition

Processes own capabilities and address spaces, can be created and destroyed
without leaks, blocked processes reliably wake and run, and object access is
enforced by the kernel rather than by service cooperation.

## Milestone 4: Native messages and events

The current endpoint table is functional for a small demonstration but has
fixed indexes, one waiter per endpoint, incomplete ABI documentation, and no
capability-based endpoint handles.

### Implementation path

1. [done] Specify the ABI in `docs/protocols/native_message_abi.md`: syscall registers,
   handle rights, maximum sizes, queue capacity, errors, blocking,
   cancellation, close behavior, and process-exit behavior.
2. [done] Replace raw endpoint indexes in user syscalls with process-scoped handles.
   Syscalls 1-11 use per-process handles. Process handle tables are stored in
   `ProcessHandleTables` indexed by process ID. `CreateEndpoint` and
   `OpenSendHandle` create handles.
3. [done] Add endpoint rights for send, receive, close, and wait.
   Each syscall checks only its right. Public endpoints allow user send
   handles; kernel privilege allows any open endpoint. Only the owner gets a
   receive handle, and closing it closes the endpoint.
4. [done] Define whether multiple waiters are supported; implement a waiter queue or
   explicitly reject multiple waiters with a stable error.
   The single reader waiter is recorded by `Wait` or blocking `Receive`. Many
   writers can wait on one endpoint. Waiting senders have their payload copied
   at block time and are promoted in arrival order when the receiver frees
   space. A second receiver waiter is rejected with `kInvalidMessage`.
5. [done] Split `Poll` and `Wait` semantics clearly. `Wait` returns `kOk` when
   ready and blocks otherwise; `Poll` never blocks and writes the ready flag to
   user memory.
6. [done] Add explicit receive capacity/length arguments and never write beyond the
   caller-provided buffer. `Receive` copies only when the message fits,
   otherwise it returns `kBufferTooSmall` without consuming the message.
7. [done] Close and reclaim all endpoint resources during process teardown, including
   queued messages and waiters. `DestroyProcess` cancels that process's waiters,
   closes owned endpoints, wakes blocked senders with `kEndpointClosed`, and
   drops handle tables.
8. [done] Add queue tests for empty/full, concurrent send/wait ordering, close while
   blocked, sender exit, receiver exit, malformed buffers, and stale handles.
   Host tests cover endpoints, handles, per-sender limits, close, stale
   handles, access rights, teardown, allocation failure, blocked send promotion,
   close waking waiting senders, blocked receive delivery, and sender exit while
   blocked. `tests/unit/kernel/syscall_handler_test.cpp` covers malformed
   buffers, stale handles, unknown syscall numbers, and normal and blocking
   flows through the syscall handler. The QEMU user-mode smoke program checks
   each rejection result and the boot check matches the serial markers.

### Completion condition

Two isolated processes exchange request/reply messages through capabilities,
poll and wait have distinct documented behavior, and all queue, buffer,
blocking, close, and teardown cases have automated tests.

## Milestone 5: Complete value serialization and protocol discipline

The current serializer supports scalar and byte values, but not the list/map
model promised by the architecture.

### Implementation path

1. [done] Extend `kernel/include/ooos/serialization.h` and
   `kernel/serialization.cpp` with bounded lists and string-keyed maps.
   `Value` has list children and map entries; decoded containers use `ValueArena` storage.
2. [done] Use explicit little-endian wire encoding and reject recursion depth,
   element-count, key-length, and total-size violations.
   Limits are `kMaximumListElements`, `kMaximumMapEntries`, `kMaximumKeyLength`,
   `kMaximumValueDepth`, `kMaximumValueNodes`, and `kMaximumSerializedValueSize`.
   Invalid caller values return `kInvalidValue`; truncated or out-of-limit input returns `kMalformed`.
3. [done] Add protocol version and request ID fields to service protocols.
   Folder and file requests and replies carry a version byte (version 1) and a
   u32 request ID. Encoders reject unsupported versions; decoders reject them as
   malformed. Services copy the request ID into the reply.
4. [done] Centralize common wire helpers under `kernel/include/ooos/wire.h` instead of
   repeating ad hoc headers in folder/file codecs.
   `wire::Read16/32/64` and `wire::Write16/32/64` are shared by the folder, file,
   and serialization codecs.
5. [done] Add malformed-input and boundary tests under `tests/unit/serialization/` and
   `tests/unit/protocol/`. Serialization, folder protocol, and file protocol
   host tests cover round trips, limits, unknown versions, and malformed input.

### Completion condition

The documented JSON-like value model is representable, bounded, versioned, and
safe to decode from untrusted message bytes.

## Milestone 6: Real service processes and end-to-end VFS

The folder and native filesystem services now run as kernel-level bootstrap
service processes with owned public listening endpoints. The VFS namespace and
file tables are still in-memory prototypes. The service and discovery
contracts are decided in `docs/protocols/service_discovery.md` and
`docs/protocols/service_lifecycle.md`: the VFS and its bootstrap services are
part of the kernel image and run as separate processes; other services are
loaded modules. A kernel global registry and discovery protocol provide
name-based lookup like DNS.

### 6A. Service process framework

1. [done] Add `kernel/include/ooos/service_process.h` and
   `kernel/service_process.cpp` with lifecycle states, owned endpoints, loop
   callbacks, and controlled shutdown. Host tests cover lifecycle and restart
   behavior.
2. [done] Add the versioned discovery protocol codec
   (`kernel/discovery_protocol.cpp`), the discovery service handler
   (`kernel/discovery_service.cpp`), and a registry endpoint lookup query. Host
   tests cover lookup statuses and endpoint dispatch.
3. [done] Start folder, native filesystem, and discovery services as ring-0
   kernel-level service processes from `BootServiceManager::StartProcesses`.
   Each service process owns a public endpoint and is registered with
   `ensure_alive` set. Service loops run as kernel threads compiled into the
   kernel image. Host and kernel smoke tests route service requests through
   endpoints and service processes.
4. [done] Service failures and exits use the `ensure_alive` restart policy
   with exponential backoff capped at 15 seconds; services without
   `ensure_alive` are disabled. Failure side effects unregister service names,
   wake blocked clients, mark mounts unavailable, and emit one bounded COM1
   line through a log sink. The service clock reads the PIT timer tick count.
   Host and smoke tests cover restart after failure and the side effects.
5. [done] QEMU user code reads the discovery endpoint ID from startup info,
   opens a discovery send handle, creates a reply endpoint with its endpoint
   ID, discovers the folder service, and sends a folder lookup through the
   syscall/message ABI. The user checks the reply fields and exits only when
   they match.

### 6B. VFS and filesystem routing

1. [partial] Replace the in-memory mock folder and file tables with the
   ring-3 VFS namespace process. Folder/mount/path ownership is in `module/`;
   the legacy kernel folder and file services remain for older boot smoke
   clients.
2. [done] Split folder namespace, mount table, and filesystem driver interfaces.
   `FolderTree` and `MountTable` implementation live under `module/`; the old
   kernel function-pointer file driver remains transitional.
3. [partial] Make path lookup cross mount boundaries and connect VFS mounts to
   filesystem processes. VFS mounts a selected service and enumerates its
   directories; path-based read requests route through VFS to EROFS. Create,
   write, flush, and legacy kernel file-path retirement remain.
4. Requester capability checks are deferred by user decision. Do not trust a
   requester's numeric ID or a payload-supplied object ID as authorization.
5. [done] Define path normalization, root behavior, component limits,
   mount/unmount lifetime, and error propagation in `docs/protocols/vfs.md`.
6. [partial] Keep filesystem reads chunked over bounded messages. The EROFS
   filesystem protocol has read and write chunks; client-facing VFS protocol
   version 1 exposes path-based reads. VFS create/write/flush APIs remain.

### Completion condition

A user process creates, looks up, reads, and writes files through messages to a
separate filesystem process. The kernel transports messages but does not
perform filesystem policy or format parsing. The VFS owns the global folder
tree and routes file operations through mount instances.

## Milestone 7: EROFS-first boot and modular storage

The current native and compatibility filesystems are fixed-capacity volatile
arrays. The compatibility filesystem is not mounted or driven through a
filesystem interface. Device drivers and filesystem services must be
independent kernel modules under `module/`, initially built as ELF executables
(PE may follow). The kernel includes the minimal EROFS subsystem, mounts it
first, and loads essential modules from it. Optional modules may come from
other mounted filesystems. Application and library sources belong in
`userspace/`.

### Implementation path

1. [partial] Define module ABI, entry point, capability handoff, executable
   validation, loading, and lifecycle. The version 1 ELF64 entry contract and
   bounded transactional `ET_EXEC` segment loader are defined in
   `docs/protocols/module_abi.md`; startup info version 2 is passed in `RDI`.
   `module/` has a freestanding ELF build and ABI smoke example. The
   `userspace/` source root is established, but it has no build/runtime ABI
   yet. A transactional address-space target now allocates pages, copies
   segments, zero-fills BSS, and rolls back partial mapping. Boot reads, maps,
   and starts one ABI smoke image from EROFS as a short-lived ring-3 user
   process. It exits through syscall 7. Discovery and the VFS namespace
   service now run at ring 3; legacy folder and file paths remain transitional
   kernel services. Drivers request hardware through kernel-mediated
   per-device capability handles.
   Ring-0 process creation remains kernel-only; user identity and permissions
   will later authorize elevated launches through the object model. Loaded
   modules register and unregister endpoints through the discovery protocol.
2. [partial] Implement minimal read-only EROFS: bounded
   parsing, version and feature checks, path lookup, entry enumeration, and
   reads. Version 1 uses a custom minimal OOOS format
   (`docs/protocols/erofs.md`). The reusable parser is in `core/`; a host image
   builder and embedded boot packaging are implemented. A ring-3 EROFS process
   consumes filesystem protocol v1 and VFS mounts/enumerates it and routes
   path-based reads. The kernel loader retains direct core-reader access and an
   old EROFS adapter remains for transitional kernel smoke tests.
3. [done] Define a block-device message protocol for geometry, bounded block
   reads/writes, flush, and explicit statuses. Version 1 has 24-byte headers,
   4 KiB maximum transfers, at most 8 blocks per operation, and a public
   endpoint per device service. `module/services/ram_block.cpp` implements a
   ring-3 128-block RAM device; the QEMU smoke discovers it, checks geometry,
   writes a block, then reads and compares all 512 bytes.
4. [partial] Add QEMU Intel VT-d per-device capability and ring-3 driver. DMAR
   discovery, deny-all translation, PCI discovery, scoped `00:03.0` context
   installation, and a single approved DMA-page mapping are implemented. Still
   needed: capability syscalls/handle, buffer mapping into the driver, bus
   mastering, virtqueue policy, and block protocol integration. Keep virtqueue
   policy in a ring-3 `virtio-blk` module. Then add SATA support through ATA PIO or
   AHCI, NVMe over PCIe, and a floppy controller with geometry and media-change
   behavior. Define the exact handle operations and transport with the first
   hardware driver.
5. Define an on-disk native dictionary format with superblock, allocation,
   object metadata, content fields, recovery rules, and versioning.
6. Move native filesystem behavior into a filesystem module process and add
   persistence/reload tests.
7. Define a compatibility filesystem-module interface whose files expose
   content through one byte-string field, then mount the existing
   `ByteStringFileSystem` behind that interface.
8. Implement FAT as a separate driver for removable media, with declared FAT
   variants, directory traversal, allocation chains, writes, and corruption
   handling. Implement EXT separately, starting with a scoped ext2 subset and
   documenting unsupported features before expanding ext-family support.
9. Test disk-full, corrupt metadata, interrupted writes, permission denial,
   mount failure, unmount with open files, and driver exit.

### Completion condition

The VFS can mount a filesystem driver, data survives reboot, and at least one
compatibility driver is reached through the same service/message boundary as
the native filesystem.

## Milestone 8: Display and input driver modules

### Implementation path

1. Define module discovery, ownership, capabilities, initialization,
   request/reply, timeout, and failure protocols under
   `docs/protocols/driver.md`.
2. Add a VGA text-mode module under `module/`, followed by framebuffer display
   support when boot framebuffer discovery is defined. Retain COM1 for early
   diagnostics.
3. Add a keyboard module under `module/` with interrupt-backed key events and
   capability-controlled delivery.
4. Implement a tiling window manager in `userspace/`. Support terminal-emulator
   and graphical windows with focus, resize, close, redraw, and input messages.
5. Implement a terminal emulator, then a shell in `userspace/` with command
   parsing, directory/environment state, built-ins, executable lookup, process
   launch, and exit status. Creating a terminal window starts a shell attached
   to its terminal streams.
6. Add QEMU scenarios for driver failure, both window types, terminal-shell
   startup, lifecycle, and input delivery.

### Completion condition

An application requests a window through messages and the window manager
coordinates with display/input driver processes without device policy in the
kernel.

## Milestone 9: Executable loading and compatibility layers

### 9A. ELF

1. [partial] Add a bounded ELF64 parser/loader with tests for headers,
   segments, alignment, range checks, permissions, entry points, and malformed
   files. `kernel/elf_loader.cpp` validates static x86-64 `ET_EXEC` images,
   rejects overlapping and writable-executable segments, and transactionally
   sends segments to a load target.
2. Add kernel load targets and an ELF loader service that create an address
   space, map validated segments, create a stack, and start a process using the
   documented module startup ABI.
3. Replace hand-written byte arrays in `RunUserModeSmokeTest()` with a small
   test ELF application built by the repository toolchain.

### 9B. Compatibility

1. Define a deliberately small POSIX subset in `compat/posix/` implemented over
   native objects and messages.
2. Add wrappers only after the native ABI is stable and document unsupported
   behavior.
3. Keep PE loading behind an isolated loader interface in `loader/pe/`; do not
   add a second kernel API.
4. Defer WinAPI compatibility until ELF, native messaging, and the POSIX subset
   have stable tests.

### Completion condition

Validated ELF applications launch through the process/service path. The POSIX
subset is documented and tested; PE and WinAPI work have explicit boundaries
and do not leak compatibility policy into the kernel.

## Cross-cutting security and correctness gates

These are required before calling the corresponding subsystem complete:

- Every user pointer has overflow, canonical-address, mapped, writable/readable,
  and user-permission checks.
- Every cross-process operation uses a capability or an explicitly authorized
  parent/kernel relationship.
- Every bounded queue, table, path, protocol, and serialized value has full,
  empty, malformed, and limit tests.
- Process exit releases address spaces, handles, endpoints, waiters, and owned
  service registrations according to documented policy.
- Kernel faults and service failures emit bounded, identifiable COM1 messages.
- No service protocol relies on C++ structure layout or implicit padding.
- Mounts, object IDs, endpoint handles, and protocol versions have documented
  lifetime and reuse rules.

## Documentation maintenance

1. Update `ARCHITECTURE.md` whenever a boundary moves from planned to
   implemented; explicitly label prototype behavior.
2. Update `README.md` when build targets, prerequisites, or observable boot
   behavior changes.
3. Keep protocol decisions in `docs/protocols/` and link them from the relevant
   headers.
4. Record deferred decisions here rather than leaving them implicit in code.
5. Do not mark a feature complete because a smoke function returns true: the
   completion condition must include the real process boundary, error behavior,
   and independent tests specified above.

## Immediate implementation order

1. Establish `tests/` and protocol documentation (Milestone 0).
2. Fix user mapping permission checks and process resource cleanup
   (Milestones 2–4). Scheduler wakeup queue membership is now implemented;
   it still needs dedicated boundary coverage with broader scheduler tests.
3. [done] Native message ABI version 1 blocking semantics are implemented.
   The kernel-only process launch contract for initial handles and the
   syscall-level malformed-buffer and stale-handle tests are implemented.
4. [partial] Discovery and VFS namespace run at ring 3 from embedded EROFS;
   legacy folder and file services remain kernel bootstrap processes. The
   lifecycle framework, failure side effects, timer clock, discovery handoff,
   and user-side discovery/QEMU routing are implemented.
5. [done] Route one complete user file operation end-to-end through syscalls,
   service messages, discovery, a reply endpoint, and mount routing, and
   replace the mock VFS tables with the split VFS interfaces and POSIX path
   lookup. Chunked file I/O is implemented. Requester capability checks and
   per-driver namespaces remain open in 6B.
6. Continue Milestone 7 in order: complete filesystem-service routing, move
   EROFS filesystem access behind a ring-3 process, define the block protocol
   and RAM device, then implement QEMU `virtio-blk`.

This order closes the prototype's most serious correctness and isolation gaps
before adding devices, windows, executable formats, or API compatibility.

## Completed increments: core, processes, protocols, and services

The earlier implementation increments established the host test harness, shared
core runtime and allocator, bounded list/map serialization, versioned wire
protocols, process state and address-space cleanup, scheduler wakeups, native
message handles and blocking behavior, the process startup contract, and
service discovery and lifecycle supervision. Their current state and remaining
work are captured in Milestones 0–6 above; detailed protocol contracts remain
under `docs/protocols/`. Findings from the code review passes remain in
`.agents/BUGS.md`. Commit history retains the incremental implementation log.

## Completed increment: chunked file I/O and file protocol version 2

The file protocol is now version 2 and supports chunked reads and writes. The
request and reply headers are 19 bytes. Requests carry a byte offset. Replies
carry the chunk offset, the file size after the operation, and up to 45 content
bytes. The payload limit derives from `kMaximumFileMessageSize` minus the
request header size. Names and paths are unchanged.

`DictionaryFileSystem` and the `FileSystemDriver` interface now accept a byte
offset for read and write. Reads return up to the caller capacity and zero
bytes at or past the end. Writes overwrite at the offset, grow the file, and
zero-fill any gap. A zero-length write at offset 0 truncates the file. The VFS
exposes offset reads and writes plus `FileSize`.

`FileService` routes create and lookup to the mounted driver, returns the
current size on lookup and read, and applies offset read and write requests.
A read at the end returns an empty chunk with the file size. The file protocol
and VFS documents describe chunk semantics and state that a standard client
library or file API should hide chunking from applications.

`docs/protocols/file_protocol.md` and `docs/protocols/vfs.md` describe the new
layout and chunk rules. `.agents/ARCHITECTURE.md` records that client code
should not manage chunks directly. The QEMU user file flow uses the version 2
layout and checks the read chunk offset, total size, content length, and bytes.
Host tests cover version 2 codec boundaries, offset driver behavior, truncate
and gap fill, and a 100-byte file sent and read in 45-byte chunks through the
native filesystem service process.

`make -C tests test` passes with 86 tests.
`make -C kernel check` passes through QEMU boot.

Remaining for Milestone 6B: requester capability checks (deferred) and
per-driver namespaces.

## Completed increment: code review bug fixes

This increment fixes findings 1, 2, 3, and 7 from `.agents/BUGS.md`.

- Finding 1 (wake overflow): `WakeList::Add` returns a bool and sets
  `Overflowed()` when the fixed list is full. `ApplyMessageWakes` panics on
  overflow instead of silently dropping a wakeup. `message.wake_list_overflow`
  covers the full-list case.
- Finding 2 (path-breaking names): `FolderTree` and `DictionaryFileSystem`
  now reject `.`, `..`, `/`, `\`, and control bytes (`0x00`-`0x1F`, `0x7F`)
  as names. `vfs.name_validation` covers folder and file create and lookup.
  `docs/protocols/vfs.md` records the rule.
- Finding 3 (writable user outputs): `UserRangeCheck` has a `writable`
  callback. `SyscallHandler` uses it for `Receive` buffer/length, `Poll`
  ready output, and `CreateEndpoint`/`OpenSendHandle` outputs. The kernel
  adapter checks the page writable bit in `UserRangeWritable` and in
  `KernelWriteUserBytes`/`KernelWriteUserU32`, so blocked receives and launch
  startup-info writes also require writable user pages.
  `syscall_handler.read_only_output_buffers` covers it.
- Finding 7 (message accounting): `ChargeFor` now charges
  `sizeof(MessageNode) + length` (16-byte header plus payload). To keep one
  full-size message fitting an empty channel, `kMaximumMessageSize` is now
  `kSenderChannelBytes - kMessageNodeOverhead` (64 KiB - 16 bytes) and
  `kMessageNodeOverhead` is exposed in `message.h`. Host message tests and
  `docs/protocols/native_message_abi.md` are updated.

`make test` passes with 89 tests. `make kernel` builds the image. `make check`
passes through QEMU boot.

## Completed increment: remaining code review bug fixes

This increment fixes findings 4, 5, and 6 from `.agents/BUGS.md`.

- Finding 4 (kernel service process cleanup): `ServiceThreadSink` has a
  `release` callback. On failure or stop, `BootServiceManager::TearDownService`
  logs, releases the service process, and destroys the process table entry if
  the sink did not. A restart creates a fresh kernel process and stack.
  `kernel/kernel.cpp` implements `KernelThreadRelease`, which destroys a
  non-current kernel process and frees its stack page, and
  `ExitKernelThreadCurrent`, which switches away, destroys the current address
  space, and queues its stack page for free after the switch. Pending stacks
  are freed on kernel thread resume, service launch, syscalls, timer
  interrupts, block, and release.
- Finding 5 (bootstrap startup rollback): `ServiceProcessManager::Remove`
  removes an entry and stops a running service. `StartProcesses` rolls back
  process creation, lifecycle registration, service start, and mount failures
  by removing registered entries, destroying created processes, and resetting
  registry, VFS, and startup state while keeping the sinks.
- Finding 6 (wake delivery): `ProcessTable::SetWakeResult` stores a result in
  a saved user context for user processes, ignores the result for kernel
  processes, and returns `kInvalidState` when a user process has no saved
  context. `ApplyMessageWakes` uses it and no longer panics for kernel service
  processes.

`docs/protocols/service_lifecycle.md` records the release, restart, rollback,
and wake behavior. New host tests are `boot_service_process.rollback_partial_startup`,
`service_process.remove`, and `scheduler.wake_result`; the existing
`boot_service_process.start_and_route_requests` test checks process release and
fresh process creation on restart.

`make test` passes with 92 tests. `make kernel` builds the image. `make check`
passes through QEMU boot.

## Completed increment: custom EROFS format and bounded reader

The project owner chose a custom minimal OOOS EROFS format instead of the Linux
EROFS format, and chose syscalls only as the way loaded modules call kernel
services. `ARCHITECTURE.md` and `PHILOSOPHY.md` now record both decisions.

`docs/protocols/erofs.md` defines EROFS version 1: a 64-byte superblock, an
80-byte entry table with normalized relative paths, and file data offsets.
Limits are 16 MiB per image, 128 entries, 63-character paths, and 4 MiB per
file. The reusable core reader in `core/include/ooos/erofs.h` and
`core/erofs_image.cpp` validates the whole image before use and offers
bounded lookup and chunked reads.

The kernel build links `erofs_image.o`. Host test `tests/unit/kernel/erofs_test.cpp`
covers valid lookup and chunked reads, empty images, zero-length files, invalid
paths, invalid reads, malformed superblocks, malformed entries, duplicate
paths, and oversized images.

`make test` passes with 102 tests. `make kernel` builds `kernel.elf`. EROFS was
not yet mounted or connected to boot at this increment. Later EROFS and module
increments supersede that state; module service registration uses discovery
messages.

## Completed increment: EROFS host image builder and embedded boot image

`tools/mkerois.cpp` is a host tool that builds OOOS EROFS version 1 images. It
takes `--output <image>` and repeated `--file <image-path>=<host-path>`
arguments, validates paths and limits, sorts entries by path, and writes a
deterministic image. `docs/protocols/erofs.md` documents the tool and its
rejections.

The kernel Makefile builds `build/kernel/mkerois`, creates
`build/kernel/boot.erofs` from `boot/etc/boot.conf`, and includes the image in
`.rodata` through a generated assembly object. `kernel/erofs/boot_image.cpp`
exposes the image bytes through `ooos/erofs_boot_image.h`.

`RunErofsBootImageSmokeTest()` in `kernel/kernel.cpp` initializes an
`ErofsImage` from the embedded bytes, checks the entry count, looks up
`etc/boot.conf`, reads and compares its content, and checks that a missing path
returns `kNotFound`. The check prints `OOOS: EROFS boot image smoke test
passed`, and `make check` asserts that marker.

The builder rejects duplicate paths, invalid paths, and missing host files in
manual checks. `make test` passes with 102 tests. `make kernel` builds
`kernel.elf`. `make check` passes through QEMU boot. EROFS was not yet mounted
in the VFS at this increment. Later increments define the module ABI and loader
and add registration messages to the discovery protocol.

## Completed increment: EROFS mount in VFS and read-only file service

The VFS now mounts the embedded OOOS EROFS image at `/erofs` as the first
filesystem. `ErofsFileSystem` creates the folders implied by image paths below
the mount folder, exposes file lookup/read/size through the VFS driver
interface, and returns `kReadOnly` for create and write. Folders outside the
image return `kNotFound`. `FileStatus::kReadOnly` is added to the file protocol
and documented in `docs/protocols/file_protocol.md`.

Boot service startup now registers the folder, file, and discovery bootstrap
services. `BootServiceManager::SetErofsImage` supplies the embedded image;
startup mounts EROFS at `/erofs` before the `/system` folder-service mount and
fails if the image is missing or invalid. The in-memory `DictionaryFileSystem`
is removed from the kernel boot and VFS path, and kept only for host tests in
`tests/unit/kernel/filesystem_test.cpp`.

The QEMU user process resolves `/erofs/etc`, looks up and reads `boot.conf`,
and checks that create and write return `kReadOnly`. `make test` passes with
106 tests. `make kernel` builds `kernel.elf`. `make check` passes through QEMU
boot with the `OOOS: EROFS VFS smoke test passed` marker. See the following
increment for the ELF module ABI and loader boundary.

## Completed increment: ELF64 module ABI and bounded loader

`docs/protocols/module_abi.md` defines static little-endian x86-64 ELF64
`ET_EXEC` modules, a 4 MiB image limit, a 16-program-header limit, a bounded
module address window, non-overlapping readable load segments, rejection of
segments requesting both write and execute access, and an executable entry
point. The current page tables do not enforce NX; EFER.NXE and per-page execute
permissions remain a long-term memory-protection goal. The module entry
receives startup-info version 2 in `RDI` and returns a 64-bit exit value.
Modules use syscalls and do not link against kernel symbols.

`kernel/elf_loader.cpp` validates the full image before target mutation, then
passes each load segment through a begin/load/commit callback transaction. It
calls rollback after segment or commit failure. Process and stack creation and
launching a module remain follow-up work. Host tests cover valid loading,
malformed program tables, overlapping segments, writable-executable rejection,
and rollback.

`make test` passes with 110 tests. `make kernel` builds `kernel.elf` and
`make check` passes through QEMU boot. General module process creation, service
registration, and a userspace build/runtime remain open.

## Completed increment: module source root and ABI smoke image

`module/Makefile` and `module/module.ld` build a freestanding static x86-64
ELF64 executable. `module/examples/abi_smoke.cpp` exports the exact
`ooos_module_main(const uint8_t*)` entry point from the module ABI. The root
Makefile exposes this through `make modules`. `userspace/` is established as
the future application source root; its build/runtime contract remains open.

`make modules` builds `build/module/abi_smoke.elf`. `llvm-readelf` confirms it
is an x86-64 `ET_EXEC` with an executable `PT_LOAD` segment in PML4 entry 1.
This avoids the kernel's shared identity mapping in PML4 entry 0. Kernel builds
package the image in EROFS; boot maps it into a temporary address space but
does not start it as a process.

## Completed increment: ELF loader readability and validation results

`kernel/elf_loader.cpp` now validates each segment in a focused helper and
returns distinct `kMalformed`, `kUnsupported`, `kOutOfRange`, and
`kTargetFailure` statuses. It rejects `p_align == 0`, matching the documented
rule that alignment is one or a power of two. `docs/protocols/module_abi.md`
documents those results, and `.agents/CODE_QUALITY.md` records current
maintenance notes and deferred cleanup.

`make test` passes with 110 tests. `make modules` builds the ABI smoke image,
and `make kernel` builds the freestanding kernel.

## Completed increment: transactional module page target

`ModuleMemoryTarget` adapts validated ELF segments to page allocation, mapping,
copy, and rollback callbacks. It zero-fills complete pages before copying file
bytes, preserves read-only versus writable segment intent, and caps mapped
memory at 16 MiB. The loader rejects segment ranges that share a page, which a
page-granular target cannot safely map as separate segments. Host tests cover
segment copying, BSS zero-fill, page flags, mapping failure, and cleanup.

`make test` passes with 113 tests. `make kernel` builds the target into the
kernel and `make check` passes through QEMU boot. The target is not yet wired to
module process creation. NX enforcement remains a long-term memory-protection
goal.

## Completed increment: EROFS module mapping smoke test

The kernel build now packages `build/module/abi_smoke.elf` beside
`etc/boot.conf` in the embedded EROFS image. At boot, the kernel reads the ELF
through `ErofsImage`, validates and maps it into a temporary address space with
`ModuleMemoryTarget`, checks the entry mapping and its read-only status, then
destroys the address space. The module is not started as a process.

`make test` passes with 113 tests. `make check` asserts the new
`OOOS: EROFS module ELF load smoke test passed` marker.

## Completed increment: initial ring-0 EROFS ABI smoke module

This initial launcher created a ring-0 process and called the module entry
directly. That implementation was superseded by the later ring-3 launch
increment, which uses the user stack, startup block, and exit syscall.

## Completed increment: module launch failure cleanup

`LaunchErofsModuleProcess` now rolls back the process slot and its address
space if the post-creation process-table lookup fails. Failure to exit or
destroy that just-created process is treated as a kernel invariant violation.
This closes a latent leak path; normal boot does not currently provide a way to
force it.

`.agents/BUGS.md` records finding 16. `make check` passed, including the full
QEMU boot smoke sequence.

## Completed increment: run the EROFS module smoke process at ring 3

The EROFS ABI smoke image now launches as a user-privilege process with a
user-mapped stack and startup-info block. Its entry exits through syscall 7;
the kernel tears down its address space after switching away. Architecture and
philosophy docs now specify ring-3 services, modules, and drivers, kernel-proxy
hardware access, kernel-only ring-0 creation for now, future launch-user
authorization, and eventual process/thread creation by processes. Bootstrap
service loops are marked transitional. NX remains a long-term goal.

`make check` asserts `OOOS: module ABI smoke process exited` in QEMU.

## Completed increment: discovery service registration messages

Discovery protocol version 1 now supports lookup, register, and unregister.
Registration records the sender as owner and requires the named service
endpoint to be public and owned by that sender. Unregistration requires the
service owner (or root kernel process). The ABI smoke module creates a public
endpoint, registers `module-smoke` through discovery, checks the reply, and
exits. This checks ring-3 message syscalls and the existing discovery server
without adding a service-specific syscall.

Host tests cover encoding, owner checks, public endpoint requirements, and
register/unregister results. `make check` asserts the module exit cleanup
marker, proving the kernel removes its registration automatically.

## Completed increment: unregister services on process exit

Process exit now removes all discovery registrations owned by the exiting
process and marks those service mounts unavailable before process endpoints are
destroyed. This prevents stale names from consuming the bounded registry and
prevents clients from finding services after their owner exits. The ring-3
smoke module leaves its registration active so QEMU exercises this cleanup.

`.agents/BUGS.md` records finding 17. Host tests cover owner-wide registry
cleanup while preserving other owners' services. `make check` asserts the
module registration cleanup marker.

## Completed increment: ring-3 module echo service

The `module-smoke` process now waits for one request on its registered public
endpoint, validates the bounded reply endpoint and payload length, and sends
the payload back. The kernel's third user smoke process discovers the service,
sends `hello`, and checks the exact length and returned bytes. The module then
exits, exercising automatic discovery and endpoint cleanup.

The wire format and 56-byte request payload limit are in
`docs/protocols/module_abi.md`. `make check` asserts
`OOOS: ring-3 module echo passed` after the user client validates the reply.

## Completed quality increment: test the module echo wire codec

The ring-3 echo module now uses shared header-only helpers to decode requests
and encode replies. Host protocol tests cover valid round trips, malformed
lengths, invalid reply endpoints, null arguments, and capacity limits. Run
`make test` for those checks and `make check` for the end-to-end QEMU echo.

## Completed increment: expose sender identity to ring-3 message services

Native syscall 10, `ReceiveWithSender`, is the generic receive variant for
services that need to authorize requests by process identity. It returns the
sender ID through a validated u32 output pointer for immediate and blocked
receives while leaving message bytes unchanged. Syscall 3 remains compatible.
Host tests cover sender identity in both paths and invalid output pointers.
This prepares discovery for ring-3 migration; the bootstrap discovery loop is
still ring 0 until the next increment.

## Completed increment: expose public endpoint ownership to services

Syscall 11, `OpenSendHandleWithOwner`, returns the endpoint owner process ID
through an `rdx` output pointer after the normal visibility check. Syscall 9
remains unchanged, including callers that leave `rdx` unspecified. Host
coverage checks owner results, invalid output pointers, and syscall 9
compatibility. Discovery can now verify both the message sender and the owner
of a registered public endpoint without kernel-only service registration logic.

## Completed increment: notify services when a process exits

`BootServiceManager::ProcessExited` now sends a generic version 1 process-exit
event to each live folder, file, and discovery endpoint. The event codec is
shared with modules and has host tests for encoding and validation. Host
service-manager coverage verifies fanout and kernel sender identity. This lets
ring-3 discovery reclaim service names after their owner exits. Event delivery
uses the existing bounded endpoint queues; reliable retry under indefinite
service backpressure remains future work.

## Completed increment: isolate ring-3 discovery registry logic

Added a freestanding fixed-capacity discovery registry helper under
`module/include/ooos/`. It owns only service name, process owner, and public
endpoint data, and supports lookup, owner-checked unregister, duplicate/full
statuses, and process-exit cleanup. Host protocol tests cover maximum names,
capacity, ownership, invalid inputs, and owner-wide removal. This helper is
ready for the ring-3 discovery service entry point; boot still uses the
transitional kernel discovery implementation.

## Completed increment: build the ring-3 discovery service image

Added a freestanding discovery service entry point that uses
`ReceiveWithSender`, `OpenSendHandleWithOwner`, the shared discovery protocol
codec, and the tested fixed-capacity registry. It validates registration and
reply endpoint ownership and consumes generic process-exit events. `make
modules` builds `build/module/discovery.elf`; the ELF linker places large-model
`.lbss` in the writable PT_LOAD segment and the build checks for that segment.
The image is packaged in the boot EROFS filesystem. Boot reads it and smoke
loads it into a separate address space, checking that code is user-readable
and not writable while the BSS page is user-writable.

## Completed increment: package discovery in the boot image

The boot EROFS image now includes `boot/discovery.elf`. The boot image smoke
test checks its file and size, and the ELF load smoke test maps it into an
isolated address space and verifies user code and writable BSS permissions.
`make -B check` passed, including the QEMU serial marker for this load test.
The next step is to move the folder service to ring 3.

## Completed increment: generalize EROFS process launch

The boot ELF launch helper now accepts an image pointer and size, an optional
discovery endpoint, and returns the new process ID. The ABI smoke module still
uses the same mapping, startup-info, and scheduling path. This lets boot launch
other EROFS modules, including discovery, without duplicating the ELF process
setup. The next discovery migration needs to move the folder service to ring 3.

## Completed increment: launch ring-3 discovery

Boot now creates a user process and public receive endpoint for discovery,
loads `boot/discovery.elf` through the shared EROFS process launcher, and
passes its endpoint to clients through startup info. The ring-0 boot manager
no longer runs a discovery service loop. Instead, the kernel sends standard
discovery registration requests for the folder and file bootstrap endpoints
before user clients are scheduled. The kernel root process may publish these
endpoints while the registry records their actual owners. Process-exit events
go to ring-3 discovery, which removes the exiting owner's registrations.
`make test` and `make check` cover host behavior and QEMU discovery, folder,
file, and module echo paths. A post-exit lookup also verifies that discovery
removed the module's name after receiving the process-exit event.

## Completed increment: define filesystem mount instances

The VFS mount table now records the selected filesystem service, a unique
mount-instance ID, and up to 48 opaque driver-parameter bytes. Multiple mount
records can refer to the same filesystem service ID, matching the one-process
per-filesystem-type model. Restart rebind preserves mount IDs and parameters.
Host tests cover independent mounts, parameter retention, validation, and
service rebinding. The records remain in the transitional kernel VFS until
the ring-3 VFS process takes ownership.

## Completed increment: review ring-3 discovery integration

Recorded findings 19-21 in `.agents/BUGS.md`: remove the still-active kernel
discovery loop, authorize the kernel root as the bootstrap registrar while
preserving actual endpoint ownership, and verify ring-3 registration cleanup
after module exit. All three were fixed and covered by `make test` and
`make check`. Process supervision for the ring-3 discovery module and retry
for indefinitely full process-event queues remain future work.

## Completed increment: launch the ring-3 VFS namespace service

Moved `FolderTree` and `MountTable` implementation and headers from `kernel/`
to `module/`, and added a ring-3 VFS process that registers through discovery
and handles folder create, lookup, mount, and path lookup requests. Boot loads
`boot/vfs.elf` directly from embedded EROFS. The ABI smoke client discovers VFS
and creates a folder through its message endpoint. Folder protocol version 3
carries up to 48 opaque mount-parameter bytes alongside the selected
filesystem-type service ID. Host tests cover the wire format and
mount-parameter round trip. The QEMU user smoke path verifies VFS discovery and
folder creation. During the protocol update, a hand-built kernel client sent
29 bytes for a 30-byte v3 lookup request; that truncation is fixed. `make test`
and `make check` pass. Transitional kernel file handling remains; next, define
and implement the filesystem driver mount and file-operation message boundary
so the VFS can route requests to one process per filesystem type.

## Completed increment: review ring-3 VFS request handling

Recorded and fixed two service-boundary bugs: mounts accepted nonexistent
folder IDs, and malformed requests stopped the VFS process. Mount now validates
the folder against the VFS tree, and malformed requests are dropped while the
service continues. The QEMU smoke verifies both rejection and successful
handling of the following folder create. `make test` and `make check` pass.

## Completed increment: define filesystem service protocol v1

Added an explicitly encoded, bounded request/reply protocol between the ring-3
VFS and one process per filesystem type. It defines mount instances with opaque
parameters, cursor-based one-entry directory enumeration, lookup, chunked file
reads/writes, flush, and create operations. Filesystem-local objects are scoped
by the VFS-assigned mount instance; VFS remains owner of global folder IDs and
the combined namespace. Host tests cover mount parameters, enumeration,
read/write requests, entry/end replies, and malformed fields. `make test` and
`make modules` pass. This is a protocol-only increment: VFS does not yet route
requests through it and no filesystem process consumes it. Next, move the
EROFS filesystem implementation under `module/` and connect mount,
enumeration, and reads while keeping the reusable EROFS image parser in
`core/`.

## Completed increment: launch the ring-3 EROFS filesystem service

Added `module/services/erofs.cpp`, packaged `boot/erofs.elf`, and launched it as
a ring-3 process with the private boot-image read capability. It reads the
image into an 8 MiB bounded staging area, registers `erofs` through discovery,
and consumes filesystem protocol v1 for mount instances, cursor-based
enumeration, lookup, and chunked reads. It reports create/write/directory
creation as read-only and flush as successful. The QEMU ABI smoke client
discovers the service, mounts an instance, enumerates `boot`, and looks up and
reads `etc/boot.conf`. The ring-3 VFS does not yet route its mount/file requests
to this service; the kernel EROFS wrapper remains only for transitional boot
smokes. `make test`, `make modules`, and `make check` pass. Next, wire VFS mount
requests to the selected filesystem process and populate VFS-owned folders by
enumerating the mounted service.

## Completed increment: mount and enumerate filesystem services through VFS

VFS now assigns a mount-instance ID, sends the filesystem `kMount` request with
the selected service and opaque parameters, then recursively enumerates the
mounted root. Directory entries are copied into VFS-owned global folder IDs;
file entries stay filesystem-local. Namespace changes are built in a staging
copy and committed only after enumeration completes, so failed mount setup
cannot leave a partial folder tree. The QEMU smoke creates `/erofs`, mounts the
discovered EROFS service through VFS, and resolves `/erofs/etc` with the
filesystem endpoint. `.agents/BUGS.md` records Finding 27 for the partial-tree
failure and its staged-tree fix. `make test`, `make modules`, and `make check`
pass. VFS file lookup/read routing remains the next filesystem boundary.

## Completed increment: define client-facing VFS file read protocol

Added a bounded path-based read request and reply codec. Clients identify a
directory path and file name; the reply carries total length and one bounded
data chunk, without exposing filesystem-local object IDs. Host tests cover
round trips, malformed payloads, invalid names, and chunk limits. The VFS does
not yet consume the protocol. Next, resolve the requested folder in the global
tree, derive its path relative to the containing mount, and perform filesystem
lookup/read requests on the client's behalf.

## Completed increment: route path-based reads through VFS

VFS now validates the client reply endpoint, resolves the requested global
folder path, finds its nearest mount record, derives a mount-relative path from
the VFS-owned tree, then performs filesystem lookup and chunked read requests.
The client receives total file size and data without seeing filesystem-local
object IDs. `FolderTree::RelativePath` has host coverage for nested paths, root
mounts, and output bounds. The QEMU smoke reads `etc/boot.conf` through VFS
after mounting EROFS and checks the returned bytes. `make test`, `make modules`,
and `make check` pass. Create/write/flush requests and retirement of
transitional kernel file paths remain.

## Completed increment: define block device protocol v1

Added an explicitly encoded block request/reply protocol for geometry, bounded
reads/writes, and flush. A device service is selected by endpoint capability;
requests carry 64-bit block numbers, at most 8 blocks, and up to 4 KiB of
payload. The device validates transfer length against its logical block size
and geometry. Host tests cover geometry/read/write round trips, 64-bit offsets,
malformed fields, and limits. `make test` and `make modules` pass. No device
service consumes the protocol yet; the next step adds a ring-3 RAM block
service and smoke client, then the QEMU `virtio-blk` driver.

## Completed increment: review filesystem and block protocol boundaries

Recorded Finding 28 in `.agents/BUGS.md`: VFS accepted filesystem read data
larger than the client's requested chunk. VFS now rejects overlong service
replies, and the QEMU client checks an exact three-byte read at a nonzero
offset. The block codec review found no additional issues. `make test`,
`make modules`, and `make check` pass. Proceed with the planned ring-3 RAM
block service.

## Completed increment: add ring-3 RAM block service

Added `module/services/ram_block.cpp`, packaged `boot/ram_block.elf`, and
launched the service as a ring-3 process. It registers `ram-block` through
discovery and serves geometry, bounded block reads/writes, and flush over block
protocol v1. The QEMU smoke checks its 512-byte block size and 128-block
geometry, writes a deterministic sector pattern, then reads and compares the
entire block. Storage is volatile and confined to the service's BSS; no
hardware access is involved. `make test`, `make modules`, and `make check`
pass. The next step is a QEMU `virtio-blk` driver using selected per-device
capabilities.

## Completed increment: define the IOMMU-backed device capability and parse DMAR

Recorded the selected boundary in `docs/protocols/device_capability.md`: the
kernel allocates DMA pages and maps only approved pages into the assigned
device's IOMMU domain; no bus-mastering capability is granted before
translation. Added a bounded ACPI DMAR parser for remapping-unit records, with
checksum, structure-length, register-base, and address-width validation. Host
tests cover a valid unit and malformed/unsupported tables. This increment does
not enable VT-d yet. The following increment followed firmware pointers from
the EBDA/BIOS RSDP through RSDT/XSDT, validating table checksums and bounds.
QEMU q35 now boots with Intel VT-d enabled and the kernel reports DMAR parsed.
The bug review found Finding 29: widening the generic page mapper for BAR
addresses would allow unrelated callers to map unmanaged physical addresses.
The fix adds separate device-page mapping entry points and keeps ordinary RAM
mapping capped at allocator-managed memory. The following increment probes
remapping-unit capabilities without enabling translation or granting a device.

## Completed increment: probe the VT-d register unit

The kernel now maps each validated DMAR register page through a device-only
page-mapping API and reads VT-d version, CAP, and ECAP. It requires a valid
version and 39-bit second-level address support before marking the unit
available; it does not set global translation enable or grant any device. The
generic page mapper remains capped at the first GiB of allocator-managed RAM.
Finding 29 caught and fixed an attempted broadening of that generic boundary.
Host parser/capability tests and the QEMU q35 boot check pass.

## Completed increment: enable VT-d with a deny-all root table

For each parsed remapping unit, boot now allocates a zeroed root table, writes
RTADDR, requests root-table activation, and enables translation only after the
hardware reports both RTPS and TES. The empty root has no present bus or device
contexts, so it grants no DMA mappings. QEMU q35 with Intel VT-d reports the
unit probed and deny-all translation enabled while the existing boot smoke
continues to pass. The following increment adds PCI function discovery and a
QEMU virtio-blk endpoint while keeping the device context absent.

## Completed increment: discover PCI functions and the QEMU virtio block device

Added a bounded conventional PCI config-space scanner with host tests for
single- and multifunction devices, absent functions, and output capacity. The
kernel uses config mechanism 1 at boot. QEMU `check` attaches a modern
virtio-blk device with `iommu_platform=on` and a generated 64 KiB disk image;
the kernel discovers bus 0, device 3, function 0. No per-device context is
present yet, so the device remains DMA-blocked.

## Completed increment: define bounded VT-d context and DMA mapping builders

Added pure helpers for legacy-format root/context entries and 39-bit
three-level second-level page mappings. The map helper accepts only aligned
4 KiB IOVA/physical pages and explicit read/write permissions; intermediate
pages come from a zeroing allocator callback. Host tests check entry encoding,
range/permission rejection, successful mapping, and duplicate-map rejection.
The builders are connected to QEMU hardware. The bounded DMAR parser retains
device scopes and selects only a unit that explicitly includes `00:03.0` (or
is include-all). Boot installs its context, invalidates context and IOTLB
caches, and maps one allocator-owned page at IOVA `0x100000`. QEMU passes this
setup check; PCI bus mastering remains disabled and the page is not exposed to
a driver yet.

## Completed increment: install a scoped QEMU virtio DMA context

Extended DMAR parsing to retain bounded device scopes and reject malformed
scope paths. Context setup requires a unique segment-zero unit whose direct
endpoint scope matches the discovered BDF, or an include-all unit. The kernel
installs the per-device context and a 39-bit second-level mapping for one
kernel-allocated page, then completes context-cache and IOTLB invalidation.
QEMU q35 with Intel VT-d confirms the BDF `00:03.0`, domain 1, IOVA
`0x100000`, and mapped physical page. The device still has bus mastering off;
no ring-3 process receives the allocation. Next define and implement the
kernel operations that allocate a DMA buffer, map it into a caller's address
space, and return a scoped device handle before enabling the virtio queue.

## Completed increment: support device handles in process startup

Process handle entries now distinguish endpoints from opaque kernel-assigned
device capabilities. Endpoint syscalls reject device handles, and the kernel
module launch path can install a device handle before writing the existing
startup handle list. Host tests check that a device handle is delivered in
order and resolves only as a device capability. No driver currently receives
one because `virtio-blk` is not implemented; device operations and DMA buffer
mapping remain the next increment.

## Bug review checkpoint: startup handoff bounds

Reviewed scoped DMA context setup and typed device-handle handoff. Finding 30
is an unchecked 64-bit addition when sizing the initial-handle startup block;
fix that before adding DMA syscalls so the new driver handoff inherits a
bounded process-launch path.
