# OOOS Development Plan

This plan turns the current GRUB-loaded x86-64 prototype into the
message-oriented operating system described by `PHILOSOPHY.md` and
`ARCHITECTURE.md`. It distinguishes code that is present and smoke-tested from
the work required to make it a real, isolated operating system.

Each milestone has a concrete implementation path, an explicit boundary for
what is not yet complete, and a reviewable completion condition.

Current priority: implement users, process identity, and permission checks from
`PHILOSOPHY.md`. Keyboard input now works end to end: ring-3 PS/2 and keyboard
modules load from EROFS, the keyboard service loads QWERTY through VFS and
publishes translated events, and VTerm supplies canonical libc `stdin`.
`make keyboard-input-check` verifies typed input and line editing. Additional
layouts and IRQ-backed devices remain future work.
Continue libc work in
parallel where it does not depend on keyboard input. The persistent-disk path
is demonstrated end to end; continue its remaining transaction, namespace,
and hardware-failure milestones after establishing the application ABI.
Preserve folder v3, VFS-file v1, EROFS, and block-protocol v1 behavior while
extending them.
Generic serialization, wire helpers, object policy, and reusable EROFS image
parsing live in `core/`; reusable ELF64 parsing is still a core extraction
goal. The kernel passes selected ring-3 processes a private endpoint
capability for bounded raw reads from embedded boot EROFS. Fix correctness
bugs before adding dependent features.

## Current state at a glance

| Area | State | Main evidence | Next boundary |
|---|---|---|---|
| Boot/build | Prototype complete; shared `core/` runtime and allocator compiled into the kernel | `kernel/boot.S`, `kernel/Makefile`, `core/`, QEMU check | Validate more boot failure modes |
| CPU/interrupts | Basic setup; timer IRQ0 is handled and IRQ1 sends a private typed event to the assigned ring-3 PS/2 driver; other IRQs still reach the fatal path | `kernel/cpu.cpp`, `kernel/timer.cpp`, `kernel/kernel_event_dispatcher.cpp`, `docs/protocols/process_events.md` | Generalize routing to additional device identities and IRQ lines |
| Memory | Physical allocator/mapping with ownership and teardown; kernel uses the core allocator over its fixed arena; ELF-launched user processes get independent contiguous heaps, an eight-page stack, and a guarded seven-page device-DMA window | `kernel/memory.cpp`, `kernel/kernel.cpp`, `kernel/process.cpp`, `kernel/include/ooos/module_abi.h`, `core/allocator.cpp`, `userspace/libc/stdlib.cpp`, `docs/protocols/native_message_abi.md` | Replace fixed kernel BSS arena, add allocator synchronization, and broaden process memory coverage; long-term EFER.NXE and per-page execute permissions |
| Processes | Ring-3 services launch from EROFS; syscall 21 starts ring-3 children from bounded ELF bytes; syscall 22 provides millisecond sleep; kernel process records now attach a user ID and children inherit it; ring-0 remains kernel-only; exited processes are destroyed | `kernel/process.cpp`, `kernel/process_launch.cpp`, `kernel/sleep_queue.cpp`, `kernel/kernel.cpp`, `tests/unit/kernel/` | Distinct account/session identities, process token sets and delegated authority, VFS enforcement, parent-facing wait/join, resource policy, and threads |
| Objects | Generic object IDs, policy types, and field access helpers are in shared core; process-scoped handle tables with rights have host tests | `core/object.cpp`, `kernel/handle.cpp`, `tests/unit/object/`, `tests/unit/kernel/handle_test.cpp` | Actual object store, fields, IDs, and wired capabilities |
| Users and permissions | Core validates token orders, object grants, grant administration, and the public versioned account list. Kernel validates the EROFS bootstrap seed; VFS seeds missing files and loads validated files from writable OOFS `/configuration`. Kernel-issued snapshots carry user IDs and token sets. OOFS v2 objects created through VFS persist immutable `oo.owner` from the trusted creator snapshot in the same journaled create. VFS checks concrete `oo.permissions` on target objects and directory ancestors. Owner OR strongest-token superuser may change grants through revision-checked SetPermissions. Host tests cover owner persistence and managed-field protection; disk libc smoke verifies owner-authorized deny and restore, and `demo-check` confirms child completion. Missing policy grants weakest token, malformed policy denies access. EROFS/v1 remain on default grants | `core/permissions.cpp`, `core/object.cpp`, `core/user_database.cpp`, `kernel/process.cpp`, `kernel/kernel.cpp`, `module/services/vfs.cpp`, `module/services/oofs.cpp`, `module/oofs_volume.cpp`, `docs/protocols/user_accounts.md`, `docs/protocols/permissions.md`, `tests/unit/object/object_policy_test.cpp` | Add non-owner denial and superuser override integration coverage; then add durable account updates, trusted session assignment, resource quotas, and permission-aware service policies |
| Messages | Handle-based endpoints with a 32-slot global endpoint registry, per-sender 64 KiB channels, 64 MiB endpoint limit, dynamic storage, and syscalls 1-24; `CreateEndpoint` returns the receive handle and endpoint ID; blocking send/receive, sender identity, scoped device DMA/PCI/MMIO and legacy port operations, process-local heap growth, trusted service bindings, ring-3 child creation, timer sleep, and deferred private IRQ event delivery | `kernel/message.cpp`, `kernel/native_messages.cpp`, `kernel/syscall_handler.cpp`, `kernel/handle.cpp`, `kernel/process_launch.cpp`, `kernel/kernel_event_dispatcher.cpp`, `tests/unit/kernel/`, `docs/protocols/process_events.md` | Generalize device-interrupt subscriptions and support more IRQ-backed modules |
| Serialization | Allocator-backed values, nested lists/maps, and arbitrary u32-length byte/string values; explicit little-endian encoding; host and kernel smoke coverage | `core/serialization.cpp`, `core/include/ooos/serialization.h`, `core/include/ooos/wire.h`, `tests/unit/serialization/` | Use the codec for OOFS record/value pages and preserve allocator ownership across runtime boundaries |
| Services/VFS | One ring-3 VFS owns global namespace and mount table; v4 implements directory/file Lookup, paged listing with sender-bound CloseList, create-directory/file, sender-bound file tokens, Describe, chunked ReadRange, revision-checked WriteRange/Resize, Close, same-volume Move, and Remove; file IDs are opaque VFS mappings; `FolderTree::Move` preserves IDs and `FolderTree::Remove` rejects nonempty folders; v2 routes these mutations to OOFS under trusted filesystem/block bindings; mount ranges are checked against kernel-issued device identity and overlapping v2 mounts are rejected even through endpoint aliases; a QEMU two-volume, two-boot check mounts `/configuration`, seeds or preserves its EROFS files, then creates, writes, and reads proof files through VFS on both volumes across restart and verifies a moved directory | `module/services/vfs.cpp`, `module/services/oofs.cpp`, `module/services/mount_table.cpp`, `module/protocols/filesystem_v2_protocol.cpp`, `module/protocols/vfs_object_protocol.cpp`, `kernel/Makefile` | Broader mutation failure tests |
| Storage | EROFS is mounted/read through ring-3 VFS; virtio-blk accepts block requests only from kernel-selected OOFS; OOFS probes Flush before writable mounts and VFS rejects overlapping ranges by kernel device identity; QEMU persists files across restart; host integration covers extents, lazy bitmap groups, B+ tree growth, no-space preservation, and journal interruption; VFS v5 exposes sender-scoped transaction tokens and the disk ELF demo verifies staged reads, commit, and abort; OOFS transaction revisions stay at base+1 for existing objects and 1 for newly created objects; VFS computes 128-bit staged-request fingerprints and QuerySave returns fingerprint/outcome from a journaled 128-entry receipt tree across remount | `core/erofs_image.cpp`, `module/services/virtio_blk.cpp`, `module/oofs_journal.cpp`, `module/oofs_disk_format.cpp`, `module/oofs_readonly.cpp`, `module/oofs_volume.cpp`, `module/services/oofs.cpp`, `module/services/vfs.cpp`, `userspace/libc/file_descriptor.cpp`, `tools/oofs.cpp`, `tests/integration/oofs_image_test.cpp` | Add direct VFS conflict/failure/restart tests, transactional directory namespace publication, and device-level interrupted-write validation with suitable flush guarantees |
| Drivers/windowing | Ring-3 VGA text and VTerm launch from EROFS. The kernel routes IRQ1 through a private device-interrupt event; the PS/2 module reads via its bounded port capability and sends scan bytes to the logical keyboard service; the service reads QWERTY through VFS and publishes translated events. VTerm consumes events for canonical stdin; QEMU verifies shifted typing and backspace editing in a disk-loaded application. Set 1 Caps Lock now toggles once per physical press despite typematic make bytes. | `module/services/ps2_keyboard.cpp`, `module/services/keyboard.cpp`, `module/services/virtual_terminal.cpp`, `userspace/examples/keyboard_smoke.cpp`, `docs/protocols/keyboard.md`, `docs/protocols/process_events.md` | Extended-key and driver-failure input tests, generalize IRQ subscription to more devices, additional disk layouts, display recovery, framebuffer, and windowing |
| Executables/compatibility | Partial | Bounded static ELF64 loader and ring-3 EROFS smoke-process launch | General process lifecycle, POSIX layer, later PE/WinAPI |
| Userspace runtime | Static `libooos_userspace.a` adds `CreateProcess`, `SleepForMilliseconds`, VTerm-backed stdout/stderr, canonical VTerm-backed stdin, path-based `remove`, `unlink`, and `rmdir`, and `QueryObjectSave` for durable transaction fingerprints/outcomes; the disk demo reads a repository-built ELF through VFS/OOFS/virtio-blk, starts it as a ring-3 child, checks committed and aborted save receipts, writes via VTerm to VGA text mode, and waits three seconds before exit. `make demo-check` seeds a two-volume disk matching the ABI smoke layout and exercises libc removal | `userspace/libc/terminal.cpp`, `userspace/libc/file_descriptor.cpp`, `userspace/examples/`, `kernel/Makefile`, `README.md`, QEMU `make demo-check` | Parent wait/join, broader libc conformance, Windows enumeration adapters, and standard-stream smoke coverage |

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

## Deferred shared core algorithms

Keep reusable, freestanding checksum/hash and pseudo-random utilities visible
as a future `core/` task. Candidate algorithms include a non-cryptographic
polynomial checksum and a SHA-256 digest, plus a Mersenne Twister generator
for deterministic pseudo-random sequences. Before implementation, identify
consumers and specify the security properties and seed source; a deterministic
PRNG is not an entropy source. EROFS image checksum/digest validation is
deferred; current image validation remains structural.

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
`InterruptDispatch()` handles CPU exceptions and IRQ1; other hardware IRQs
remain fatal. The allocator also assumes one contiguous region below 1 GiB.

### 2A. Interrupt and exception dispatch

1. [partial] Add a common interrupt-frame definition in `kernel/include/ooos/cpu.h` and
   make the assembly stubs normalize error-code and non-error-code exceptions.
   Done for CPU exception vectors 0-31 via `kernel/boot.S` ISR stubs and
   `InterruptFrame`; timer/syscall still use dedicated stubs.
2. [partial] Replace the unconditional halt in `kernel/cpu.cpp` with dispatch
   for exceptions, page faults, timer IRQs, and device IRQs. CPU exceptions
   (0-31) use vector-aware dispatch, timer IRQ0 keeps its dedicated stub, and
   IRQ1 now publishes a typed private device-interrupt event. Other IRQs still
   reach the fatal default stub.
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
   Native syscall 21 now creates ring-3 children from bounded, caller-provided
   ELF bytes; ring-0 creation remains kernel-only. The initial boot-service
   discovery contract is decided in `docs/protocols/service_discovery.md`. The registry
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

1. [done] Move the value model to allocator-backed storage in
   `core/include/ooos/serialization.h` and `core/serialization.cpp`. Values,
   keys, nested list/map nodes, and encoded buffers use runtime-supplied
   allocate/release callbacks. Byte and key fields have no fixed small arrays.
2. [done] Preserve the type/u32-payload-length TLV and little-endian scalar
   values. Map keys now use u32 lengths. Payloads are limited by u32 wire
   lengths and allocator capacity; callers can set a lower node limit, and
   recursion is capped at 128 levels (64 by default). Decode allocates an
   owned document and copies string, byte, and key data into it.
3. [done] Add protocol version and request ID fields to service protocols.
   Folder and file requests and replies carry a version byte (version 1) and a
   u32 request ID. Encoders reject unsupported versions; decoders reject them as
   malformed. Services copy the request ID into the reply.
4. [done] Centralize common wire helpers under `kernel/include/ooos/wire.h` instead of
   repeating ad hoc headers in folder/file codecs.
   `wire::Read16/32/64` and `wire::Write16/32/64` are shared by the folder, file,
   and serialization codecs.
5. [done] Add allocator failure, large value/key, malformed-input, and limit
   tests under `tests/unit/serialization/`; kernel smoke uses the kernel
   allocator and round-trips data larger than the previous fixed value limit.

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
   `docs/protocols/module_abi.md`; startup info version 2, or version 3 with a
   kernel-provided trusted peer ID, is passed in `RDI`.
   `module/` has a freestanding ELF build and ABI smoke example. The
   `userspace/` builds `libooos_userspace.a` with process-local heap
   allocation, sorting/searching, shared memory/string helpers, and native
   syscall wrappers. Application startup and termination conventions remain
   to be specified. A transactional address-space target allocates pages, copies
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
   discovery, deny-all translation, scoped `00:03.0` context, driver DMA
   allocation, config reads, bounded MMIO, and queue-enable DMA checks are
   implemented. `module/services/virtio_blk.cpp` receives the device capability,
   configures an approved split queue, enables bus mastering, reads capacity,
   and publishes block-protocol geometry. It now submits bounded one-at-a-time
   read/write descriptor chains, validates used-ring completion and device
   status, and the ABI smoke writes one sector, verifies a full readback, and
   exercises flush when supported (accepting an explicit unsupported result
   otherwise). Queue failure states are quarantined and valid device-error
   completions advance the request cursor. Still needed: hardware error
   injection and block-backed VFS integration. Keep virtqueue policy in the
   ring-3 module.
   Then add SATA support through ATA PIO or
   AHCI, NVMe over PCIe, and a floppy controller with geometry and media-change
   behavior. Define the exact handle operations and transport with the first
   hardware driver.
5. [design approved] OOFS (Object Oriented File System) uses passive
   dictionary records, one VFS process/endpoint for application requests, one
   OOFS process for all native volumes, and a 64 KiB redo journal with at most
   14 replacement metadata blocks per transaction. The complete proposal is
   `docs/protocols/oofs.md`. Checksums and SHA-256 remain deferred.
6. [partial] Implement OOFS in increments following `docs/protocols/oofs.md`.
   The v4 envelope and mockable dispatcher preserve folder v3 and VFS-file v1;
   directory lookup, paged list, staged create-directory, sender-bound file
   tokens, Describe, bounded ReadRange, and Close are implemented. The kernel
   passes VFS a private process-exit endpoint; VFS uses it to reclaim tokens
   and listing cursors and mark mounts unavailable after driver exit. The v1
   filesystem bridge does not support typed Get.
   The ring-3 OOFS service is bound to VFS, and host tests cover formatted-image
   lookup/list/range reads plus create-directory/file and small write/resize
   persistence across remount. The journal helper writes metadata redo images
   and replays committed state after restart. `oofs format` can build a
   multi-level bitmap index; `oofs format` seeds only group 0. `format-eager`
   remains available for images that need all groups ready before mutation. Mutations
   create one missing group on demand, reserve its bitmap page at the group's
   first block, and journal it with index changes and object/extent metadata.
   Full bitmap leaves and internal roots split with parent propagation. Host
   tests cover a lazy-format group write, remount, image checking, root split,
   and full-parent split. A mutation that needs a second new group is rejected
   intact under the current staging bound. Host fault-injection tests cover
   failure before the commit
   marker and immediately after attempting to flush it; remount sees the old
   or recovered new state, respectively. A real virtio-backed QEMU disk now
   survives a complete guest restart through the VFS-to-OOFS path. Device-level
   interrupted-write validation against a real device or faithful device
   fault model remains outstanding.
   VFS object protocol v5 carries a sender-scoped explicit transaction token;
   Begin/Commit/Abort allocate and retire sender/mount-bound VFS tokens.
   Set, WriteRange, Resize, CreateFile, Lookup, Open, Get, ReadRange, Describe,
   and file Move/Remove route through the validated token. VFS keeps a bounded
   transaction-local index for newly created files so lookup and open can see
   them before commit. Path traversal may use a verified token for namespace
   lookup outside the bound filesystem; mutations and driver reads remain bound
   to the transaction's service and mount incarnation. Abort invalidates mount
   file tokens to discard staged revisions. Directory mutations inside a
   transaction remain unsupported because the VFS folder projection does not
   yet stage and publish those changes atomically. VFS and OOFS now route
   transaction-bound reads through the staged metadata overlay and COW data;
   host tests and the disk demo verify read-your-writes before commit.
   OOFS records each changed object's base revision on its first mutation and
   holds later staged mutations at base+1; newly created records stay at
   revision 1 within their creating transaction. Host tests cover repeated
   writes, Move, and create-then-write. VFS computes an ordered 128-bit request
   fingerprint; OOFS stores it with Commit/Abort outcome in a 128-entry receipt
   B+ tree and journals the receipt with the data commit. Remount tests cover
   lookup, oldest-entry eviction, and journal flush failures. Broader VFS
   transaction conflict/failure/restart coverage remains. Outside
   transactions VFS routes create-file,
   write-range, resize, and same-volume Move.
   Remove and Move name source/parent folders and components at the VFS boundary;
   VFS resolves the source revision and stages folder identity changes until
   OOFS confirms its journaled update. OOFS rejects cycles, name conflicts,
   cross-volume moves, and moves that carry mounted subtrees. Host image tests
   cover file moves, root renames, nested directory moves, cycle rejection,
   remount persistence, and structural checking. Object and directory-index
   leaves now split through full parents and grow roots; stress tests cover
   both full internal-parent cascades and remount lookup. Index-page allocation
   currently uses already indexed bitmap groups; creating a new group while
   growing an index remains pending. Remove atomically
   deletes files and empty directories,
   including extent and bitmap release in the same journal plan; it returns
   `DirectoryNotEmpty` for populated directories. Host tests remove a 5,000-byte
   file and check empty-directory removal, rejection, remount persistence, and
   structural checking. Fault tests interrupt removal before and after the
   commit marker; remount retains the old file or replays the deletion. These
   mutations use expected object revisions. OOFS streams
   copy-on-write through one 4 KiB
   buffer; exact-sized extent descriptors and per-mutation bitmap images use
   the service's core allocator and are freed after each operation. Host
   integration persists three extents across restart and then shrinks and
   verifies the file. Extent leaves now split and propagate separators through
   internal pages, including splitting a full root and creating a new root.
   New and changed tree pages, bitmap allocations, object state, and the root
   catalog are admitted as one journal plan. A mutation that cannot fit the
   14-image journal remains rejected intact. Splits that would divide one
   object's extent records across leaves remain unsupported. The OOFS service
   now stages object revisions and name misses in one per-volume overlay and
   commits one merged plan; host tests cover commit, abort, staged reads,
   remount, rewrite rollback, durable receipt eviction, and journal flush
   failures. Remaining storage milestones: (a) transactional directory
   namespace publication; (b) end-to-end VFS tests for conflicts, failures,
   and restart; and (c) device-level fault-point validation with suitable flush
   guarantees. The persistent virtio restart path is demonstrated by
   `make -C kernel check`; this is a first persistent-disk demonstration, not
   completion of the permanent-storage milestone.
   Do not add process or endpoint state per record.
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

1. Define module discovery, ownership, capability, and request/reply rules in
   `docs/protocols/driver.md`. Text services use private kernel endpoints
   through existing message syscalls; no text-specific syscall was added.
   General timeout and recovery policy remains open for blocking device
   services.
2. [implemented] Ring-3 VGA text and virtual-terminal services under
   `module/` provide the basic display path.
   Applications can send write, clear, and canonical ReadLine requests to VTerm, which owns
   the 80×25 buffer, scrolling, and cursor policy. The VGA service mediates
   text-mode initialization, bounded cell writes, and cursor requests with the
   kernel. Retain COM1 for early diagnostics. libc routes `stdout` and
   `stderr` through VTerm; libc `stdin` asks VTerm for canonical input.
   Framebuffer support waits for boot framebuffer
   discovery.
3. [partial] Specify the keyboard layout file and Set 1 translation foundation.
   `module/keyboard_layout.cpp` validates bounded layout text, rejects duplicate
   keys and invalid Unicode scalars, and tracks Set 1 make/break, E0 prefixes,
   Shift, and Caps Lock. Package the default `us-qwerty` map at
   `/etc/input/layouts/us-qwerty.kbd` in EROFS. The parser is host-tested; it is
   not yet connected to hardware or VFS.
4. [partial] Add process-scoped port-read and port-write syscalls. The PS/2
   capability adapter permits only byte accesses to ports 0x60 and 0x64; host
   tests cover handle ownership, argument ranges, and output memory. The
   kernel assigns this capability at launch. IRQ1 is routed through a private
   event endpoint subscribed by the kernel for the PS/2 process. The kernel
   acknowledges the PIC interrupt and publishes a bounded device event; it
   does not parse scan codes, choose a layout, or emit text. Generalize the
   subscription to other devices and IRQ lines.
5. [partial] `module/services/ps2_keyboard.cpp` is a concrete ring-3 PS/2
   driver. It receives its device handle at launch, configures controller
   translation, filters auxiliary/parity/timeout bytes, waits for kernel IRQ1
   events, drains available bytes, and sends raw Set 1 bytes through the
   bounded driver protocol. Add device hot-unplug recovery.
6. [partial] `module/services/keyboard.cpp` is one logical ring-3 service. It
   loads `us-qwerty.kbd` through VFS into service-owned memory, decodes physical
   transitions, and publishes sender-checked key events. Its 64-event queue
   drops newest input on overflow. Load selected alternate layouts through VFS
   and define how selection is persisted. Keep layout parsing and translation
   out of the kernel.
7. [partial] Connect VTerm and libc `stdin` to the logical keyboard service.
   VTerm implements bounded canonical line buffering, ASCII echo, Enter, and
   backspace, checking one event per request so an idle reader does not hold
   the VTerm loop. Keep raw key events available to window focus/input routing.
   `make keyboard-input-check` injects Shift+K, an extra character, Backspace,
   `eys`, and Enter from QEMU's monitor and verifies that a disk-loaded `fgets`
   program receives `Keys\n`. Add tests for extended keys and
   disconnect/driver failure.
8. Load additional layouts from writable filesystems through VFS, retain the
   EROFS QWERTY fallback, and define how selected layout identity is persisted.
   Add further concrete keyboard drivers as modules behind the same physical
   transition protocol.
9. Implement a tiling window manager in `userspace/`. Support terminal-emulator
   and graphical windows with focus, resize, close, redraw, and input messages.
10. Implement a terminal emulator, then a shell in `userspace/` with command
   parsing, directory/environment state, built-ins, executable lookup, process
   launch, and exit status. Creating a terminal window starts a shell attached
   to its terminal streams.
11. Add QEMU scenarios for driver failure, both window types, terminal-shell
   startup, lifecycle, and input delivery.

### Completion condition

An application can receive terminal input through VTerm backed by a keyboard
service; a window manager coordinates display/input driver processes without
device policy in the kernel. Concrete keyboard devices and layout selection
remain replaceable modules/data.

## Milestone 9: Executable loading, userspace libc, and compatibility layers

### 9A. ELF

1. [partial] Add a bounded ELF64 parser/loader with tests for headers,
   segments, alignment, range checks, permissions, entry points, and malformed
   files. `kernel/elf_loader.cpp` validates static x86-64 `ET_EXEC` images,
   rejects overlapping and writable-executable segments, and transactionally
   sends segments to a load target.
2. Add kernel load targets and an ELF loader service that create an address
   space, map validated segments, create a stack, and start a process using the
   documented module startup ABI.
3. [partial] A libc application ELF is built by the repository toolchain,
   packaged in EROFS, and run through the normal process path. Native syscall
   21 now creates a ring-3 child from caller-provided ELF bytes that the caller
   read through VFS. Replace the remaining hand-written byte-array smoke
   processes in `RunUserModeSmokeTest()` with repository-built test ELFs.

### 9B. Native C runtime and libc

Keep libc in `userspace/`; keep reusable freestanding algorithms in `core/`.
Implement against the native process and message ABI first, with a documented
subset rather than implying full ISO C or POSIX conformance. Use the
application's allocator for dynamically sized runtime values. The kernel's
heap-growth syscall only supplies process-owned pages; allocation policy and
metadata remain in userspace.

1. [done] Make the existing surface buildable and testable as a library.
   Host tests now cover `malloc`, `calloc`, `realloc`, `free`, `qsort`, and
   `bsearch`, including overflow, alignment, zero-size requests, allocation
   failure, and preservation after failed `realloc`. The shared memory/string
   functions have host coverage and matching declarations. Extend coverage as
   the API surface grows.
2. [done] Define native application entry and termination. C applications use
   startup-info v4 with bounded `argc`, `argv`, and environment vectors while
   keeping the module entry in `RDI`; syscall 7 accepts a u32 exit status in
   `RDI`, which is included in private process-exit events. v2/v3 service
   startup remains supported. Constructors, destructors, and `atexit` are
   deferred until static initialization needs are specified.
3. [done] Implement the initial C process runtime. `_start` calls
   `main(argc, argv)` and initializes `environ`; `getenv` reads the startup
   environment; `exit`, `_Exit`, and `abort` terminate through syscall 7.
   Process-local single-threaded `errno`,
   `strtol`, `strtoul`, `atoi`, `abs`, and `labs` are implemented with tested
   error/range behavior. Add TLS when userspace threads arrive. Defer
   floating-point conversion until compiler/runtime ABI requirements are
   known.
4. [partial] Implement native descriptor I/O over service discovery and VFS
   v4. The runtime decodes the startup discovery endpoint, finds `vfs`, and
   supports `open`, `close`, `read`, `write`, `pread`, `pwrite`, and `lseek`
   over sender-bound VFS tokens. Open and Describe return size and revision;
   mutations send expected revisions and refresh metadata before writes.
   Descriptor storage and reply buffers use the userspace allocator; transfers
   are capped at the VFS 12 KiB range limit. `stat`/`fstat` expose fixed-width
   size, file identity, mount instance, kind, and revision. POSIX directory
   iteration uses paged VFS lists and explicitly closes unfinished cursors;
   Windows enumeration adapters and closed-route recovery remain. Preserve
   partial transfer behavior.
5. [partial] Add stdio on top of descriptors and the userspace allocator.
   Implemented: opaque `FILE`, dynamic file-stream buffers, `stdin`,
   line-buffered `stdout`, unbuffered `stderr`, `fopen`/`fclose`, `fflush`,
   `fread`/`fwrite`, `fseek`/`ftell`, `fgetpos`/`fsetpos`, EOF/error
   indicators, `fprintf`,
   `printf`, `vprintf`, `fputc`, `putchar`, `fputs`, `puts`, `fgetc`, `getc`,
   `getchar`, `ungetc`, `fgets`, and bounded
   `snprintf`/`vsnprintf`. Standard output uses VTerm through discovery and
   checks reply sender ownership. `stdin` uses canonical VTerm input backed by
   the logical keyboard service, including line editing and translated
   QWERTY input. Existing-file modes `r`, `r+`, `w`, `w+`, `a`, and `a+` are
   supported, including binary mode markers. Host tests cover buffered input,
   pushback, EOF, and logical position with an in-memory file backend. Add
   standard-stream smoke coverage and settle short-write behavior under
   injected I/O failures. Do not claim
   full ISO C conformance until the required surface is implemented and
   tested.
6. [partial] Build and package small userspace ELF applications with the
   repository toolchain. The libc smoke ELF validates startup, allocation,
   VFS lookup, and the optional disk launch. `make demo` seeds
   `console_demo.elf` as `/storage/console.elf` in OOFS; the smoke application
   reads it through VFS and invokes `ProcessCreate`; the child writes through
   VTerm, sleeps three seconds through syscall 22, and exits successfully.
   `make demo-check` verifies the write, sleep, and process exit path.
   Continue adding VFS-backed descriptor and stream tests, and keep
   compatibility wrappers separate from native libc.
7. Later, add thread-local storage and thread-safe allocator/stdio behavior
   once userspace thread creation and synchronization exist. Keep `pthread`
   and process-control APIs gated on those kernel/service contracts.

### 9C. Compatibility

1. Define a deliberately small POSIX subset in `compat/posix/` implemented over
   native objects and messages.
2. Add wrappers only after the native ABI is stable and document unsupported
   behavior.
3. Keep PE loading behind an isolated loader interface in `loader/pe/`; do not
   add a second kernel API.
4. Defer WinAPI compatibility until ELF, native messaging, and the POSIX subset
   have stable tests.

### Completion condition

Validated ELF applications launch through the process/service path and use a
tested native libc subset for allocation, startup, VFS file I/O, and VTerm
console output. The disk-backed console demonstration is implemented; broader
POSIX/Windows compatibility and process lifecycle APIs remain separate work.
The POSIX subset is documented and tested; PE and WinAPI work have explicit
boundaries and do not leak compatibility policy into the kernel.

## Milestone 10: Users, permissions, and resource policy

The governing model is in `PHILOSOPHY.md` items 34–50. A user and a process
each hold a non-empty set of permission tokens from a configured partial
order. Holding a stronger token implies holding weaker tokens. A resource
grants READ, WRITE, or EXECUTE to a token list; an operation is allowed only
when both the process and its user hold a token at least as strong as one of
the resource's granting tokens. Resource shares are monotone maps over the
same token order and the effective process share is the smaller of the user
and process shares. Identity and authority must come from trusted kernel state,
never a PID, user ID, or token list supplied in a message.

### 10A. Token order and policy primitives

1. [done] Add allocator-free core helpers that validate the configured finite
   token order, test dominance, evaluate a permission grant, and remove weaker
   tokens from a held set. The caller supplies a complete reflexive row-major
   dominance matrix; the current implementation accepts at most 128 tokens
   and identifies the weakest and strongest tokens.
2. [done] Test incomparable tokens, order extrema, malformed/cyclic and
   non-transitive relations, empty and unknown token sets, monotone resource
   tables, and the minimum of user/process shares.
3. [done] Specify the versioned serialized map at
   `docs/protocols/permissions.md`. The build generates the default policy at
   `configuration/permissions.oov` in embedded EROFS; the kernel decodes and
   validates it before any ring-3 process starts and fails boot on malformed
   or unsupported policy. It currently defines only the bootstrap token order.
   User and permission configuration is public under `/configuration`; account
   records may store password hashes only.
4. [done] Add a shared evaluator that requires both the user's and the
   process's token sets to satisfy a resource grant. Cover cases where either
   subject independently denies access. User-token storage and call-site
   integration remain in 10B and 10C.

### 10B. Trusted users and process credentials

1. [partial] `ProcessInfo` carries a kernel-owned `UserId`; root identity 1
   is the bootstrap superuser. A private process-table slot stores the
   bounded user-token snapshot separately so routine `ProcessInfo` copies do
   not copy it. User IDs are monotonic persistent u64 values, never reused,
   and users have one immutable parent. The root process holds
   the root user's validated strongest-token snapshot; children inherit both
   user identity and user-token snapshot. Boot validates the public account
   database, but the process table still initializes only the bootstrap root;
   non-root session assignment remains future work.
2. [partial] Add kernel-owned process token sets and enforce the
   parent-dominates-child rule in `ProcessTable`. Ordinary process creation
   inherits both the parent process set and attached user-token snapshot; the
   kernel-only explicit-token path validates and normalizes process
   credentials. The current ProcessCreate request contains no authority
   fields. VFS receives private snapshots of the live process's user ID and
   both token sets. Persist user-token sets and add a trusted session binding
   before allowing non-root identities.
3. [partial] Host tests cover identity inheritance, authorized and denied
   token delegation, invalid token sets, normalization, and exited-parent
   rejection; access checks cover the inherited user-token snapshot and
   process-token set together. Implement durable account updates and
   authorized session binding, then expose read-only identity queries only
   after authorization is established.
4. [partial] Define version 1 as one public ordered account list in
   `/configuration/users.oov`, separate from permission policy. IDs and the
   next-ID counter use exact u64 bytes; validate root ID 1, monotonic IDs,
   unique names, existing parent links, nonempty normalized tokens, parent
   delegation, absolute home/shell paths, and binary password-hash fields.
   Generate the root-only EROFS seed and validate it during kernel boot. VFS
   seeds missing files into a writable OOFS `/configuration` mount and loads
   the persistent files. The QEMU check mounts separate storage and
   configuration volumes, verifies `users.oov` through VFS, creates and reads
   proof files through VFS on both volumes, and runs twice against the same
   image; both OOFS volumes pass structural checks after each boot. Keep
   authentication and account mutations deferred until
   durable account updates are implemented.

### 10C. Permission enforcement at object and service boundaries

1. [partial] `ObjectRecord` now has bounded READ/WRITE/EXECUTE grant lists.
   Core validates each grant and requires both user and process tokens to
   satisfy the operation. `ProcessTable::CanAccessObject` sources both sets
   from trusted process state, and VFS receives immutable kernel snapshots
   bound to sender process IDs. Use the snapshots at the object access
   boundary. Preserve immutable field and containment invariants; an empty
   grant denies access.
2. [partial] Kernel validates the EROFS bootstrap policy seed. VFS retains the
   EROFS load for bootstrap and has a bounded OOFS loader for persistent
   `/configuration/permissions.oov`; QEMU now exercises it through the real
   VFS-to-OOFS-to-virtio path on two volumes and across restart. This does not
   yet enforce object grants.
3. [partial] VFS now requires a trusted live process snapshot and maps every
   v4 operation plus legacy folder/file requests to READ, WRITE, and EXECUTE
   requirements. The configured weakest token is the implicit grant until
   object metadata is available. Directory traversal requires EXECUTE;
   listing requires EXECUTE and READ; file content requires READ; mutations
   require WRITE and EXECUTE. Close remains available to its token owner.
   VFS uses the core allocator for config documents and reclaims temporary
   serialized input buffers on all read/decode paths.
4. [partial] OOFS rejects callers other than its trusted VFS process, EROFS
   denies callers other than VFS, and virtio-blk denies callers other than
   kernel-selected OOFS. VFS is the only application filesystem route. Next
   check concrete grants for every traversed directory, source and destination
   parents, and target object; test allow/deny behavior and verify denials do
   not mutate persistent state.
5. [partial] Define and decode per-object permissions as the managed
   `oo.permissions` Value map on every object kind: exactly `read`, `write`,
   and `execute` lists of configured token IDs; missing metadata grants the
   weakest token, empty lists deny, and malformed metadata fails closed.
   Implemented in `core/object.cpp` with host coverage. The metadata contract
   is independent of filesystem type so FAT32, ext2, and other adapters can
   preserve it per logical object. OOFS v2 now has an 80-byte B+ tree
   descriptor, 32-byte inline metadata, and high-bit copy-on-write extent
   streams for larger serialized maps. `ReadMetadata` and `SetMetadata`
   round-trip inline and external maps across restart. The image checker now
   validates inline and extent-backed metadata through the shared serialized
   Value decoder and requires a map. v1 is deprecated and has no runtime
   compatibility path. Filesystem v2 and VFS v5 Get/Set now use
   caller-scoped tokens and expected revisions, return serialized Values,
   and reject writes to managed `oo.*` fields. The QEMU two-boot check writes
   and validates a 96-byte field stored in external metadata extents through
   VFS. Remove now gathers file-data and external metadata extents across
   multiple leaves, updates changed separators and predecessor links, unlinks
   empty leaves, keeps sparse nonempty pages, and collapses unary roots in one
   journal transaction with object, directory, and bitmap changes. Tests cover
   multi-leaf removal, root collapse, separator updates when leaves survive,
   restart, and rejection before commit when the leaf mutation exceeds the
   journal budget. Concrete-grant enforcement now issues a uniquely numbered
   filesystem-v2 Get through the shared reply endpoint, verifies the driver
   owner and reply request ID, and releases the decoded value document on
   every path. The QEMU two-boot storage checks pass with this additional
   request active, resolving Finding 110's stall. Add targeted end-to-end
   grant allow/deny tests and verify that denials leave persistent state
   unchanged.

### 10D. Resource limits

1. Load monotone resource-share tables from configuration and validate weak
   and strong bounds. Missing, malformed, or non-monotone policy fails closed.
2. Compute effective limits as the minimum of user and process shares. Begin
   enforcement with heap growth and child process creation, then add permanent
   storage, CPU scheduling, and other resources when their accounting paths
   exist.
3. Test exact limits, exhaustion, parent/child delegation, and cleanup after
   process exit. Do not advertise quotas for resources that are not measured.

### 10E. Account creation and login

1. [partial] The versioned public record shape is specified in
   `docs/protocols/user_accounts.md` and boot validation is implemented.
   Define service protocols and OOFS transactions for creating users,
   changing their metadata, and allocating durable IDs. New users receive a
   home directory and shell; their parent must authorize their token set.
   Superuser is created by the installer or boot image, not through ordinary
   user creation.
2. Add a ring-3 authentication/session service that establishes trusted user
   identity for process creation. Keep password verification outside the
   kernel. Store account and permission configuration publicly under
   `/configuration`; persist password hashes only, never plaintext. Specify
   the hash algorithm, salts, reset, and recovery behavior before implementing
   password-bearing records.
3. Launch the configured shell inside VTerm with standard stream endpoints
   once session identity and child inheritance are enforced. Keep POSIX and
   Windows compatibility identity mappings explicit and tested.

### Completion condition

Every process has a kernel-attached user identity and a validated non-empty
token set. Process creation cannot escalate identity or token authority.
VFS and object operations enforce READ/WRITE/EXECUTE for both the process and
its user, and implemented resource quotas use validated monotone policy. Boot,
account creation, session launch, denial behavior, and persistence have tests;
unsupported credential and resource policies remain explicit rather than
implicitly permissive.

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

1. Complete core token-order and resource-share policy tests and document the
   `/configuration` format, then add kernel-owned process token sets with
   parent-constrained delegation tests.
2. Enforce READ/WRITE/EXECUTE at VFS and object boundaries, including denied
   mutation tests and persistence of permission metadata.
3. Implement boot account policy and a ring-3 account/session service after
   deciding password storage and recovery; then launch the configured shell
   under the authenticated identity.
4. Add resource-share enforcement to heap and process creation, followed by
   storage and CPU only when their accounting paths are ready.
5. Resume OOFS work in Milestone 7 order: transactional namespace publication,
   expanded VFS conflict/failure/restart coverage, then device-level
   interrupted-write validation.
6. Run bug searches after every 3–5 implementation increments, record findings
   in `.agents/BUGS.md`, fix findings before dependent work, and keep code
   quality notes current.

## Completed work summary

The project has working host tests and QEMU smoke checks across the kernel
foundation, shared core helpers, ring-3 module loading, native messages,
service discovery, VFS path reads, EROFS, and the block protocol. Detailed
contracts remain in `docs/protocols/`; incremental history is in Git commits.

Recent storage and driver progress:

- Ring-3 EROFS and VFS services load from embedded EROFS. VFS owns mount state
  and the global folder tree. A ring-3 RAM block service exercises block
  protocol v1.
- The kernel discovers ACPI DMAR, probes QEMU Intel VT-d, enables translation
  with empty deny-all root tables, and discovers virtio-blk at `00:03.0`.
- A bounded DMAR parser retains device scopes. The kernel matches the direct
  `00:03.0` endpoint scope, installs its VT-d context, and maps one
  kernel-allocated page at IOVA `0x100000`. Pure helpers now map and unmap
  4 KiB leaves; context and IOTLB caches are invalidated; bus mastering remains
  disabled.
- Process handle tables distinguish endpoint handles from opaque,
  kernel-assigned device capabilities. The module launcher passes a device
  handle in the existing ordered startup list; endpoint syscalls reject it.
  Syscalls 12 and 13 allocate/map a kernel page in a process and its device
  domain, then release it after unmapping and IOTLB invalidation. PCI config
  reads are bounded to the assigned function; the ABI smoke checks its IDs.
  Boot probes memory BAR sizes with decode disabled, restores BARs and command
  bits, and verifies bus mastering remains off. The kernel parses common,
  notify, ISR, and device virtio capability windows and checks each against its
  probed BAR. Syscalls 15 and 16 provide aligned 1/2/4-byte operations scoped
  to those regions; the ring-3 smoke reads and writes the common feature
  selector. Queue-enable writes are intercepted; split-ring size, alignment,
  overflow, overlap, process/capability ownership, and active DMA mappings are
  checked.
  QEMU confirms unowned ring addresses are rejected. Device mappings use
  write-through and cache-disable leaf flags.
- Findings 29 (generic RAM mapping accepted unmanaged device addresses), 30
  (startup block address overflow), and 31 (missing fence before VT-d
  invalidation) are fixed. Bug search on the bounded MMIO path found no
  additional issue. Syscall 17 changes only the assigned function's bus-master
  bit. Enable requires queue-ready ownership; disable requires queue disable.
  QEMU validates the denied path and configures the driver's queue from
  approved pages before enabling bus mastering. The ring-3 `virtio-blk` service
  reads device capacity, registers `virtio-blk` with discovery, and answers
  geometry, read, write, and flush requests only from trusted OOFS through
  block protocol v1. ABI smoke verifies direct requests are denied; QEMU
  storage tests exercise block I/O through VFS/OOFS. Queue submission is
  serialized, and used-ring ID/length plus device status are checked. Timeout
  recovery remains.
  Exit cleanup disables bus mastering after queue disable, and active-queue
  exit keeps DMA pages reserved.

## Active design constraints

- Services, modules, and drivers run at ring 3 and request hardware operations
  through kernel-assigned per-device capabilities. No user process can launch
  ring 0; no ring-0 driver exceptions are planned.
- DMA pages are kernel allocated, mapped into the owning process and only into
  the assigned device's IOMMU domain. Revoke device mappings before freeing
  pages. Keep bus mastering off until the kernel validates the configured
  virtqueue rings against DMA pages owned by that process and capability.
- VFS owns the global folder tree and mount table. Each filesystem type gets a
  service process; do not create one process per file or mount.
- General serialization/object helpers and reusable ELF/EROFS parsing belong
  in `core/`. Sources for ring-3 components belong under `module/`.
- NX is deferred and remains a long-term goal. Basic correctness and bounded
  authority take priority for current increments.
