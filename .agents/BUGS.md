# OOOS Code Review Findings

Date: 2026-12-23 (review pass, no code changes made)

## Fixed on 2026-12-24

- Finding 1: `WakeList::Add` returns a bool and sets `Overflowed()` when full.
  `ApplyMessageWakes` panics on overflow instead of dropping a wakeup. Host
  test `message.wake_list_overflow` covers it.
- Finding 2: folder and file name validation rejects `.`, `..`, `/`, `\`, and
  control bytes. Host test `vfs.name_validation` covers it. `vfs.md` updated.
- Finding 3: `UserRangeCheck` has a writable callback. `SyscallHandler` uses it
  for all output buffers, and `KernelWriteUserBytes`/`KernelWriteUserU32` and
  `UserRangeWritable` check the writable page bit. Host test
  `syscall_handler.read_only_output_buffers` covers it.
- Finding 7: `ChargeFor` now charges `sizeof(MessageNode) + length` (16-byte
  header plus payload). `kMaximumMessageSize` is 64 KiB - 16 bytes so one
  full-size message still fits a channel. Message test adjusted, ABI doc
  updated.
- Finding 4: service failure and stop now release the service process and free
  its kernel stack (`ServiceThreadSink::release`). Restart creates a fresh
  kernel process and stack instead of reusing the failed blocked process.
  Child processes are destroyed when the release sink does not do it. A
  service thread can release itself by switching away before destroying its
  address space and queuing its stack page for free after the switch.
- Finding 5: `StartProcesses` rolls back partial startup. It removes
  registered lifecycle entries through the new `ServiceProcessManager::Remove`
  (which stops a running service), destroys created processes, and resets
  registry, VFS, and startup state while keeping the sinks. Host test
  `boot_service_process.rollback_partial_startup` covers this.
- Finding 6: message wake results use `ProcessTable::SetWakeResult`. It writes
  the saved user frame result for user processes, ignores the result for
  kernel processes, and returns an error when a user process has no saved
  context. `ApplyMessageWakes` no longer panics for kernel service processes.
  Host test `scheduler.wake_result` and `service_process.remove` cover the new
  behavior.

All findings are now fixed.

## Second review pass on 2026-12-24

Status: findings 8-12 are fixed on 2026-12-24.

### 8. High: client request errors can fail bootstrap services

- `FolderService::Dispatch`, `FileService::Dispatch`, and
  `DiscoveryService::Dispatch` return an error when a received message is
  malformed, when the request buffer is too small (any message over 64 bytes),
  or when the reply `Send` fails.
- `BootServiceManager::FolderStep`, `FileStep`, and `DiscoveryStep` return that
  error as a step failure. `ServiceProcessManager::Step` then applies the
  failure policy: unregisters the service, marks mounts unavailable, releases
  its process, and restarts it.
- A user process with a public send handle can send a malformed short message,
  an oversized message, or a request with a closed/full reply endpoint to force
  folder, native-fs, or discovery services to fail.
- The dispatchers also use `Receive` instead of `ReceiveFitting`. One sender's
  oversized message at the head of its channel blocks fitting requests from all
  other senders.
- Fixed: all three dispatchers use `ReceiveFitting`, ignore reply send failures,
  and the manager steps treat request-level errors as non-fatal. Host test
  `boot_service_process.client_errors_do_not_fail_services` covers oversized,
  malformed, and closed-reply requests for all three services. Protocol docs
  updated.

### 9. Medium: legacy `BootServiceManager::Start` leaves partial state on failure

- `Start(owner, folder_endpoint, filesystem_endpoint)` registers `folder`, then
  `native-fs`. If the second registration or `MountSystemTree` fails, the
  first registration, created folders, or mounts stay behind.
- `Start(owner, EndpointTable*)` creates two endpoints and does not close them
  if the second create fails or if routing startup fails.
-   The newer `StartProcesses` path has rollback, but this legacy path still
  leaves global state behind.
- Fixed: both legacy `Start` overloads now unregister, reset, or close partial
  state on failure. Host test `boot_service_process.legacy_start_rollback`
  covers endpoint and registration rollback.

### 10. Low/latent: timer poll runs while a ring-0 service step is active

- `TimerInterrupt` calls `g_boot_lifecycle.Poll()` before it checks whether the
  interrupted frame is from user or kernel mode.
- Ring-0 service threads run with interrupts enabled, so a timer tick can run
  `Poll` during a folder/file/discovery step. A restart callback can then
  mutate the VFS, mount table, or registry that the interrupted step is using.
-   Timer-triggered restarts should be deferred while a ring-0 service thread is
  active and run at a safe yield or block point.
- Fixed: `TimerInterrupt` sets a pending flag for ring-0 frames, and
  `KernelThreadYieldCurrent`/`BlockKernelThreadCurrent` run `Poll` at the safe
  point. Documented in `service_lifecycle.md`. QEMU boot check still passes,
  but no host test can exercise interrupt timing.

### 11. Low: `EnsureKernelServiceThread` leaks a stack page on failure

- On first launch, the function allocates a stack page, then sets the kernel
  context and enqueues the process. If `SetKernelContext` or `Enqueue` fails,
  the allocated page is not freed and the process keeps the partial context.
- Fixed: the first-launch failure paths clear the context and free the stack
  page. The kernel builds and the boot check passes; the failure path is not
  triggered by host tests.

### 12. Low/latent: page mappings do not add user permission to existing tables

- `MapPageInAddressSpace` creates new intermediate page-table entries with
  `kPageUser` when the mapping requests it, but `GetTable` does not add the
  user bit to an existing intermediate entry.
- A supervisor mapping created under a PML4/PDPT/PD entry first, followed by a
  user mapping in the same table, produces an effective mapping without
  `kPageUser`. `UserRangeMapped` then rejects that user page.
- Fixed: `GetTable` adds `kPageUser` to an existing intermediate entry when a
  user mapping requests it. `RunAddressSpaceSmokeTest` now maps a supervisor
  page before a user page in the same table and checks effective flags. QEMU
  boot check passes.

## Scope

- Read `.agents/PHILOSOPHY.md`, `.agents/GUIDELINES.md`, `.agents/ARCHITECTURE.md`, and `.agents/PLAN.md`.
- Inspected current implementation in `core/`, `kernel/`, `docs/protocols/`, and `tests/`.
- Ran `make test` (host unit tests): passed (`Host unit tests passed`).
- Did not run `make check` (QEMU) in this pass.

## Overall assessment

- The codebase is directionally aligned with the documented architecture: a small freestanding kernel mechanism, handle-based message transport, bounded versioned protocol codecs, service processes/lifecycle, and a VFS split into namespace/mount/driver layers.
- Strong areas: explicit wire formats (`kernel/include/ooos/wire.h`, protocol codecs), bounded serialization, handle-right checks, endpoint generation IDs, and a growing host-test surface (`tests/unit/` covers core, object policy, handles/messages/native messages, scheduler/process launch, services/protocols/VFS).
- Main cleanliness issue: `kernel/kernel.cpp` is a very large mixed-responsibility file (boot, adapters, kernel-global state, many smoke tests, syscall dispatch, process switching, and a full embedded user-mode smoke program). This makes audit/maintenance harder and blurs “kernel mechanism” vs. test harness.

## Move and allocator review — 2026-12-30

### Findings fixed

- **OOFS Move supplied undersized block buffers.** The mutation workspace
  buffers were initialized for one byte while `ReadVolumeBlock` writes a full
  4 KiB image. Initialize all four staging buffers to the filesystem block
  size. The move integration case now exercises the operation under the normal
  host suite.
- **Same-leaf move journaled only the removal image.** When old and new
  directory keys route to one leaf, the plan must contain the image after both
  removing the old entry and inserting the new one. The integration test moves
  a file between directories sharing a leaf and checks the image after remount.
- **Directory cycle validation rejected valid nested moves.** The previous
  tortoise-and-hare walk treated simultaneous arrival at the root as a cycle.
  A bounded ancestor walk now terminates at parent ID zero or a self-parented
  root and separately rejects reaching the moved object. Tests cover both a
  rejected cycle and a valid directory move into a non-root parent.
- **Root rename tests missed nested directory persistence.** Extend the image
  integration sequence to rename a directory, then move it under another
  directory and check the resulting tree after a fresh mount.
- **Directory removal returned generic conflict for a nonempty directory.**
  Keep a dedicated `DirectoryNotEmpty` result through OOFS, filesystem v2, and
  VFS. The image test checks a populated directory is preserved while empty
  files and directories are removed and remain absent after remount.

### Verification

- `make -C tests test` passed, including OOFS Move/Remove image remount checks,
  populated-directory rejection, the FolderTree removal test, and filesystem
  v2 Move/Remove payload codec coverage. Remove fault tests interrupt before
  and after marker durability and verify old-state retention or recovered
  deletion after remount.
- `make -C kernel check` passed, including module builds and the QEMU boot and
  persistent-disk proof.

### Remaining coverage

- The ring-3 VFS-to-OOFS Move path now has a QEMU two-boot assertion. Broader
  VFS mutation fault tests still need equal client request IDs, stale source
  revisions, route invalidation, and folder identity publication cases.
- Object and directory index splits now propagate through full internal pages
  and grow roots. Host stress tests verify both tree types across remount, and
  five journal flush-failure points verify old-or-new recovery for a combined
  object/directory split. Index growth still needs lazy bitmap-group creation
  when no already indexed group has free space.
- Cross-leaf file and metadata extent removal is covered by the newer Finding
  111 review below.

## Findings (prioritized)

### 1. High: blocked-process wakeups can be silently dropped

- `WakeList::Add()` silently ignores events when full (`kernel/include/ooos/message.h:56-66`, `kMaximumEvents == 32`).
- Endpoint close/release already mutates state before/while emitting wakes: waiters are removed/freed and endpoints are cleared (`kernel/message.cpp:59-108`), but if a wake is dropped the target process is never rescheduled and never gets a result status.
- With current fixed limits (16 processes/endpoints) this is hard to hit, but it is an unchecked invariant and violates the guideline to never silently drop/truncate protocol/control data. A dropped wake would strand a blocked sender/receiver.

### 2. High: VFS/file name validation accepts path-breaking names

- Folder and file name validation only checks non-empty/max length (`kernel/vfs_namespace.cpp:6-14`, `kernel/filesystem.cpp:6-14`). It does not reject `.`, `..`, path separators, or control bytes.
- Create/lookup use this validation directly (`kernel/vfs_namespace.cpp:54-106`, `kernel/filesystem.cpp:34-76`), so namespace entries can be created that are ambiguous with POSIX path semantics implemented by `ResolvePath` (`kernel/vfs.cpp:55-126`).
- This is a namespace integrity/correctness bug at a service boundary; the VFS/protocol layer should reject invalid name components explicitly.

### 3. Medium: user-pointer checks validate mapping/user bit, not writability

- `UserRangeMapped()` checks canonical range and that pages are present and user-accessible, but not writable (`kernel/kernel.cpp:2019-2043`).
- Syscall paths use it for kernel-written user outputs (receive buffer/length, poll/create/open out params, startup-info writes via adapters) (`kernel/syscall_handler.cpp:39-158`, `kernel/kernel.cpp:80-112`).
- Because CR0.WP is not enabled in boot (`kernel/boot.S:55-62`), ring-0 writes to read-only user pages will succeed silently. That weakens address-space protection and makes behavior depend on CR0.WP configuration.

### 4. Medium: kernel service-thread/process cleanup is incomplete on failure/stop

- Kernel service stacks are allocated as raw physical pages on first launch and the address is only kept as `stack_top`; there is no free path (`kernel/kernel.cpp:1314-1347`).
- Service failure/stop tears down endpoint/registry/mount state (`kernel/service_manager.cpp:248-357`), but the service OS process is left blocked and is not destroyed; restart reuses the blocked process/stack (`kernel/kernel.cpp:1349-1420`, `kernel/service_process.cpp:130-205`).
- For the current fixed bootstrap services this is mostly a leak/lifecycle cleanliness issue; it becomes more serious if services become dynamic.

### 5. Medium: partial bootstrap startup is not rolled back

- `BootServiceManager::StartProcesses()` creates kernel processes, stores manager state, registers/starts lifecycle services, then mounts the system tree (`kernel/service_manager.cpp:398-478`).
- On registration/start/mount failure it returns an error without undoing already-created processes, registry entries, endpoints, or started services. Current boot panics on failure (`kernel/kernel.cpp:1657-1665`), so impact is limited now, but the API leaves partial global state behind.

### 6. Low/latent: wake delivery assumes a saved user context

- `ApplyMessageWakes()` always writes the wake status into a saved user context (`kernel/kernel.cpp:2104-2116`), and `SetUserResult()` panics if no user context exists (`kernel/kernel.cpp:2093-2102`).
- Current kernel service threads use poll/yield/block loops (not blocking message syscalls), so this is safe today; but any future kernel-process blocking send/receive would hit a panic on wake.

### 7. Low: message byte accounting slightly undercounts real allocation

- Endpoint quotas charge `ChargeFor(length)` (`sizeof(MessageNode)+sizeof(u32)*2`, min 16) (`kernel/message.cpp:21-25`, `232-309`), but actual allocations are `sizeof(MessageNode) + length` and nodes are freed by that size.
- Accounting is internally consistent (insert/consume use the same charge), but it underestimates real heap use by node-header overhead and makes the configured limits less precise than they appear.

## Notes / non-bugs from inspection

- Did not confirm a “promotion deadlock” suspicion: `DeliverToReceiverWaiter()` only promotes waiting senders after successfully delivering/waking a blocked receiver, and normal receive paths promote only after consuming a message (`kernel/message.cpp:418-520`).
- The declared-but-unused `RemoveSendWaiter()` prototype (`kernel/include/ooos/message.h`) is dead API surface, not a behavior bug.
- No TODO/FIXME/HACK markers were found under `kernel/`, `core/`, or `docs/protocols/`.

## Suggested next checks (no code changes made)

1. Add a unit test that forces wake overflow (or assert the invariant) around endpoint close/process teardown.
2. Add protocol/VFS tests rejecting `.`/`..` and slash-containing names.
3. Add a syscall test for read-only user output buffers (and decide whether to enforce writability in `UserRangeMapped`).
4. Add a service-lifecycle test covering failed `StartProcesses()` rollback/resource ownership.

## EROFS mount increment (2026-12-24)

No new bugs found in the EROFS VFS mount increment. The bootstrap file service
is now registered as `file` instead of `native-fs`; host tests cover EROFS
mounts, read-only create/write, and the test-only dictionary driver.

## ELF module loader review (2026-12-24)

- Finding 13: the first module address window was placed under PML4 entry 0,
  which every non-kernel address space reserves for the shared kernel identity
  mapping. A real module load target could not map or replace those addresses.
  Fixed by moving the version 1 module window to PML4 entry 1 and updating the
  ABI smoke link address and loader tests. `make test` passes, and
  `llvm-readelf` confirms the built module segment is in PML4 entry 1.
- Finding 14: ELF `p_align == 0` was accepted because the alignment check only
  ran for values greater than one. Segment validation also reported invalid
  sizes and unsupported permissions as address-range failures. Fixed by
  rejecting zero alignment, separating validation categories, and testing the
  malformed-alignment and writable-executable flag results. Hardware NX
  enforcement remains a separately documented long-term goal.
- Finding 15: two byte-disjoint ELF segments could occupy the same virtual
  page, but the page target maps complete pages and cannot represent separate
  permissions for those ranges. Fixed by rejecting page-sharing segments
  during image validation before the target begins. A host test covers adjacent
  byte ranges that collide at page granularity.

## EROFS module-load review (2026-12-24)

- No new correctness bugs found in the module packaging, EROFS read, temporary
  address-space mapping, or teardown path. A clean `make clean && make test &&
  make check` rebuild passed and asserted the module-load smoke marker. Findings
  14 and 15 were also exercised by the rebuilt host suite.

## Module launch rollback review (2026-12-24)

- Finding 16: if process creation succeeded but the immediate process-table
  lookup failed, `LaunchErofsModuleProcess` returned without exiting or
  destroying the newly created process. The process and its address space
  would remain allocated. Fixed by exiting and destroying the process before
  returning; failure of either cleanup step now panics as an invariant
  violation. The path cannot be triggered through normal boot inputs.

## Discovery registration lifecycle review (2026-12-24)

- Finding 17: a process could register a discovery name and exit without
  unregistering it. The endpoint closed during message cleanup, so lookups
  returned `kNotFound`, but the registry slot stayed occupied and reduced the
  bounded service capacity. Fixed by removing all registrations owned by the
  exiting process and marking its mounts unavailable before endpoint teardown.
  Host coverage verifies owner-wide removal, and QEMU boots a module that exits
  with a live registration and asserts the cleanup marker.

## Module echo protocol review (2026-12-24)

- No new correctness bugs found in discovery ownership checks, process-exit
  registration cleanup, or the bounded echo request/reply codec. The codec
  rejects malformed lengths, zero reply endpoints, null required pointers,
  and payloads beyond the 56-byte limit. `make test` and `make check` passed.

## Discovery ring-3 prerequisites review (2026-12-24)

- No new correctness bugs found in `ReceiveWithSender`,
  `OpenSendHandleWithOwner`, process-exit event encoding/fanout, or the
  fixed-capacity ring-3 discovery registry helper. Existing syscall 9 behavior
  remains unchanged even when `rdx` contains an invalid pointer. Host tests
  cover immediate and blocked sender identity, endpoint owner checks, registry
  authorization/capacity, and event fanout. `make test` and `make check` pass.
- Process-exit event sends use bounded endpoint queues. Delivery retry under
  indefinite service backpressure remains an explicit future boundary in
  `docs/protocols/process_events.md`.

- Finding 18: the first large-code-model discovery ELF put its `.lbss` registry
  into the executable segment. The service would fault when mutating its
  registry. Fixed the module linker script to place large-model text and data
  sections in the matching PT_LOAD segments, and made `make modules` assert a
  writable segment for discovery. `llvm-readelf -l` confirms distinct R E and
  RW segments.

## Ring-3 discovery boot integration review (2026-12-24)

- Finding 19: boot still started the kernel discovery loop after building the
  ring-3 discovery image. That left clients using the transitional registry
  and would duplicate discovery ownership. Removed the ring-0 discovery
  lifecycle entry and kernel-linked handler, launched the EROFS module as a
  user process, and passed its endpoint through startup info.
- Finding 20: discovery correctly rejected the kernel root sender when it
  tried to register folder/file endpoints owned by their ring-0 service
  processes. The bootstrap path now recognizes the reserved root process as
  registrar while storing the endpoint's actual owner; normal registrations
  still require sender ownership.
- Finding 21: the QEMU smoke path only checked that the kernel emitted a
  process-exit notification, not that ring-3 discovery removed the exited
  module's registration. The user smoke client now looks up `module-smoke`
  after its owner exits and requires `kNotFound`.

`make test` and `make check` pass with the ring-3 discovery path and cleanup
check. Service-process supervision and retry when endpoint event queues remain
full are still open boundaries.

## Kernel boot-image read capability review (2026-12-25)

- Finding 22: `EncodeBootImageReadReply` accepted arbitrary enum values even
  though the decoder accepts only status zero. A caller could therefore encode
  a reply that this protocol's own decoder rejects. The encoder now rejects every unsupported status, and a host protocol test
  covers the rejection.
- No other new correctness issues found in capability ownership, bounded
  offset handling, endpoint reply-owner validation, startup handle delivery,
  or the ring-3 read smoke. `make test` and `make check` passed.

## Ring-3 VFS migration review (2026-12-25)

- Finding 23: discovery and VFS passed a 32-bit stack local to
  `ReceiveWithSender`, whose output is a 64-bit `ObjectId`. The syscall wrote
  eight bytes and overwrote adjacent stack data. Changed sender destinations
  to `uint64_t`; discovery bounds-checks before narrowing the process ID used
  by its registry. Added a bounded retry in the smoke client for VFS
  registration startup ordering. Host tests passed. The new full QEMU smoke
  currently stalls after VFS launch; the outstanding integration issue is
  tracked in `.agents/PLAN.md` and must be resolved before calling this path
  verified.
- Folder protocol version 3 requires mount requests to have no name and
  carries parameter bytes only for mount. Kernel smoke fixtures and protocol
  tests cover the validation and round trip. The ring-3 VFS still does not
  route file operations to filesystem processes; that is the next boundary.

- Finding 24: the built-in QEMU client hand-encoded a version 2 folder
  `kLookupPath` request. Updating the byte array to version 3 added the
  parameter-length header byte, but the send length stayed at 29 instead of
  30. The service rejected the truncated request and the client waited for a
  reply, preventing later module smoke checks. Updated the send length to 30.
  `make test` and `make check` now pass, including VFS folder creation and the
  ring-3 echo path.

## Ring-3 VFS request review (2026-12-25)

- Finding 25: the ring-3 mount handler passed a folder ID directly to
  `MountTable`, which only checks the numeric range. A nonexistent but
  in-range folder could therefore consume a mount slot. VFS now checks the
  folder tree first and replies `kInvalidMount`; the QEMU smoke sends a mount
  to folder 0 and verifies rejection.
- Finding 26: any malformed folder request or invalid reply endpoint made the
  VFS service call its fatal path. A client could terminate the long-lived
  namespace service with one bad message. VFS now drops that request and
  continues receiving. The QEMU smoke sends a malformed request, then verifies
  that a valid mount rejection and folder create still complete.
- `make test` and `make check` pass with both regressions covered.

## Filesystem protocol integration review (2026-12-25)

- Finding 27: the VFS mount handler inserted enumerated directories directly
  into its live global folder tree. If the filesystem process returned an
  error or the tree hit a capacity/name conflict partway through enumeration,
  VFS removed the mount record but left a partial directory subtree visible.
  VFS now copies its fixed-capacity folder tree to a staging tree, enumerates
  there, and commits the copy only after the full recursive pass succeeds.
  The failure path unmounts the filesystem instance and leaves the live tree
  unchanged.
- The QEMU smoke now mounts EROFS through VFS and resolves `/erofs/etc` from
  the VFS-owned tree. `make test` and `make check` pass.

## Filesystem read boundary review (2026-12-25)

- Finding 28: VFS requested a bounded chunk from a filesystem service but
  accepted a decoded successful reply even if its data length exceeded the
  client's requested maximum. A malformed or buggy filesystem process could
  therefore violate the client-facing VFS file protocol's chunk limit. VFS
  now converts an overlong service reply to `kIoError` and returns no data. The
  QEMU smoke also reads a three-byte slice at a nonzero file offset and checks
  its exact length and contents.
- The block protocol codec was reviewed for operation-specific field bounds,
  reply status consistency, and 64-bit block-number serialization. No further
  correctness issues were found. `make test`, `make modules`, and `make check`
  pass.

## IOMMU boot discovery review (2026-12-25)

- Reviewed ACPI RSDP scanning, RSDT/XSDT bounds and checksums, DMAR table
  staging, remapping-unit lengths, and the kernel physical-read limit. No new
  correctness defects were found. Host tests cover a valid synthetic ACPI
  chain and malformed DMAR data; QEMU q35 with Intel VT-d confirms that the
  firmware table is found. Translation is still disabled, so this review makes
  no claim about DMA isolation yet.

## VT-d register mapping review (2026-12-25)

- Finding 29: the first VT-d probe widened `MapPageInAddressSpace` to accept
  physical addresses beyond allocator-managed RAM so it could map the VT-d
  register BAR. That also widened the general RAM mapping API and could let a
  future caller map unmanaged physical memory accidentally. Fixed by restoring
  the RAM limit and adding separate `MapDevicePage` entry points for explicitly
  authorized MMIO mappings. The QEMU smoke verifies the generic mapping rejects
  a 4 GiB physical address while the device mapping accepts and translates it.

## Bounded MMIO review (2026-12-25)

- Reviewed syscalls 15/16, capability dispatch, virtio region offset
  calculation, user read-output validation, and device-page mapping. The
  handler rejects non-device handles, unsupported region types and widths,
  oversized offsets, and invalid output ranges. The callback checks alignment,
  region length, BAR extent, and the physical-address limit before access.
  PWT/PCD are applied only to device leaves. `make test` and `make check`
  passed; no additional finding was identified.

## Queue-gated bus-master review (2026-12-25)

- Reviewed queue-enable interception, split-ring size and address checks,
  process/capability DMA ownership, PCI command updates, queue disable ordering,
  and process exit cleanup.
- Finding 32 (fixed): `ExitUserProcess` ignored failed DMA cleanup and destroyed the
  address space anyway. If bus mastering was enabled, `ReleaseDeviceDmaPage`
  refused teardown while the user mapping was still present; address-space
  destruction could then free that physical page even though VT-d still mapped
  it. Exit cleanup now detaches the CPU mapping but leaves the physical page
  allocated while any IOMMU mapping remains. It retains the address space if
  detachment itself fails. `make test` and `make check` pass; QEMU keeps
  bus-master enable denied because the smoke queue has unowned DMA ranges.

## PCI discovery and deny-all review (2026-12-25)

- Reviewed conventional config-space address construction, multifunction
  scanning, capacity handling, the QEMU device match, and VT-d's empty-root
  startup order. No new defects were found. QEMU confirms `00:03.0` is the
  IOMMU-aware virtio-blk device and the kernel has not installed a context or
  enabled its bus-master command bit.

## Scoped DMA context and device-handle handoff review (2026-12-25)

- Reviewed DMAR scope bounds and exact direct-BDF matching, context-table
  indexing and present-bit publication, invalidation order, and separation of
  endpoint and device handles. No DMA mapping escaped the selected device
  domain in the reviewed path; QEMU still leaves bus mastering disabled.
- Finding 30: `ProcessLauncher::Launch` adds the variable initial-handle list
  size to `startup_info_address` without checking 64-bit overflow. A wrapped
  address could direct the kernel memory writer into an unrelated low user
  mapping. Fixed by checking the complete startup block extent before writing
  any field. A host regression test confirms a near-`UINT64_MAX` address is
  rejected with zero memory-writer calls.
- The ABI smoke now receives and releases one page. No block driver or
  virtqueue uses the capability yet.

## Ring-3 DMA callback review (2026-12-25)

- Reviewed device-handle resolution, page ownership records, process-exit
  cleanup, user-address bounds, IOVA uniqueness, and QEMU allocation/release.
- Finding 31: second-level PTE updates were followed by MMIO invalidation
  commands without an explicit memory fence. Fixed by issuing `mfence` before
  context-cache invalidation; both map and teardown use this path. QEMU
  allocation/write/free smoke and host tests pass.

## Virtio-blk request review (2026-12-25)

- Finding 33 (fixed): `kYield` switched to another user process without
  replacing the syscall number in `RAX` with a success result. A ring-3 block
  driver checking the yield result therefore abandoned a submitted request
  after its first cooperative yield. `SyscallDispatch` now returns `kOk` for
  yield before saving the context. The virtio-blk QEMU smoke completes a
  one-sector write and verifies its full readback; `make -C kernel check`
  passes.

## Virtio-blk completion review (2026-12-25)

- Finding 34 (fixed): after the used index advances, a nonzero device status returns
  `kIoError` before incrementing the driver's used-ring cursor. The device has
  consumed the descriptor, so a later request compares the new device index
  against a stale cursor and cannot make progress. The following bug-fix
  increments the cursor for valid failed completions and quarantines the queue
  after timeout, notification failure, or malformed completion metadata. Host
  and QEMU checks pass for the normal path; QEMU does not currently inject
  device completion errors.

## OOFS object-envelope stack review (2026-12-25)

- Finding 35 (fixed): the initial v4 request/reply structs embedded 16 KiB
  payload arrays. The ring-3 VFS placed those structs and receive/reply buffers
  on a small user stack, causing a page fault during boot. Protocol messages
  now use bounded views into the received frame, and the VFS's large message
  buffers live in static storage. Host tests and `make check` pass; the existing
  EROFS and virtio-blk smoke paths still run.

## OOFS directory operation review (2026-12-26)

- Finding 36 (fixed): adding `kReadOnly` and `kTableFull` extended the public
  v4 status range, but the codec and dispatcher still rejected values above
  `kIoError`. A read-only filesystem response was therefore dropped and the
  client waited forever. Both range checks now include the new statuses;
  protocol round-trip and QEMU checks pass.
- Finding 37 (fixed): the VFS ELF grew beyond the kernel's 128 KiB boot-image
  staging buffer after adding v4 handlers. Increased the bounded image buffer
  to 256 KiB; EROFS image validation, module loading, and the QEMU boot check
  pass with the current 140 KiB VFS image.

## Allocator-backed value codec review (2026-12-26)

- Finding 38 (fixed): decoding into an already-owned `ValueDocument` or
  encoding into an already-owned `SerializedValue` would overwrite its pointer
  and leak the prior allocation. The APIs now reject a live output; callers
  release it with the allocator that created it before reuse.
- Finding 39 (fixed): making container counts allocator-backed removed the old
  fixed nesting limit, which could let hostile input recurse until stack
  exhaustion. Decode and encode now enforce a 128-level hard cap, with a
  lower default of 64. Large byte strings and keys remain allocator-bound.

## VFS file-token and range-read review (2026-12-26)

- Finding 40 (fixed): the filesystem bridge created a fresh service handle and
  reply endpoint for every call. A v4 range read over filesystem v1 may need
  hundreds of 45-byte calls, so one client request could exhaust VFS's
  monotonic handle table and endpoint slots. VFS now reuses one reply endpoint
  and caches at most one send handle per driver endpoint (16 total). This
  preserves synchronous request correlation while keeping resource use
  independent of range length.
- Finding 41 (fixed): the shared filesystem reply endpoint originally matched
  only request IDs. Another process that learned the reply endpoint could
  race a response with a copied request ID. VFS now records the configured
  endpoint owner and receives the actual sender with each reply before
  accepting the response.

## Userspace heap and runtime review (2026-12-26)

- Reviewed ELF heap bounds, page-rounded syscall growth and rollback, allocator
  arena setup, malloc alignment and size arithmetic, calloc overflow handling,
  realloc failure preservation, and shared runtime helpers.
- Finding 42 (fixed): `core/runtime.cpp::memmove` compared unrelated object
  pointers directly to choose copy direction. C++ does not provide a portable
  ordering for unrelated pointers, even though the operation is valid for
  disjoint objects. It now compares their integer address representations.
  Userspace and kernel compile checks passed; no tests were run.

## VFS opaque file identity review (2026-12-26)

- Reviewed VFS identity keying and capacity, driver reply type checks, EROFS
  lookup behavior, mount-instance separation, and the relationship between
  file IDs returned by lookup and IDs consumed by read.
- Finding 43 (fixed): the EROFS service reconstructed its local file ID by
  searching for the first entry with the same data offset and size. Distinct
  empty files can share both values, so lookup could return the wrong object
  and VFS could assign them one opaque identity. `ErofsFile` now retains the
  exact entry index through path lookup, and the service uses it directly.
  Module and kernel compile checks passed; no tests were run.

## Filesystem v2 codec review (2026-12-26)

- Reviewed v2 header offsets, exact message lengths, operation/status ranges,
  field-key encoding, Value TLV lengths, and VFS file identity lifetime.
- Finding 44 (fixed): the public Patch and generic Value payload validators
  checked TLV structure but did not independently enforce the maximum frame
  payload size. They now apply the request and reply header-specific limits.
  The module build passed; no tests were run.

## Filesystem v2 operation validation review (2026-12-26)

- Reviewed operation/header combinations, expected-revision enforcement,
  transaction IDs, component constraints, and range payload limits.
- Finding 45 (fixed): ReadRange and WriteRange checked requested byte counts
  but did not reject `offset + length` overflow. The shared v2 request
  validator now checks the end offset before dispatch. The module build passed;
  no tests were run.

## Kernel event delivery review (2026-12-26)

- Reviewed subscription ownership, event masks and payloads, queue compaction,
  deferred retry behavior, sender identity, and process-exit teardown.
- Finding 46 (fixed): `KernelEventDispatcher::Pump` treated a transient
  `kOutOfMemory` from nonblocking endpoint delivery as a permanently closed
  subscriber, clearing its subscription and queued events. It now retains
  those events for a later syscall-boundary retry.
- Finding 47 (fixed): the dispatcher accepted unsupported subscription mask
  bits and malformed typed event payloads. Subscriptions now reject unknown
  event kinds, and publishing validates the process-exit or filesystem-binding
  payload before queueing it.
- The kernel rebuild passed after these fixes; no tests were run.

## Filesystem v2 VFS dispatch review (2026-12-26)

- Finding 48 (fixed): CreateDirectory on a v2 mount fell through to the v1
  filesystem bridge. Since v2 endpoints have no v1 trusted binding, VFS
  returned `kIoError` without sending a request. The VFS now returns the
  explicit `kUnsupported` status until transactional v2 mutation dispatch is
  implemented. The module build passed; no tests were run.

## OOFS checker and block binding review (2026-12-26)

- Finding 49 (fixed): the B+ tree page decoder rejected every zero-entry leaf,
  but the specified bootstrap image uses an empty root leaf for its directory
  index. The decoder now accepts an empty leaf only when traversal identifies
  it as the tree root; empty non-root leaves remain invalid.
- Reviewed the host tree walk for global page reuse, child separator bounds,
  leaf-chain order, directory parent/link consistency, object parent cycles,
  extent coverage, and physical overlap. Reviewed block registration for
  handle ownership, endpoint ownership, kernel-derived device identity, and
  VFS invalidation on owner exit. No additional correctness issue was found.
- The checker and ABI builds were run; no tests were run.

## QEMU check stack fault review (2026-12-26)

- Finding 50 (fixed): `make check` faulted in a VFS object handler because the
  ELF launcher mapped a one-page user stack while optimized request dispatch
  used a larger frame. The launcher now maps eight stack pages. The fixed
  seven-page virtio DMA window moved down to leave a guard page, and heap growth
  ends below the complete reserved region.
- `make check` passed after the change. No host unit tests were run.

## OOFS service integration review (2026-12-26)

- Finding 51 (fixed): launching the OOFS service exhausted the kernel's
  16-slot global endpoint registry during the existing ABI smoke. Its next
  `CreateEndpoint` failed and the smoke process halted. Raised the bounded
  registry to 32 live endpoints and documented the limit.
- Finding 52 (fixed): the OOFS reader returned cursor zero for a final
  nonempty directory page, while VFS requires every successful page cursor to
  advance. Successful pages now return the next ordinal; a subsequent request
  reports `kEnd` when exhausted.
- Reviewed the new v2 request sender check, reply endpoint owner check, block
  reply sender/request-ID matching, mount geometry checks, and read-only status
  handling. No other issue was found. `make check` passed; no host unit tests
  were run.

## OOFS formatted-image and journal review (2026-12-26)

- Finding 53 (fixed): `ReadRange` selected the first extent whose start was at
  or after the requested offset, so a read beginning inside an extent failed
  as malformed. It now selects the predecessor extent when needed.
- Finding 54 (fixed): directory enumeration compared a parent-only seek key as
  a full `(parent,name)` key and returned end before the first child. It now
  filters entries by parent ID while walking the leaf chain.
- Finding 55 (fixed): `tests/unit/kernel/service_test.cpp` still used the old
  mount-table signature after protocol version became a required argument.
  Updated the test calls. The OOFS image and journal host tests pass; the full
  suite is being rerun.

## OOFS mutation and boot-image review (2026-12-27)

- Finding 56 (fixed): the new writable OOFS service ELF exceeded the kernel's
  256 KiB staging buffer, so the EROFS boot-image smoke rejected the module
  before launch. Raised the bounded OOFS image buffer to 512 KiB; `make check`
  now reaches and passes the full QEMU smoke.
- VFS mutation dispatch now fences a mount after an ambiguous create/write/
  resize result, and v4 payload tests cover the revision-bearing request shape.
  The volume writer is still limited to one allocation bitmap group and one
  4 KiB file extent; these are known scope limits, not claims of full OOFS
  completion.
- `make -C tests test`, `make -C module all`, and `make check` pass.

## Boot module staging review (2026-12-27)

- Finding 57 (fixed): each embedded module had a static maximum-size staging
  array in kernel BSS. New OOFS growth exceeded its chosen cap and required
  increasing that arbitrary ceiling. The kernel now allocates the validated
  EROFS file size, launches from the temporary bytes, and frees the buffer
  after the ELF loader has copied its segments into the process address space.
- Reviewed all boot module launch sites for source-buffer lifetime and
  allocation cleanup on load and address-space allocation failures. `make
  check` passes; host tests are rerun for this increment.

## OOFS bitmap allocation and VFS session review (2026-12-27)

- Finding 58 (fixed): after a successful write or resize, only the mutating
  open token received the new file size and revision. Other tokens for the
  same object then compared reads against stale size metadata. VFS now updates
  every live token for that mount/object after the driver confirms commit;
  clients that submit an old expected revision still receive `Conflict`.
- Bitmap-group review: the formatter now initializes all groups in its
  single-leaf index capacity, and the writer finds and journals allocation
  changes in different groups. Host coverage fills group 0, allocates the
  replacement data block in group 1, remounts, and reads the new contents.
  Creating omitted groups and splitting the bitmap index remain planned work.
- Finding 59 (fixed): the volume mutation path rejected every file larger than
  one filesystem block even though the disk format supports multi-block
  extents. Writes and resizes now stream copy-on-write data with a 4 KiB buffer
  and update the extent's block count and final-byte length in the journal.
  Tests cross a block boundary and persist 64 KiB through process restart. The
  one-contiguous-extent/one-bitmap-group policy remains an explicit limit.
- Finding 60 (fixed): increasing per-volume mutation workspace made whole
  `MountState{}` resets materialize a roughly 57 KiB temporary on the 32 KiB
  service stack. Unmount and failed mount now clear routing fields in place;
  the serialized OOFS request loop shares one bounded mutation workspace across
  mounts. QEMU boot passes with the enlarged volume implementation.
- Finding 61 (fixed): the OOFS service object rule omitted `oofs_volume.h`, so
  incremental builds could link a caller using the old embedded `OofsVolume`
  size to methods compiled with the new layout. Added the header dependency;
  the service object is rebuilt when the volume layout changes. The full host
  test suite and `make check` pass.
- Workspace review: mutation scratch is now caller supplied instead of static
  BSS storage. The service obtains it from its process heap at startup; host
  coverage verifies a volume without a workspace refuses mutation before
  touching the image. No additional correctness finding was identified.
- Journal-boundary review: injected a flush failure after journal images but
  before the marker, then after writing the commit marker. Remount preserved
  the old file in the first case and replayed the new file in the second. This
  is callback-backed host coverage; persistent QEMU restart and real device
  interruption remain untested.
- File-backed journal review: repeated both marker-boundary failures against
  formatter-created disk images. Separate processes verified the old view
  before the marker and recovered new view after it, then `oofs check` accepted
  both images. This exercises image persistence across process exit but does
  not establish cache flush or power-loss behavior of a physical device.

## OOFS formatted-image integration review (2026-12-27)

- Finding 62 (fixed): writing the first non-empty file on a freshly formatted
  volume allocated an extent-tree page but did not insert the initial extent
  or persist the new root pointer in the catalog. Existing mutation tests
  started from an image that already had an extent root, so they missed this
  path. A formatter-to-volume integration test now fills a real 128-block
  image with 26 four-block files, verifies every byte from a fresh process,
  checks that a no-space copy-on-write attempt preserved the old contents, and
  runs the image checker. All steps pass. This checks a formatted image across
  process restart; it is not a power-loss durability test.
- Finding 63 (fixed): the full-volume integration fixture sized its stack
  payload from the maximum mutable file size. Raising the extent ceiling made
  that test reserve 128 MiB on the stack. The fixture now uses an explicit 16
  KiB payload and a separate 64 KiB sparse-resize test verifies block-streamed
  persistence across process restart.

## OOFS multi-extent mutation review (2026-12-27)

- Bug search: reviewed extent collection, group-run allocation, block streaming,
  extent-leaf replacement, journal admission, and the formatted-image restart
  path. The 128 MiB boundary test creates two extents, verifies bytes across
  the boundary after restart, shrinks the file, and verifies the resulting
  one-extent file after another restart; `oofs check` accepts the image. No new
  correctness finding was identified. At the time of this search, mutation
  supported at most two extents in one extent-tree leaf. A later increment
  expanded staging to multiple extents while keeping tree splits, on-demand
  bitmap groups, and hardware power-loss validation outstanding.

## OOFS allocator-backed extent growth review (2026-12-30)

- Bug search: reviewed size rounding, allocator failure/cleanup paths, extent
  collection, bitmap cache admission, and journal sizing. The implementation
  now covers three extents across restart and shrink, with the host image
  checker validating the resulting disk state. A journal-plan boundary test
  accepts 14 metadata images and rejects the 15th. No new correctness defect
  was found. B+ tree splits remain unsupported, so files whose extent records
  need another extent leaf are not writable yet. The current tree also cannot
  grow its bitmap index after format.
- Documentation finding (fixed): `filesystem_service.md`, `CODE_QUALITY.md`,
  and the older two-extent review described the pre-change file limit as
  current behavior. Current bounds now point to the one-leaf extent index and
  the 14-image journal limit.

## Virtio smoke image reuse review (2026-12-27)

- Finding 64 (fixed): `build/kernel/virtio-test.img` could outlive a change to
  the configured image size. Make considered the existing file up to date, so
  the ABI smoke test observed 1,024 sectors while expecting 128 and halted
  before the persistent mount path. The image target now depends on a phony
  force prerequisite and is recreated on each check. Two consecutive
  `make -C kernel check` runs passed with a 65,536-byte test image.

## VFS-to-OOFS virtio persistence review (2026-12-27)

- Finding 65 (fixed): the v2 VFS mount path published a stale staging folder
  tree after a successful lazy OOFS mount. A folder created immediately before
  the mount then became invalid. Seed the staging tree from the current tree
  before publishing the v2 route.
- Finding 66 (fixed): successful virtio writes reported zero transferred bytes,
  although OOFS verifies completion against the full write length. The journal
  treated the first metadata write as an ambiguous outcome. Successful reads
  and writes now report the requested byte count; flush reports zero.
- Finding 67 (fixed): VFS encoded the filesystem v2 read-range length into a
  two-byte scratch buffer, while the codec emits a u32. VFS now provides the
  complete four-byte payload buffer.
- Finding 68 (fixed): VFS rejected OOFS read replies because it required a
  logical-size field that the read operation does not return. It now validates
  the returned object ID and exact requested byte count.
- Finding 69 (fixed): journal recovery and read-view mount used several 4 KiB
  local arrays. The nested mount path overflowed the ring-3 OOFS stack. These
  buffers now use scratch within the caller-allocated mutation workspace.
- Finding 70 (fixed): kernel Make did not list OOFS journal and volume sources
  as dependencies of the embedded OOFS ELF. A changed service could remain
  stale in the boot image. The target now names the relevant sources and
  headers.
- Finding 71 (fixed): the persistent-image verifier classified its own mode as
  a small fault-injection fixture and tried mounting the 128-block image as 32
  blocks. The verifier now uses the formatted image geometry.

The QEMU check now mounts a formatted virtio disk through VFS and OOFS, creates
and writes a file through VFS, verifies the image, restarts QEMU with the same
disk, reads the file through VFS again, and verifies the image a second time.
Both guest boots and host image checks pass. Device-level interrupted-write
testing remains outstanding.

## Userspace libc descriptor and stream review (2026-12-28)

- Reviewed VFS discovery, sender-bound descriptor tokens, path traversal,
  expected-revision refresh, create/exclusive-create/truncate behavior, stream
  buffering, and format argument handling.
- Finding 72 (fixed): `vfprintf` measured formatted output and then formatted
  it again using the same `va_list`. The first pass consumes the argument
  cursor, making the second pass invalid. It now copies and ends an independent
  `va_list` for each formatting pass.
- Removed a duplicate zero-length check in `write`; no behavior changed.
- No other correctness issue was confirmed in this review. VFS open-token
  exhaustion after a client loses a reply remains a lifecycle limitation: the
  VFS reaps tokens when the client exits, but libc cannot reconcile a lost
  synchronous reply within the current request protocol.

## Userspace metadata and directory iterator review (2026-12-28)

- Reviewed Describe identity lookup, fixed-width stat projection, list-page
  bounds and names, cursor sender ownership, and iterator close/rewind paths.
- No new correctness finding was confirmed. Legacy filesystem listings may
  report file inode zero because the v1 enumerate reply has no stable object
  identifier; native OOFS listings use VFS-scoped identities. Closing an
  iterator releases a known cursor. If its first page reply is lost, only
  process-exit cleanup can reclaim the server-side cursor under the current
  synchronous request protocol.

## VGA, virtual terminal, and libc output review (2026-12-28)

- Finding 73 (fixed): VGA and VTerm stored `ReceiveWithSender` output in a
  `uint32_t`, while the syscall writes an eight-byte `ObjectId`. This could
  overwrite adjacent stack data and truncate sender checks. All sender outputs
  now use `uint64_t`.
- Finding 74 (fixed): libc stored the VFS owner returned by
  `OpenSendHandleWithOwner` in a `uint32_t`; the kernel writes an eight-byte
  owner value. The owner is now full-width, and VFS replies are checked with
  `ReceiveWithSender`.
- Finding 75 (fixed): the discovery registry stored process owners as u32 and
  rejected or narrowed full-width process IDs. Owner storage and APIs now use
  `uint64_t`, matching kernel `ObjectId` and private process-exit events.
- Finding 76 (fixed): libc accepted a VFS reply by payload and request ID
  without checking the kernel-reported sender. It now requires the owner
  captured when connecting to VFS.
- Finding 77 (fixed): normal `exit` did not flush buffered stdio. It now calls
  `fflush(nullptr)` before process termination; `_Exit` and `abort` retain
  immediate termination behavior.
- Finding 78 (fixed): standard streams and formatted output were still absent
  after VTerm became available. libc now initializes stdin/stdout/stderr,
  routes stdout/stderr to VTerm, and provides printf-family and basic string
  output functions. stdin reports `ENOSYS` pending keyboard input.

Module, userspace, and kernel builds pass. Runtime display and console-output
behavior was not exercised in QEMU during this review.

- Finding 79 (fixed): the discovery registry held eight names, but boot now
  registers nine public services (`folder`, `file`, `vga-text`, `vterm`, `vfs`,
  `oofs`, `erofs`, `ram-block`, and `virtio-blk`). The last registration would
  fail and terminate its service. The bounded registry now holds 16 names, and
  the protocol document records the limit.
- Finding 80 (fixed): VTerm registered the truncated name `vter`, while libc
  looked up `vterm`. The client could never resolve the service. Registration
  now uses all five bytes and matches the protocol documentation.
- Finding 81 (fixed): VTerm retained text and cursor changes after a failed
  VGA render. libc kept failed stdout bytes buffered, so a later flush could
  apply those bytes twice. VTerm now snapshots the logical screen and cursor,
  restores them on display failure, and marks the complete screen dirty for
  the next render.
- Finding 82 (fixed): libc performed only one `vterm` lookup, so an early
  first write could fail if the already-launched VTerm had not yet run its
  discovery registration step. The client now retries `NotFound` across a
  bounded 16 yields and still returns if the service remains absent.

## Buffered stdio input review (2026-12-28)

- Reviewed new `fgetc`, `getc`, `getchar`, and `fgets` paths against stream
  readability, EOF/error propagation, buffer termination, and size boundaries.
- No additional correctness finding was confirmed. `stdin` remains unavailable
  until a keyboard service exists; regular file streams use the existing
  descriptor-backed buffer.
- `ungetc` now provides one byte of pushback; it clears EOF, is consumed before
  buffered input, and is discarded by input synchronization and seek.
- File-position review confirms `ftell` accounts for unread buffered data and
  pushback; `fgetpos`/`fsetpos` reuse that logical position path.
- Finding 83 (fixed): libc host tests added `userspace/include` as a normal
  include directory, causing the project `stdio.h` to shadow the system header
  used by `<cstdio>`. Removing the path exposed that the test had been checking
  host `errno`; it now checks `__ooos_errno_location()` directly. The startup
  test uses `-idirafter` to find project startup headers without shadowing
  system headers. `make test` passes with the focused stdio stream test.

- Finding 84 (fixed): the EROFS ELF smoke test probed discovery's writable
  page at a hard-coded virtual address. The linker placed `.bss` on a different
  page, so a valid ELF load failed the boot check. The probe now derives an
  address from `LoadedElf::maximum_address`. A rebuilt `make check` passes,
  including the persistent-disk restart proof.

## ProcessCreate and disk console demo review (2026-12-29)

- Finding 85 (fixed): the optional disk-app probe retried a missing file many
  times while the storage smoke was still mounting OOFS. On the standard empty
  test disk, this kept libc smoke alive past the QEMU check window. Kernel boot
  now starts libc smoke after the storage smoke exits, so the application makes
  one VFS lookup and either launches the seeded ELF or skips the absent file.
- Reviewed syscall 21's fixed-width request decode, reserved field, image and
  vector limits, mapped input ranges, writable PID output, caller privilege,
  copied startup strings, and kernel-only ring-3 launch path. Host tests cover
  valid dispatch, an unmapped image range, and a nonzero reserved field; the
  QEMU disk demo covers real VFS image bytes through successful child exit.
- `make test`, `make check`, and `make demo-check` pass after the launch-order
  correction.

## Keyboard layout foundation review (2026-12-29)

- Added a bounded ASCII layout decoder and PS/2 Set 1 transition state machine.
  Tests cover malformed and duplicate maps, invalid Unicode scalars, Shift,
  Caps Lock, key release, extended prefixes, and the actual embedded QWERTY
  file. `make test` and the QEMU `make check` pass.
- Finding 86 (fixed): adding `/etc/input/layouts` changes the VFS-assigned IDs
  of subsequently created folders. The boot ABI smoke assumed its `maps`
  directory would always be ID 6 and failed with the new EROFS tree. It now
  checks against the ID returned by VFS, preserving variable EROFS contents.
- Live keyboard input is not present yet. IRQ1 dispatch, a bounded PS/2
  capability, the driver-to-keyboard protocol, and VFS-backed layout selection
  remain the next implementation work.

## PS/2 service path review (2026-12-29)

- Added a ring-3 PS/2 polling module and logical keyboard service. The driver
  configures controller translation, reads status/data only through its
  assigned port capability, and submits scan bytes to the trusted keyboard
  peer. The keyboard service loads its layout through VFS and provides a
  bounded event queue. QEMU verifies module launch and that neither service
  exits during the boot check; IRQ delivery and VTerm/stdin consumption remain.
- Finding 87 (fixed): starting the two keyboard processes alongside the boot
  smoke processes exhausted the fixed process table before those smokes could
  launch. Keyboard startup now follows completion of the ABI smoke, after its
  temporary processes have exited.
- Driver/service exit is reported as input unavailable. The kernel keeps
  running and discovery removes the exited service registration.

## VTerm canonical input review (2026-12-29)

- Added canonical `stdin` reads through VTerm and the logical keyboard service.
  The VTerm processes at most one key event per request and returns `NoInput`
  while the line is incomplete; libc sleeps between retries.
- Finding 88 (fixed): waiting for keyboard discovery during VTerm startup would
  keep the display service unregistered if keyboard startup failed. VTerm now
  registers independently and resolves keyboard lazily when a read arrives.
- Protocol tests cover bounded ReadLine requests, line payload replies, and
  the no-input result. `make test` and `make check` passed before the lazy
  startup correction; rerun the QEMU check after it. Interactive key injection
  is not yet covered by QEMU automation.

## IRQ1 delivery review (2026-12-29)

- Routed PIC IRQ1 through the existing private kernel event dispatcher. The
  PS/2 process owns a kernel-created receive endpoint, is subscribed before it
  runs, and reads controller bytes through its assigned port capability.
- Finding 89 (fixed): pumping deferred messages directly from a timer interrupt
  that interrupted ring-0 service code could re-enter the kernel allocator.
  Event pumping now runs only when the timer interrupted ring 3; syscall entry
  remains the other safe pump point.
- `make test`, `make check`, and the new `make keyboard-input-check` pass with
  IRQ1 enabled. The input check types an exact line into a disk-loaded
  `fgets` program. Modifier and backspace behavior remain untested in QEMU.
- Finding 90 (fixed in test timing): sending the first line immediately after
  QEMU launch could race service startup, producing `eys\n` because the initial
  `k` arrived before the disk child was waiting. The monitor test now waits for
  the boot services and disk child startup window before injection. It now
  exercises Shift+K and Backspace and verifies exact `Keys\n` delivery.

## Users and permission policy review (2026-12-29)

- Finding 91 (fixed): token-order validation used a linear scan of the
  dominance-pair list inside three nested token loops. Its worst-case work
  grew as O(N^5), with no token-count limit, so a large or malformed future
  configuration could stall boot. The core model now uses a validated
  row-major relation matrix, caps the token universe at 128, rejects malformed
  matrix bytes and overlong token lists, and performs transitivity checks with
  direct matrix lookups. Boundary tests cover malformed and oversized input.
- Reviewed permission matching, token reduction, and resource shares. Held
  token sets use the strongest applicable share, user/process limits combine
  with `min`, and tables reject missing, duplicate, unknown, or non-monotone
  entries. No other correctness bug was confirmed.
- Process identity review confirms child creation inherits the parent user ID
  from kernel state and exposes no request/startup field to spoof it. Identity
  1 remains a bootstrap superuser for every process; this is tracking only,
  not an authorization boundary.
- Verification: `make test` and `make check` pass, including parsing the
  embedded EROFS policy before ring-3 startup. Process token storage and VFS
  authorization do not yet exist, so no live permission enforcement is
  claimed.
- Finding 92 (fixed): adding `/configuration` to EROFS shifted generated
  folder IDs, while the ABI smoke test assumed `/erofs/etc` would always be
  folder 5. The smoke test now checks that the discovered folder ID is
  nonzero instead of relying on build-dependent enumeration order.

## Process token delegation review (2026-12-29)

- Added kernel-owned, bounded process token sets initialized from the validated
  boot policy. Ordinary children inherit the caller's set; explicit kernel
  delegation validates each token through the configured dominance relation.
- Reviewed policy lifetime, process teardown/reuse, and user-controlled input
  boundaries. The process table retains the order whose matrix stays in the
  pinned boot `ValueDocument`; process slots are cleared on destroy; the
  ProcessCreate wire request still cannot carry credentials. No confirmed
  correctness issue was found in this increment.
- Tests cover valid delegation, dominance normalization, incomparable and
  stronger-token denial, unknown/empty/oversized sets, invalid policy, and
  exited parents. `make test`, focused scheduler tests, `make check`, and
  `git diff --check` pass. User token sets and object/VFS authorization remain
  unimplemented.

## Dual-subject permission evaluation review (2026-12-29)

- Added `HasEffectivePermission`, which independently checks the attached
  user's and process's token sets against a grant. Empty/invalid user or
  process sets fail closed through the existing validator.
- Tests prove access succeeds only when both subjects satisfy the grant, and
  independently deny when either side lacks the required incomparable token.
  `make test`, focused permission tests, `make check`, and `git diff --check`
  pass. No correctness bug was found; trusted user-token storage and call-site
  integration remain future work.

## Object permission policy review (2026-12-29)

- Added per-object READ, WRITE, and EXECUTE token grants to the core record
  shape. Empty lists deny access; unknown and oversized grant lists fail
  validation. Access checks require both trusted user and process sets.
- Reviewed invalid operation values, missing grants, incomparable tokens,
  empty credentials, and policy bounds. Legacy field visibility helpers remain
  separate and no object/VFS call site consumes these new grants yet. No
  correctness bug was found. `make test`, focused object-policy tests,
  `make check`, and `git diff --check` pass.

## Launch-time user credential snapshot review (2026-12-29)

- Finding 93 (fixed): adding the user's maximum-sized token set directly to
  `ProcessInfo` made every by-value process snapshot copy another 512 bytes.
  Under the QEMU TCG boot check this delayed ring-3 virtio initialization past
  the check deadline. A controlled comparison passed with the old layout and
  failed with the enlarged `ProcessInfo`.
- The user-token snapshot now lives in the private process-table slot and is
  inherited when a child is created. `ProcessInfo` retains its prior copy
  size. `ProcessTable::CanAccessObject` evaluates both the slot's user tokens
  and the process token set without exposing credentials to a process.
- Host tests and the QEMU boot check pass with the revised storage. Access
  tests verify both-subject success and denial when the process set does not
  satisfy the grant. No other issue was confirmed in this review.

## Private VFS credential delivery review (2026-12-29)

- Finding 94 (fixed): assigning a maximum-size credential snapshot in the
  freestanding event codec caused the compiler to emit `memcpy`, which the
  small discovery module does not link. Snapshot decode and VFS table updates
  now use explicit bounded field and token loops.
- VFS stores only kernel-sent snapshots, rejects unknown senders on legacy and
  v4 filesystem request paths, rejects conflicting snapshots, and clears the
  snapshot on process exit. The kernel seeds the VFS subscription with live
  users and publishes a snapshot after each later launch.
- Codec tests cover round trips at the 128-token limit and malformed bounds;
  VFS table tests cover idempotence, conflicts, removal, and capacity. `make
  test`, `make check`, and `git diff --check` pass.

## Public permission configuration loading review (2026-12-29)

- Finding 95 (fixed): VFS needs the EROFS mount to read its shared permission
  policy, while the boot smoke client creates the mount-point namespace entries
  before issuing that mount. A blanket pre-policy request gate prevented this
  bootstrap. VFS now permits only credentialed namespace setup operations
  before policy load; file reads and v4 object requests remain denied until
  `/configuration/permissions.oov` is read and decoded.
- Policy loading uses bounded filesystem reads and a retained allocator-backed
  document. `make test` and the QEMU check validate the codec and boot path.

## Public account database review (2026-12-30)

- Finding 96 (fixed during review): a first validator draft held the maximum
  1024 account views, each with a 128-token array, on the stack. Validation
  now keeps one bounded account view at a time and scans earlier records for
  parent and duplicate-name checks. The decoded file is capped at 64 KiB.
- IDs use eight-byte little-endian values rather than signed core integers, so
  high-bit u64 user IDs remain valid. Focused tests cover them, delegation,
  root shape, stale next-ID, and rejecting a string-typed password field.
  Full host tests and the QEMU check pass.

## Writable configuration mount review (2026-12-30)

- Finding 97 (fixed): the `/configuration` mount failure had two independent
  length bugs. VFS passed `permissions.oov` as 14 bytes instead of its actual
  15 bytes, so the lookup targeted a truncated name. After correcting that,
  VFS still failed while reading the seeded file because the read-range codec
  writes a 32-bit length into a caller buffer sized to 2 bytes. VFS now uses a
  named wire-width constant for this payload, and a protocol test checks exact
  width plus undersized-buffer rejection. Both OOFS volumes pass the QEMU
  mount, seed/read, and restart checks; the configuration volume retains both
  seeded account files and a VFS-created proof file, and the storage volume
  retains its VFS-created proof file.

## OOFS extent-tree split review (2026-12-30)

- Finding 98 (fixed in test fixture): internal-root split tests stored synthetic
  pages 30 onward in an auxiliary map, while the block callback reads blocks
  below 32 from the fixed image array. The tree walk therefore saw zeroed
  pages. Moved the fixture subtree past the fixed image boundary and added
  reopen/read checks for parent insertion and full-root propagation.
- Review of mutation planning: split pages, modified ancestors, bitmap images,
  object metadata, and catalog root are all admitted to one redo plan. Failure
  to fit remains a pre-commit `TransactionTooLarge` result. No additional
  product defect was found in the new extent split paths.

## OOFS bitmap-index growth review (2026-12-30)

- Finding 99 (covered): group creation reserves the group's own bitmap block
  and any bitmap-index split pages before the allocator selects payload blocks.
  They are marked in the same new group bitmap and included with the index,
  catalog, and file metadata in one journal plan. A second new group in the
  same mutation returns `TransactionTooLarge` before payload writes or commit.
- The sparse file-backed default-format integration test exercises group
  creation, remount, and the checker. Sparse in-memory fixtures exercise a full
  bitmap leaf split and a full internal-root split. No additional product bug
  was found in the reviewed paths.
- Finding 100 (fixed): the first freestanding QEMU pass faulted during
  `ReplaceFileData` because the bitmap staging images raised its stack frame
  beyond the ring-3 stack. The large page images now use the configured
  allocator, and the short-lived sibling read uses the existing workspace
  block. QEMU persistence checks pass with the smaller frame.

## Core allocator sanitizer review (2026-12-30)

- Finding 101 (fixed): odd-sized small allocations could leave the next
  `PortionHeader` at an unaligned address. Splitting or freeing that portion
  then performed misaligned metadata loads and stores, reported by UBSan.
  Small ledger portions now round their internal size to `max_align_t`, keeping
  both headers and returned allocations aligned.
- Added a regression test that allocates, frees, and reuses odd-sized portions.
  The complete host suite passes with AddressSanitizer and UndefinedBehavior-
  Sanitizer enabled. LeakSanitizer is disabled because it cannot operate under
  the test environment's ptrace setup.

## Console disk and libc removal review (2026-12-30)

- Finding 102 (fixed): `console-demo.img` held one 128-block volume, while the
  ABI smoke expects separate 128-block storage and configuration volumes.
  The smoke rejected the device geometry in `abi_smoke::Fail`, before libc or
  the disk child started. Format two disjoint ranges in a 1 MiB disk and seed
  the console ELF into the first range. `demo-check` now reaches both libc
  startup and successful child exit.
- Added libc `remove`, `unlink`, and `rmdir` over VFS v4 Remove. The QEMU demo
  creates an empty file, checks `rmdir` returns `ENOTDIR`, removes it with
  `unlink`, confirms `ENOENT`, then exercises `remove` on another file. The
  full host suite and `make -C kernel demo-check` pass. VFS path removal still
  has a lookup/remove race; a future atomic expected-kind field would be a
  protocol decision and is not introduced here.

## VFS permission mapping review (2026-12-30)

- Finding 103 (covered): trusted credential snapshots were checked for
  presence, but the VFS did not call the shared effective-permission evaluator.
  Added one operation-to-right map and checks against attached-user and process
  token sets. Close and close-list remain available to their token owners for
  cleanup. Missing per-object grants use the configured weakest token as
  selected; object-specific disk policy is still not implemented.
- Unit coverage pins the required rights for every v4 operation and checks
  unknown operation values fail closed. Full kernel check passes with the live
  VFS and persistent two-volume boot.
- Finding 104 (fixed): the shared-rights helper ignored unknown bits in its
  required-permission mask. Current mappings only generate known bits, but a
  future caller could otherwise pass an invalid mask that evaluated as no
  required rights. Added a constexpr known-bit validator and tests for empty,
  complete, and malformed masks. The full host suite passes.
- Finding 105 (fixed): VFS used `HeapExpand` for every permission/account file
  buffer and its serialization allocator never released allocations. Failed
  or retried configuration loads could monotonically consume process heap.
  VFS now owns a core allocator arena, frees temporary serialized buffers on
  success and failure, and retains only decoded documents needed by the live
  policy. Module build and the QEMU persistent-configuration check pass.

## EROFS VFS-only request review (2026-12-31)

- Finding 106 (fixed): EROFS accepted filesystem operations from any process
  that knew its public endpoint, allowing clients to mount/read around VFS
  policy. Kernel launch now supplies the trusted VFS process ID through the
  existing trusted-peer startup extension. EROFS returns `kPermissionDenied`
  to other senders. The ABI smoke verifies direct denial and then verifies the
  VFS mount/read path. Full QEMU check passes.

## Virtio-blk VFS path review (2026-12-31)

- Finding 107 (fixed): virtio-blk served raw geometry/read/write/flush requests
  to any client that discovered its public endpoint, bypassing filesystem and
  VFS policy. The kernel now starts it with the OOFS process as trusted peer;
  other callers receive `kPermissionDenied`. ABI smoke checks direct denial,
  and the persistent VFS/OOFS test exercises actual device I/O. Full host and
  QEMU checks pass. Added `kPermissionDenied` to the block status set; the
  first host run caught a stale decoder maximum, fixed and covered by a reply
  round-trip test.

## Per-object permission metadata review (2026-12-31)

- Finding 108 (partially fixed): VFS now reads and strictly decodes the
  concrete OOFS v2 object's `oo.permissions` field for VFS operations, checks
  both user and process snapshots, and walks directory ancestors for EXECUTE.
  Missing fields retain the configured weakest-token grant; malformed fields
  deny access. OOFS v2 creation persists the trusted creator as immutable
  `oo.owner`, and revision-checked SetPermissions is limited to that owner or
  a strongest-token superuser. Host coverage checks owner persistence and
  managed-field protection. Non-owner denial, superuser override, and
  end-to-end denial/state-preservation coverage remain open. EROFS and v1
  still use the default grant because their protocols do not expose object
  metadata.
- Finding 110 (fixed): the first per-object grant lookup prototype stalled
  QEMU during Lookup/Open. VFS now assigns an internal downstream request ID
  from its reserved high range; `FilesystemV2Call` verifies the trusted driver
  sender and exact echoed ID on the shared reply endpoint. It decodes and
  releases the policy Value through the configuration allocator, using the
  weakest-token default only for a missing field and denying malformed data.
  Directory checks walk the bounded VFS parent chain. Host tests and the full
  two-boot QEMU storage check pass with the extra Get calls active. Targeted
  explicit-grant allow/deny tests remain open under Finding 108.

## OOFS v2 variable metadata review (2026-12-31)

- Finding 109 (fixed): OOFS v2 removes file extents and an external metadata
  stream together with the object, directory entry, and bitmap in one journal
  transaction, including streams spanning multiple extent leaves.
- The v2 host suite covers inline/external/inline metadata transitions,
  restart, stale revisions, and bounded reads. The image checker recognizes
  high-bit stream extents, verifies size coverage, and validates inline or
  extent-backed serialized metadata as a Value map. The integration suite
  writes an external map, remounts the volume, removes it, and runs the
  checker on the resulting image.

## OOFS cross-leaf removal review (2027-01-01)

- Finding 111 (fixed): removal gathers all affected file-data and metadata
  leaves, updates changed subtree minima and predecessor sibling links, unlinks
  empty leaves, frees their bitmap allocations, permits sparse nonempty leaves,
  and collapses unary roots. All changes share one journal plan; plans above
  the 14-image limit are rejected before commit.
- Regression coverage removes an object across a depth-two tree and verifies
  root collapse, remount lookup absence, freed allocation bits, and a second
  case where nonempty leaves survive with a changed separator. A 15-leaf case
  verifies `TransactionTooLarge` without flush or persistent mutation. The
  focused OOFS test, full host suite, module build, and QEMU kernel check all
  pass; the QEMU check also verifies external metadata restart persistence.

## VFS Move persistence check (2027-01-01)

- Finding 112 (fixed): the existing VFS-to-OOFS same-volume Move route had
  host storage coverage but no live VFS restart assertion. Added a two-boot
  smoke scenario that creates a directory, moves it through VFS, checks the
  source is absent and destination is present, then validates the image after
  each boot. The added operations outlasted the old 15-second QEMU check
  timeout; the smoke completed under a 30-second bound, so both check boots
  now use that bound. Full host and QEMU checks pass.

## OOFS object and directory index growth review (2027-01-01)

- Finding 113 (fixed): `CreateObject` previously returned no-space when either
  the object or directory index leaf filled. New right pages, parent splits,
  and root growth are now staged together with the bitmap allocation and
  catalog roots. A 100-object restart test splits both leaves; synthetic full
  internal parents force object and directory root growth. Five journal flush
  failures prove the combined split recovers to the complete old or new state,
  including the corresponding bitmap bits.
- Code review found the bitmap staging array should be allocated only when a
  split needs it and should scale with indexed group count. The allocator now
  initializes it lazily and reuses clean full-group slots. QEMU exposed a
  second ring-3 stack overflow from 4 KiB local page images in `CreateObject`;
  those images now use the configured allocator. Focused OOFS tests, the full
  host suite, module build, and both QEMU checks pass.

## Keyboard Set 1 modifier review (2027-01-01)

- Finding 114 (fixed): Caps Lock toggled on every Set 1 make byte. A held key
  emits typematic make bytes, so one physical press could flip the lock state
  repeatedly. The decoder now tracks the make/release edge and toggles once
  per press. The keyboard layout unit test covers repeated make, release, and
  the next physical press. Full host and QEMU checks pass.

## OOFS permission administration review (2027-01-01)

- Finding 115 (fixed): the filesystem-v2 decoder rejected operation 21
  (`SetPermissions`) because its upper bound stopped at operation 20
  (`Sync`). OOFS dropped the request and VFS waited indefinitely, so the
  disk-backed libc permission smoke timed out. The decoder now uses the shared
  valid-operation check. An encode/decode regression test and
  `make -C kernel demo-check` pass; the disk ELF child completes successfully.

## OOFS mount isolation and build dependency review (2027-01-01)

- Finding 116 (fixed): VFS accepted overlapping writable v2 ranges when they
  named one device through the same or aliased block-service endpoints. The
  mount table now compares ranges using kernel-issued device identity, rejects
  overlap, and still permits adjacency and distinct devices. Host regression
  coverage checks all four cases; full host tests, module build, and two-boot
  QEMU kernel check pass.
- Finding 117 (fixed): changing the shared mount-table layout could leave
  `service_manager.o` stale because Make did not list the indirectly embedded
  `MountTable` header as a dependency. The kernel and host test make rules now
  list that header directly for `service_manager.o`; the kernel rule also
  tracks it for `kernel.o`. A cleanly rebuilt kernel check and host suite pass.
- Finding 118 (fixed): OOFS staged mutations initially committed plans to an
  in-memory overlay, but the read-only volume adapter still read directly from
  the device. A second staged operation therefore could not observe the first
  operation's object or directory changes. The reader now applies staged
  metadata blocks over device reads; independent mounts still see the old disk
  state. Regression tests cover two staged mutations, abort, restart, and all
  journal flush boundaries. Full host tests, module build, and kernel check
  pass.

## VFS transaction token review (2027-01-01)

- Finding 119 (fixed): the first VFS transaction mutation path forwarded the
  private driver transaction ID for Set/WriteRange/Resize, but its internal
  permission-field Get still used transaction ID zero. OOFS correctly fences
  that request while a transaction is active, which would make every staged
  mutation fail its permission check. VFS now tags only that internal policy
  read with the validated driver token; OOFS allows Get only for the active
  matching token. Ordinary reads remain fenced. Module compilation and the
  existing protocol/storage suites pass; a direct VFS transaction smoke is
  still needed.

- Finding 120 (fixed): `HandleObjectLookup` did not copy the validated driver
  transaction ID into its filesystem-v2 Lookup request. The OOFS service
  rejected lookups during an active transaction, so libc could not create or
  open a file in the transaction. VFS now forwards the private ID and keeps a
  bounded transaction-local index of newly created files for lookup/open until
  finish. The disk ELF smoke commits a new file, reads it after commit, then
  overwrites and aborts a second transaction while preserving the committed
  bytes.
- Finding 121 (fixed): libc applied the transaction token while resolving the
  global mount-point prefix of an absolute path. A token bound to `/storage`
  was therefore rejected when VFS looked up `/storage` from the global root.
  VFS now accepts a verified token for namespace-only lookup outside its
  filesystem binding, then requires the matching mount for driver operations.
  The QEMU disk ELF transaction smoke covers this path.
- Finding 122 (fixed): OOFS incremented an object's revision on every staged
  mutation, so two writes or a write followed by Move could publish a revision
  greater than `base + 1` for one atomic save. OOFS now tracks each object's
  base revision in an allocator-backed transaction table and returns the same
  staged revision for later changes; objects created in the transaction remain
  at revision 1. Host tests cover repeated writes, create-then-write, Move,
  commit, and restart. The VFS accepts a stable revision for later staged
  mutations while still requiring nontransactional revisions to advance.
- Finding 123 (fixed): OOFS save receipts were only kept in the mounted
  volume's RAM table, so QuerySave could not reconcile a completed transaction
  after restart. OOFS v2 now stores up to 128 SaveID/fingerprint/outcome
  records in a two-leaf B+ tree and includes catalog and receipt-page updates
  in the same redo-journal group as Commit or Abort. Host tests cover retained
  and evicted IDs, remount lookup, and failures at every journal flush
  boundary.
