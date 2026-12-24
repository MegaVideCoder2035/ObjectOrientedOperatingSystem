# OOOS Development Plan

This plan turns the current GRUB-loaded x86-64 prototype into the
message-oriented operating system described by `PHILOSOPHY.md` and
`ARCHITECTURE.md`. It distinguishes code that is present and smoke-tested from
the work required to make it a real, isolated operating system.

Each milestone has a concrete implementation path, an explicit boundary for
what is not yet complete, and a reviewable completion condition.

Current priority: continue Milestone 7 increments toward EROFS-first boot and
loading services from files. Fix new correctness bugs before new features when
they are found. All findings in `.agents/BUGS.md` are fixed.

## Current state at a glance

| Area | State | Main evidence | Next boundary |
|---|---|---|---|
| Boot/build | Prototype complete; shared `core/` runtime and allocator compiled into the kernel | `kernel/boot.S`, `kernel/Makefile`, `core/`, QEMU check | Validate more boot failure modes |
| CPU/interrupts | Basic setup only | `kernel/cpu.cpp`, `kernel/timer.cpp` | Real exception and IRQ dispatch |
| Memory | Physical allocator/mapping with page ownership metadata, safe freeing, address-space teardown; shared core allocator with bitset chunks and small-portion ledger wired to a fixed kernel arena | `kernel/memory.cpp`, `kernel/kernel.cpp`, `core/allocator.cpp`, `kernel/kernel_allocator.cpp` | Multiboot memory-map parsing, dynamic arena backing, fault teardown, broader mapping tests |
| Processes | Manual user-mode demonstration; exited processes can be destroyed with address-space cleanup; saved user context holds all general registers and iretq fields; scheduler wakeup and state transition validation work with host boundary tests; kernel-only launch contract writes startup info version 2 with initial handles and discovery endpoint ID; ring-0 kernel service processes run with own address spaces and kernel-compiled loops | `kernel/process.cpp`, `kernel/process_launch.cpp`, `kernel/service_process.cpp`, `kernel/service_manager.cpp`, `kernel/kernel.cpp`, `kernel/boot.S`, `tests/unit/kernel/` | General process images, parent-exit policy, and broader scheduling validation |
| Objects | Policy helpers and process-scoped handle tables with rights have host tests | `kernel/object.cpp`, `kernel/handle.cpp`, `tests/unit/object/`, `tests/unit/kernel/handle_test.cpp` | Actual object store, fields, IDs, and wired capabilities |
| Messages | Handle-based endpoints with per-sender 64 KiB channels, 64 MiB endpoint limit, dynamic storage, and syscalls 1-9; `CreateEndpoint` returns the receive handle and endpoint ID; blocking send with sender waitlist, blocking receive with kernel copy; host tests for handles, endpoints, blocking, access rights, and syscall validation; QEMU smoke checks for rejected syscall arguments and discovery/folder routing | `kernel/message.cpp`, `kernel/native_messages.cpp`, `kernel/syscall_handler.cpp`, `kernel/handle.cpp`, `kernel/process_launch.cpp`, `tests/unit/kernel/`, `docs/protocols/native_message_abi.md` | Real service processes over native messages |
| Serialization | Bounded scalar values, lists, and string-keyed maps with explicit wire encoding; shared little-endian `wire.h` helpers; host unit tests under `tests/unit/serialization/` and `tests/unit/protocol/` | `kernel/serialization.cpp`, `kernel/include/ooos/wire.h`, `tests/unit/` | Versioned protocol values |
| Services/VFS | Folder, file, and discovery services run as ring-0 kernel bootstrap service processes with own address spaces, public endpoints, cooperative kernel loops, and ensure_alive supervision; failure side effects, timer clock, startup-info discovery handoff, and QEMU user discovery plus `/erofs/etc/boot.conf` lookup/read and read-only checks work; VFS splits namespace, mount table, driver interface, and POSIX path lookup with mount-aware routing; EROFS is mounted at `/erofs`; chunked file I/O works with file protocol version 2; the in-memory dictionary driver is only for host tests; requester capability tokens and per-driver namespaces are open | `kernel/service_process.cpp`, `kernel/service_manager.cpp`, `kernel/discovery_*.cpp`, `kernel/vfs.cpp`, `kernel/vfs_namespace.cpp`, `kernel/mount_table.cpp`, `kernel/erofs/erofs_file_system.cpp`, `kernel/kernel.cpp`, `kernel/boot.S`, `kernel/timer.cpp`, `tests/unit/kernel/`, `tests/unit/protocol/`, `docs/protocols/` | Requester capability checks and per-driver namespaces |
| Storage | OOOS-defined EROFS version 1 reader and read-only VFS driver; boot mounts the embedded image at `/erofs` first through the file service; create and write return `kReadOnly`; host builder packages checked-in boot files; a bounded ELF64 `ET_EXEC` segment loader and module entry ABI exist, but loading from EROFS and starting module processes remain open | `kernel/erofs/`, `kernel/elf_loader.cpp`, `kernel/include/ooos/elf_loader.h`, `docs/protocols/erofs.md`, `docs/protocols/module_abi.md` | EROFS module loading, process startup, block device, and persistence |
| Drivers/windowing | Not started | No module/ or userspace/ subsystem exists | Separately loaded modules and userspace window manager |
| Executables/compatibility | Partial | Bounded static ELF64 module parser and transactional segment loader; no process startup adapter or compatibility library yet | EROFS module launch, POSIX layer, later PE/WinAPI |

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
   Syscalls 1-9 use per-process handles. Process handle tables are stored in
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

1. [done] Replace the in-memory mock folder and file tables with a working VFS
   while keeping the VFS namespace and bootstrap services in the kernel image.
   The VFS now owns bounded namespace, mount, path, and driver operations.
2. [done] Split folder namespace, mount table, and filesystem driver interfaces
   into `vfs_namespace.h`, `mount_table.h`, and `filesystem_driver.h` under
   `kernel/include/ooos/`.
3. [done] Make path lookup cross mount boundaries and route file operations to
   the mounted service endpoint. Folder path lookup returns the service ID and
   public endpoint ID; the file service checks the folder mount.
4. Requester capability checks are deferred by user decision. Do not trust a
   requester's numeric ID or a payload-supplied object ID as authorization.
5. [done] Define path normalization, root behavior, component limits,
   mount/unmount lifetime, and error propagation in `docs/protocols/vfs.md`.
6. [done] Add chunked read/write requests for larger files. File protocol
   version 2 carries a byte offset and returns each chunk with the file size.
   Payload limits derive from the fixed protocol message size and header sizes.

### Completion condition

A user process creates, looks up, reads, and writes files through messages to a
separate service process. The kernel transports messages but does not perform
filesystem policy or format parsing. The VFS stores real folder and file
behavior rather than fixed mock tables.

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
   yet. Loading from EROFS, process creation, and service registration remain.
   Loaded modules call kernel services only through syscalls, and service
   registration will be a syscall.
2. [done] Implement minimal read-only EROFS under `kernel/erofs/`: bounded
   parsing, version and feature checks, path lookup, entry enumeration, and
   reads. Version 1 uses a custom minimal OOOS format
   (`docs/protocols/erofs.md`). A host image builder, embedded boot packaging,
   boot smoke test, and read-only VFS driver are implemented. Boot mounts EROFS
   at `/erofs` first through the file service; create and write return
   `kReadOnly`. The in-memory dictionary driver is kept only for host tests.
   Loading modules remains open in step 1.
3. Define a block-device message protocol for geometry, bounded block reads
   and writes, flush, read-only/removable flags, timeouts, and errors. Build a
   RAM-backed device module, then a QEMU driver module. Drivers expose blocks;
   filesystem parsing remains in filesystem modules.
4. Add separate controller modules: virtio-blk for QEMU, then ATA PIO or AHCI
   for SATA HDD/SSD, NVMe over PCIe, and a floppy controller with geometry and
   media-change behavior.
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
4. [done] Folder, file, and discovery services start at boot as ring-0 kernel
   service processes with the lifecycle framework, failure side effects, timer
   clock, discovery client handoff, and user-side discovery/QEMU routing.
5. [done] Route one complete user file operation end-to-end through syscalls,
   service messages, discovery, a reply endpoint, and mount routing, and
   replace the mock VFS tables with the split VFS interfaces and POSIX path
   lookup. Chunked file I/O is implemented. Requester capability checks and
   per-driver namespaces remain open in 6B.
6. Only then add persistence and compatibility drivers.

This order closes the prototype's most serious correctness and isolation gaps
before adding devices, windows, executable formats, or API compatibility.

## Completed increment: second review pass bug fixes

A second code review pass found five more issues in `.agents/BUGS.md` and all
are fixed. Service dispatchers now use `ReceiveFitting` and discard malformed,
oversized, or undeliverable client requests without failing the service; the
manager steps treat request-level errors as non-fatal. Both legacy
`BootServiceManager::Start` overloads roll back endpoints, registry entries,
and mounts on failure. Timer ticks that interrupt ring-0 service threads defer
service restarts to the next yield or block point. Kernel service thread stack
allocation failure now frees the page and clears the context. Existing
intermediate page-table entries gain the user bit when a user mapping needs it.

Host tests added: `boot_service_process.client_errors_do_not_fail_services` and
`boot_service_process.legacy_start_rollback`. The boot address-space smoke test
checks supervisor-then-user mapping in a shared table.

`make test` passes with 94 tests. `make kernel` builds `kernel.elf`. `make
check` prints `QEMU boot check passed`. The timer deferral and kernel stack
failure paths were compiled and boot-checked but not exercised at runtime.

## Completed increment: protocol version and request ID

The folder and file protocols now carry a version byte and a 32-bit request
ID in every request and reply. The version is 1 for both protocols. Encoders
reject an unsupported version with `kInvalidRequest`. Decoders reject an
unsupported version with `kMalformed`. Folder and file services copy the
request ID from the request into the reply.

Folder request headers are 19 bytes and replies are 10 bytes. File request
headers are 15 bytes and reply headers are 11 bytes. The maximum encoded
messages still fit in 64 bytes. Host protocol tests and kernel smoke tests
check the new layouts, request ID echo, and bad-version rejection. The protocol
documents in `docs/protocols/` describe the new offsets.

`make test` passes with 23 tests. `make check` passes: the kernel builds and all
QEMU boot markers pass.

Remaining for Milestone 5: none of the implementation steps. Remaining for
Milestone 4/6: stable native message ABI, capability handles, and real service
processes.

## Completed increment: shared wire helpers and protocol host tests

`kernel/include/ooos/wire.h` now provides inline little-endian
`Read16/Read32/Read64` and `Write16/Write32/Write64` helpers. The folder, file,
and serialization codecs use these helpers instead of local copies.

`tests/unit/protocol/folder_protocol_test.cpp` and
`tests/unit/protocol/file_protocol_test.cpp` test encode and decode round trips,
exact wire bytes, all opcodes and status values, maximum name and payload
sizes, null pointers, small buffers, unknown opcodes, bad status values, bad
lengths, truncation, and trailing bytes. `tests/Makefile` builds the protocol
codec objects for host tests.

`make test` passes with 23 tests. `make check` passes: the kernel builds and all
QEMU boot markers pass.

Remaining for Milestone 5: add protocol version and request ID fields.

## Completed increment: protocol decision documents

`docs/protocols/native_message_abi.md`, `docs/protocols/folder_protocol.md`,
and `docs/protocols/file_protocol.md` now describe the current prototype wire
formats, limits, error values, and open decisions. Each document labels the
protocol as a prototype so the limitations are visible. The relevant headers
(`syscall.h`, `folder_protocol.h`, and `file_protocol.h`) link to their
documents.

The documents record that raw endpoint and object indexes are not capability
handles, replies have no request ID, and the receive path copies an in-kernel
structure layout. These remain open Milestone 4 and Milestone 5 work.

## Completed increment: serialization host unit tests

`tests/unit/serialization/serialization_test.cpp` now tests the bounded
serialization code on the host with `make test`. `tests/Makefile` compiles
`kernel/serialization.cpp` as a shared test object and adds the kernel include
path. The tests cover scalar, list, and map round trips, encoded lengths,
malformed inputs (truncated, trailing, unknown type, bad payload length, bad
boolean, invalid map keys, over-limit list elements), invalid encode values,
depth and size limits, and small output buffers. `make test` passes.

The kernel boot smoke test for serialization stays in `kernel/kernel.cpp` as
an integration check.

Remaining: protocol codec tests under `tests/unit/protocol/`, version and
request ID fields, and shared wire helpers.

## Completed increment: host unit tests for core runtime and allocator

`tests/unit/` now provides a small host test harness and unit tests for
`core/runtime.cpp` and `core/allocator.cpp`. `make test` compiles the core
sources with the host C++ compiler and runs the test binaries under
`build/tests/`. The tests cover runtime copy, compare, search, and string
helpers, allocator initialization validation, KiB and MiB allocation and free,
boundary rounding, invalid and double frees, small-ledger allocation, and
forced defragmentation.

The allocator now requests MiB alignment from its `MemoryProvider` so chunk
addresses are naturally aligned; the kernel arena and the test arena use the
same alignment. `make test` and `make check` pass.

Remaining: move serialization, object policy, and protocol tests into
`tests/unit/`, add `tests/qemu/` scripts, and add protocol documents under
`docs/protocols/`.

## Completed increment: shared core runtime and abstract allocator

A new `core/` tree holds pure logic shared by the kernel and future userspace
cstdlib. `core/include/core/runtime.h` and `core/runtime.cpp` provide
freestanding `memcpy`, `memmove`, `memset`, `memcmp`, `memchr`, `strlen`,
`strnlen`, `strcmp`, `strncmp`, `strcpy`, `strncpy`, `strcat`, `strncat`,
`strchr`, `strrchr`, and `strstr`. The code has no kernel or hardware
dependencies and uses no dynamic allocation.

`core/include/core/allocator.h` and `core/allocator.cpp` implement the abstract
allocator. It obtains one contiguous arena from a `MemoryProvider` callback and
stores 1 KiB and 1 MiB chunk bitsets at the start of that arena. Requests up to
800 bytes use a small-portion ledger without rounding sizes to chunks; requests
above 800 bytes and below 900 KiB round up to whole KiB chunks and search the
KiB bitset linearly; requests at or above 900 KiB round up to whole MiB chunks
and search the MiB bitset linearly. Ledger slabs come from the large allocator
in 4 KiB units. The ledger defragments by merging adjacent free portions when
the portion count reaches twice the count after the previous defragmentation,
or when no suitable portion exists. If defragmentation still yields no space,
it adds another slab.

`kernel/include/ooos/kernel_allocator.h` and `kernel/kernel_allocator.cpp`
connect the allocator to the kernel with a fixed 8 MiB BSS arena. The kernel
initializes it after physical memory and runs `RunCoreRuntimeSmokeTest()` and
`RunKernelAllocatorSmokeTest()`. The tests cover runtime helpers, small
allocations, double-free rejection, KiB and MiB allocation/free, boundary
rounding, arena exhaustion, and ledger defragmentation. `make check` passes.

Remaining: replace the fixed kernel arena with Multiboot-reserved memory, add
standalone tests under `tests/unit/core/`, connect the allocator to serialization
and other kernel users, and reuse it in the userspace cstdlib later.

## Completed increment: bounded list and map serialization

`kernel/include/ooos/serialization.h` and `kernel/serialization.cpp` now support
`ValueType::kList` and `ValueType::kMap`. Lists hold up to `kMaximumListElements`
child `Value` pointers. Maps hold up to `kMaximumMapEntries` entries with inline
string keys up to `kMaximumKeyLength` bytes. Decoding stores child values and map
entries in a caller-provided `ValueArena`, with `kMaximumValueNodes` total nodes.

The wire format uses explicit little-endian lengths. Lists contain concatenated
child values. Maps contain a little-endian u16 key length, key bytes, and one
value per entry. Encoding rejects too many elements, too many entries, keys that
are empty or too long, nesting beyond `kMaximumValueDepth`, and total output over
`kMaximumSerializedValueSize`. Decoding also rejects truncated input, bad key
lengths, over-limit nesting, and trailing bytes. Existing scalar encoding is
unchanged.

`RunSerializationSmokeTest()` covers scalar round trips, list and map round
trips, malformed map keys, truncated lists, element-count and depth limits, and
total-size rejection. `make check` passes.

Remaining: protocol version and request ID fields, shared `wire.h` helpers,
and standalone unit tests under `tests/unit/serialization/` and
`tests/unit/protocol/`.

## Completed increment: process state transition validation

`kernel/process.cpp` now gates every `ProcessTable::SetState()` call through
`ValidTransition()`. Runnable can move to running, blocked, or exited; running
can move to runnable, blocked, or exited; blocked can move to runnable or
exited; empty and exited processes reject all transitions with
`ProcessStatus::kInvalidState`. `Scheduler::Enqueue()` now queues an already
runnable process without calling `SetState()` for a same-state transition.

`RunProcessSmokeTest()` covers an allowed blocked-to-runnable transition, a
rejected blocked-to-running transition, and a rejected transition after exit.
`make check` passes.

Remaining: parent-exit policy, shared kernel/user context frame, initial
process/service-launch contract, general process images, and broader scheduler
tests.

## Completed increment: address-space teardown and page ownership

`kernel/memory.cpp` now tracks per-page page-table ownership and active mapping
counts. `FreePage()` rejects page-table pages and still-mapped pages with
`MemoryStatus::kPageInUse`. New APIs `AllocateAddressSpace()` and
`AllocatePageTable()` create validated roots/tables, `UnmapPageInAddressSpace()`
unmaps from a specific root, and `DestroyAddressSpace()` removes private user
mappings, frees page-table pages and the root, and rejects the kernel root.
Mapping APIs validate roots and canonical addresses, and non-kernel address
spaces reject mappings in the shared kernel pml4[0] identity entry.

`ProcessTable::Create()` allocates its root through `AllocateAddressSpace()`.
`ProcessTable::Destroy()` destroys an exited process's address space and frees
its slot. `ExitUserProcess()` now switches to the next address space before
destroying the old one. Boot smoke tests cover page-in-use rejection, canonical
and root validation, private-region enforcement, double destroy, page-count
restoration, and process destruction; `make check` asserts the new marker
"OOOS: address space teardown smoke test passed".

Remaining: Multiboot memory-map parsing, kernel image/boot-table reservation,
large-page handling during teardown, parent-exit policy, process state
transition validation, general process images, and broader scheduler/mapping
tests.

## Completed increment: scheduler wakeup queue membership

`Scheduler::Block()` now removes a process from the runnable queue, and
`Scheduler::Wake()` appends a blocked process before marking it runnable.
`Scheduler::Exit()` also removes queued entries so blocked or exited processes
do not occupy runnable-queue capacity. Queue index adjustment preserves the
next scheduling position after removals. This is an implementation increment,
not completion of Milestone 3B: process resource teardown, broader state
transition validation, and dedicated scheduler tests remain open.

## Completed increment: host boundary tests for object policy, message queues, and scheduler

`tests/unit/object/object_policy_test.cpp` tests public and private read rules
and mutable and immutable write rules. `tests/unit/kernel/message_test.cpp`
tests endpoint creation, table limits, send and receive round trips, send
validation, full queues, polling, waiting, waiter take, ownership, and close.
`tests/unit/kernel/scheduler_test.cpp` tests process creation, privilege and
parent checks, process table limits, state transition rejection, user context
save and load, round-robin scheduling, block/wake queue membership, exit
cleanup, and process destruction.

`tests/unit/support/process_stubs.cpp` provides host stand-ins for the memory
functions that `kernel/process.cpp` calls, so the scheduler tests do not need
hardware page tables. `tests/Makefile` compiles `object.cpp`, `message.cpp`,
`process.cpp`, and the stubs as shared test objects and discovers tests under
`tests/unit/object/` and `tests/unit/kernel/`.

`make test` passes with 40 tests. No kernel behavior changed in this increment.

Remaining for Milestone 0: `tests/qemu/` scripts. Remaining for Milestone 3B:
parent-exit policy, shared kernel/user context frame, initial
process/service-launch contract, and general process images. The next planned
implementation step is capability handles and the finalized native message
ABI (Milestone 4).

## Completed increment: host tests for service registry and folder paths

`tests/unit/kernel/service_test.cpp` now tests `ServiceRegistry` and
`FolderTree` on the host. It covers service register, duplicate, lookup,
permission checks, kernel inspection, unregister, and table-full. It also
covers folder create validation, duplicate names, lookup, child and folder
limits, mount and unmount, and path lookup with absolute, relative, root,
trailing-slash, missing, empty-component, over-length-component, and invalid
argument cases.

`tests/Makefile` compiles `kernel/service.cpp` as a shared test object. The path
checks moved out of `RunServiceSmokeTest()` in `kernel/kernel.cpp` into this
host test. The rest of the kernel smoke test stays as a boot integration check.

`make test` passes with 46 tests. The kernel image still builds with `make -C
kernel`.

Remaining for Milestone 0: `tests/qemu/` scripts. Remaining for Milestone 3B:
parent-exit policy, shared kernel/user context frame, initial
process/service-launch contract, and general process images. The next planned
implementation step is capability handles and the finalized native message
ABI (Milestone 4). That step needs design decisions, so ask the user before
changing `ARCHITECTURE.md`, `PHILOSOPHY.md`, `docs/protocols/native_message_abi.md`,
and the syscall interface.

## Completed increment: native message ABI version 1 and handle table

The user settled the open design decisions. `docs/protocols/native_message_abi.md`
now records version 1 of the ABI: process-scoped handles with never-reused
numbers and dynamic growth, handle rights (send, receive, close, wait),
receiver-owned endpoints with a public flag, per-sender Go-like channels with
reserved space, blocking send and receive, round-robin wakeup, a uniform
status return in `rax`, the new status values (`kInvalidHandle`,
`kClosedHandle`, `kEndpointClosed`, `kInvalidSyscallNumber`, `kOutOfMemory`),
and serialization-based payloads. `ARCHITECTURE.md` and `PHILOSOPHY.md` now
match these decisions.

`kernel/include/ooos/handle.h` and `kernel/handle.cpp` add the per-process
`HandleTable`. It supports rights, separate invalid and closed handle errors,
a never-reused handle counter, dynamic growth through allocation callbacks,
closing one handle, closing all handles, and shutdown. The kernel build
includes `handle.o`. `tests/unit/kernel/handle_test.cpp` adds 6 host tests for
lookup and rights, close and no reuse, dynamic growth, allocation failure,
process isolation, and shutdown plus reinitialization.

`make -C tests test` passes with 52 tests. The kernel image builds with
`make -C kernel`. The handle table is not yet connected to endpoints or user
syscalls at this point in the history; the next increment does that.

## Completed increment: handle-based endpoints and syscalls 1-9

The user decided the remaining gaps: `CreateEndpoint` (syscall 8) creates an
endpoint and returns its receive handle; `OpenSendHandle` (syscall 9) creates a
send handle for a public endpoint or with kernel privilege; each sender channel
reserves 64 KiB; process handle tables live in a separate array indexed by
process ID.

`kernel/include/ooos/message.h` and `kernel/message.cpp` now encode a slot and
generation in each endpoint ID, store one channel per sender, cap each sender
channel at 64 KiB of charged message storage and each endpoint at 64 MiB, copy
messages into dynamic storage through allocation callbacks, and free all
resources on close. Outgoing messages from different senders are received in
round-robin order. `Access` reports whether an open endpoint is public.

`kernel/include/ooos/handle.h` and `kernel/handle.cpp` add
`ProcessHandleTables`, which maps process IDs to lazily created handle tables
and frees them on process teardown. `kernel/include/ooos/native_messages.h` and
`kernel/native_messages.cpp` connect the two layers for endpoint creation,
send handle opening, send, receive, poll, wait, close, and process destruction.

`kernel/kernel.cpp` now routes syscalls 1-9 through `NativeMessages`. `Receive`
uses the new register layout (`rdi` handle, `rsi` buffer, `rdx` capacity, `r10`
length output), `Poll` writes the ready flag to user memory, `CreateEndpoint`
and `OpenSendHandle` write handles to user memory, and unknown syscall numbers
return `kInvalidSyscallNumber`. The user-mode smoke program uses handle-based
syscalls and the boot check passes.

`tests/unit/kernel/message_test.cpp` has 7 host tests for endpoint creation and
close, slot reuse, table limits, send and receive, receive validation,
per-sender channel limits, wait, and allocation failure.
`tests/unit/kernel/native_messages_test.cpp` has 5 host tests for access
rights, handle close and stale errors, process isolation, wait wakeup, and
allocation failure.

`make -C tests test` passes with 59 tests. `make -C kernel` builds the image.
`make -C kernel check` passes through QEMU boot, including the handle-based
user-mode send, receive, wakeup, and exit markers.

Remaining for Milestone 4: blocking `Send` with a sender waitlist, round-robin
wakeups, `kEndpointClosed` delivery to waiting senders, blocking `Receive` for a
small buffer, the process launch contract for initial handles, and syscall-level
integration tests for malformed buffers and stale handles.

## Completed increment: blocking native message send and receive

The user chose to save the full user register frame per process, copy the
payload at block time for blocking `Send`, and let the kernel copy into the
receiver buffer on wake for blocking `Receive`.

`ProcessInfo::UserContext` now holds all 15 general registers plus the iretq
fields. `kernel/kernel.cpp` saves and restores this full frame in syscall and
timer context switches. A wake now stores the result in the saved `rax` of the
woken process.

`kernel/message.cpp` adds a per-endpoint sender waitlist with a copied pending
message per waiting sender. After a receive frees space, waiting senders whose
message fits are queued in arrival order and woken with `kOk`. Closing or
owning teardown wakes waiting senders with `kEndpointClosed`. Blocked receive
stores the caller's buffer and length addresses; a matching send copies the
payload through a `MessageUserCopy` adapter and wakes the receiver with `kOk`.
The kernel adapter switches to the receiver address space for the copy. `Wait`
and blocked `Receive` share the single receiver waiter, and a second waiter is
rejected with `kInvalidMessage`.

`kernel/native_messages.cpp` now returns wake lists and a blocked flag. The
kernel syscall layer wakes every process in the list, sets its saved result,
and schedules it. The user-mode smoke program now includes a blocking `Receive`
completed by a sender in another process.

`tests/unit/kernel/message_test.cpp` has 11 host tests. `tests/unit/kernel/native_messages_test.cpp`
has 7 host tests. `make -C tests test` passes with 64 tests. `make -C kernel`
builds the image. `make -C kernel check` passes through QEMU boot, including
the blocking-receive exchange.

Remaining for Milestone 4: none of the implementation steps. Remaining for
Milestone 3B: general process images, parent-exit policy, and boot-service
discovery.

## Completed increment: process launch contract and syscall-level tests

The user chose the kernel-created initial handle model, a startup info
block in `rdi`, a kernel-only launch API, and both host and QEMU syscall
tests.

`kernel/include/ooos/process_launch.h` and `kernel/process_launch.cpp` add the
kernel-only launch contract. The launcher creates the process and its initial
handles first. `ProcessLauncher::Launch` checks that the process is new and
runnable and that all initial handles are open, writes the little-endian startup
info block (version, handle count, handle numbers) through a memory writer,
sets the first user context (all general registers zero except `rdi` at the
startup info address; `rip`, `rsp`, `cs`, `ss`, `rflags` set by the contract),
and enqueues the process. `ProcessStatus::kInvalidStartupInfo` reports launch
write failures. `kernel/boot.S` `EnterUserMode` now also zeroes the general
registers and loads the initial `rdi`.

`kernel/include/ooos/syscall_handler.h` and `kernel/syscall_handler.cpp` move
syscall argument validation and handle dispatch out of `kernel/kernel.cpp`.
The kernel supplies `UserRangeMapped` as the range check and applies wakes and
blocks the caller for blocked outcomes. The handler also fixes the blocked
`Receive` length output: the user length address now goes to the message layer
instead of a kernel stack address, so the wake copy writes the received length
into receiver memory.

`tests/unit/kernel/process_launch_test.cpp` has 5 host tests.
`tests/unit/kernel/syscall_handler_test.cpp` has 5 host tests for malformed
buffers, stale handles, normal and blocking flow, rights, and unknown syscall
numbers. `make -C tests test` passes with 74 tests.

The QEMU user-mode smoke program gets its initial handle from the startup
info block. The sender process checks the `rax` result of a normal send, a
too-large length, an unmapped poll buffer, a never-allocated handle, a closed
handle, and an unknown syscall number. A mismatch stops that process in a
loop. `make -C kernel check` passes through QEMU boot and matches the new
serial rejection markers.

Remaining for Milestone 4: none of the implementation steps. Remaining for
Milestone 3B: general process images, parent-exit policy, and boot-service
discovery.

## Completed increment: service process framework and service discovery

The user settled the service architecture. The VFS and its root folder and
native filesystem services are part of the kernel image because no file can be
loaded before they work. They still run as separate kernel-level service
processes. Services are message servers with a public listening endpoint.
Clients discover services by name through the kernel-level global registry and
a discovery protocol. The kernel boot service manager starts and supervises
services. A service marked `ensure_alive` is restarted with exponential
backoff capped at 15 seconds. A service without `ensure_alive` is disabled on
failure or exit. Journaling and dmesg-style logging are long-term goals.

`kernel/include/ooos/service_process.h` and `kernel/service_process.cpp` add
the service process lifecycle and restart policy with injected time for tests.
`kernel/include/ooos/discovery_protocol.h`,
`kernel/discovery_protocol.cpp`, `kernel/include/ooos/discovery_service.h`,
`kernel/discovery_service.cpp`, and `ServiceRegistry::LookupEndpoint` add
versioned service-name discovery over the global registry.
`kernel/include/ooos/service_manager.h` and `kernel/service_manager.cpp` add
`BootServiceManager::StartProcesses`: it creates kernel-level folder and
native-fs processes, gives each an owned public endpoint, registers them in
the global registry, mounts the system tree, and starts them under the service
lifecycle manager with `ensure_alive` set.

The decision documents are `docs/protocols/service_discovery.md` and
`docs/protocols/service_lifecycle.md`. `ARCHITECTURE.md`, `PHILOSOPHY.md`,
`docs/protocols/folder_protocol.md`, and `docs/protocols/file_protocol.md`
were updated to remove the old in-kernel C++ service statements and to record
the bootstrap-service, discovery, and restart decisions.

New host tests cover service process lifecycle and backoff, discovery protocol
round trips and validation, discovery service lookups and dispatch, and boot
service process start with folder and file requests. `kernel/kernel.cpp` adds
`RunServiceProcessSmokeTest` and the marker
`OOOS: service process smoke test passed`. `make -C tests test` passes with 84
tests. `make -C kernel` builds the image. `make -C kernel check` passes through
QEMU boot and matches the new marker.

Remaining for Milestone 6B: requester capability checks and chunked file I/O.

## Completed increment: VFS interfaces, POSIX paths, mount routing, and user file flow

The VFS is split into `vfs_namespace.h` (`FolderTree`), `mount_table.h`
(`MountTable`), `filesystem_driver.h` (`FileSystemDriver`), and `vfs.h`
(`VirtualFileSystem`). `kernel/vfs_namespace.cpp` and `kernel/mount_table.cpp`
contain the separate implementations. `FileSystemDriver` uses explicit
function pointers instead of virtual dispatch because the freestanding kernel
does not run global constructors; virtual dispatch left the driver vtable
uninitialized.

`VirtualFileSystem::ResolvePath` implements the POSIX-style path rules from
`docs/protocols/vfs.md`: absolute and relative paths, `.` and `..`, repeated
slashes, trailing slashes for folders, 31-byte component limit, and 44-byte
path limit. It checks mount availability while crossing folders. `FolderService`
now supports `kLookupPath` and returns the target folder, mounted service ID,
and public endpoint ID in the version 2 folder reply. The folder protocol reply
is 18 bytes and version 2. `FileService` uses `object` as the parent folder ID
for create and lookup, rejects folders not mounted to its own service, and
reads and writes through the driver interface.

`BootServiceManager` passes the registry to `FolderService` and updates the
file service ID when native-fs restarts. Host tests cover folder protocol
version 2, namespace and mount table split, POSIX path rules, mount routing,
driver file operations, and a full folder-search plus file create/write/lookup/
read flow through service endpoints. The QEMU user process now discovers the
folder service, resolves `/system/storage`, opens the returned native-fs
endpoint, creates `boot.log`, writes `hello`, looks it up, reads it back, and
exits only after every check passes.

`make -C tests test` passes with 86 tests.
`make -C kernel check` passes through QEMU boot with two user process exits
and no kernel fault.

## Completed increment: ring-0 kernel service processes and discovery routing

The user chose to implement kernel service processes as ring-0 processes with
separate address spaces and kernel-compiled code. The long-term rule is that
only the VFS and EROFS stay kernel-resident; other services move to the loader
when it exists. Discovery and the native filesystem service remain temporary
kernel bootstrap services.

`ProcessInfo` now has a `KernelContext` with saved kernel stack, instruction,
callee-saved registers, CR3, and stack top. `kernel/boot.S` adds
`SaveKernelContext`, `RestoreKernelContext`, and `EnterUserFromKernel`.
`kernel/kernel.cpp` creates a ring-0 thread for each bootstrap service with its
own address space and a physical stack page mapped through the shared kernel
identity mapping. Kernel service threads yield cooperatively to the scheduler;
failed threads block and respawn from the lifecycle start callback.
`TimerInterrupt` calls `ServiceProcessManager::Poll` to restart due services.

`BootServiceManager::StartProcesses` now also starts the discovery service as a
kernel process with its own public endpoint and `ensure_alive` lifecycle entry.
Service dispatch passes a `WakeList`, and the kernel wake sink wakes blocked
user receivers when a service sends a reply.

User process launch now writes startup info version 2. The block includes the
discovery service endpoint ID at offset 8 and moves initial handles to offset
12. `CreateEndpoint` now takes a third argument (`rdx`) and writes both the
receive handle and the endpoint ID. A new QEMU user process reads the discovery
endpoint ID, opens a discovery send handle, creates a public reply endpoint,
looks up `folder`, opens the folder service, sends a folder lookup, checks the
reply, and exits only after every check passes. The kernel boot check now also
matches `OOOS: kernel service process scheduled`.

Host tests cover discovery routing through `BootServiceManager`, thread sink
launch counts, startup info version 2, `CreateEndpoint` output validation, and
kernel context storage. `make -C tests test` passes with 84 tests.
`make -C kernel check` passes through QEMU boot.

## Completed increment: service failure side effects and timer clock

A failed or stopped bootstrap service now tears down its runtime state.
`ServiceCallbacks` has an `on_failure` callback that runs on every failure.
`BootServiceManager` uses start, stop, and failure callbacks to close the
service endpoint, pass the endpoint wake list to a wake sink, unregister the
service name, mark mounts of that service unavailable, and emit one bounded log
line. On restart, the start callback creates a new public endpoint, registers
the name again, restores the mount, and rebinds the mount if the service ID
changed. A controlled stop does not schedule a restart.

`FolderTree` tracks mount availability. `GetMount` returns `kInvalidMount`
while the mounted service is unavailable. `SetMountAvailable` and `RebindMount`
support failure and restart handling. `VirtualFileSystem` exposes both
operations.

The kernel service clock is connected to the timer. `TimerInterrupt` calls
`TimerTick`, `TimerMilliseconds` converts 100 Hz ticks to milliseconds, and
`InitializeTimer` resets the tick count. Host tests cover failure callbacks,
mount availability and rebind, endpoint close wakeups, registry removal, log
lines, restart, and controlled stop. The kernel smoke test checks the same
failure and restart path with the timer clock and records the log line.

`make -C tests test` passes with 84 tests. `make -C kernel` builds the image.
`make -C kernel check` passes through QEMU boot.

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
file. The kernel reader in `kernel/include/ooos/erofs.h` and
`kernel/erofs/erofs_image.cpp` validates the whole image before use and offers
bounded lookup and chunked reads.

The kernel build links `erofs_image.o`. Host test `tests/unit/kernel/erofs_test.cpp`
covers valid lookup and chunked reads, empty images, zero-length files, invalid
paths, invalid reads, malformed superblocks, malformed entries, duplicate
paths, and oversized images.

`make test` passes with 102 tests. `make kernel` builds `kernel.elf`. EROFS is
not yet mounted or connected to boot, `make check` was not rerun after this
increment, and the module entry ABI and service registration syscall are still
open.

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
`kernel.elf`. `make check` passes through QEMU boot. EROFS is not yet mounted
in the VFS. The module entry ABI, ELF loader, and service registration syscall
are still open.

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
module address window, non-overlapping readable load segments, W^X validation,
and an executable entry point. The module entry receives startup-info version
2 in `RDI` and returns a 64-bit exit value. Modules use syscalls and do not
link against kernel symbols.

`kernel/elf_loader.cpp` validates the full image before target mutation, then
passes each load segment through a begin/load/commit callback transaction. It
calls rollback after segment or commit failure. Address-space target policy,
zero-filling, process and stack creation, EROFS file loading, and launching a
module remain follow-up work. Host tests cover valid loading, malformed program
tables, overlapping segments, writable-executable rejection, and rollback.

`make test` passes with 110 tests. `make kernel` builds `kernel.elf` and
`make check` passes through QEMU boot. Module process creation, EROFS loader
integration, service registration, and a userspace build/runtime remain open.

## Completed increment: module source root and ABI smoke image

`module/Makefile` and `module/module.ld` build a freestanding static x86-64
ELF64 executable. `module/examples/abi_smoke.cpp` exports the exact
`ooos_module_main(const uint8_t*)` entry point from the module ABI. The root
Makefile exposes this through `make modules`. `userspace/` is established as
the future application source root; its build/runtime contract remains open.

`make modules` builds `build/module/abi_smoke.elf`. `llvm-readelf` confirms it
is an x86-64 `ET_EXEC` with an executable `PT_LOAD` segment in PML4 entry 1.
This avoids the kernel's shared identity mapping in PML4 entry 0. The image is
not yet packaged into EROFS or started by the kernel.

## Completed increment: ELF loader readability and validation results

`kernel/elf_loader.cpp` now validates each segment in a focused helper and
returns distinct `kMalformed`, `kUnsupported`, `kOutOfRange`, and
`kTargetFailure` statuses. It rejects `p_align == 0`, matching the documented
rule that alignment is one or a power of two. `docs/protocols/module_abi.md`
documents those results, and `.agents/CODE_QUALITY.md` records current
maintenance notes and deferred cleanup.

`make test` passes with 110 tests. `make modules` builds the ABI smoke image,
and `make kernel` builds the freestanding kernel.
