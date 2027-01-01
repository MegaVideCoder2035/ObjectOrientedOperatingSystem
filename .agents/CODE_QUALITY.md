# OOOS Code Quality Notes

This file tracks concrete readability and maintenance work. It complements
`GUIDELINES.md`; it does not define new architecture or development policy.

## Current review

- The ring-3 VFS currently uses a fixed 16-folder namespace table and eagerly
  enumerates mounted directories. Keep this labeled as prototype behavior
  while OOFS work adds a dynamic index, lazy native enumeration, mount epochs,
  and bounded cache policy. OOFS records remain passive data; never add
  per-folder processes, endpoints, or permanent handles.
- The object protocol v4 envelope and mockable dispatcher preserve folder v3
  and VFS-file v1 codecs. Directory operations and sender-bound file tokens,
  Describe, ReadRange, WriteRange, Resize, CreateFile, and Close are
  implemented. VFS reuses one reply
  endpoint and a bounded cache of driver handles because a range can require
  hundreds of v1 reads. Keep operation codecs and storage interfaces separate
  as the remaining payloads are added. Mutation tokens carry expected record
  revisions; ambiguous downstream results fence the mount. Every driver reply must also match the
  trusted owner captured when VFS opens the send handle.
- Filesystem v2 has a separate bounded envelope from the client-facing object
  protocol. Keep payload parsing operation-specific and preserve the mount,
  revision, and transaction IDs in explicit little-endian fields; do not cast
  message bytes to C++ structs.
- V2 field payload helpers validate the outer core-value TLV shape, while
  drivers remain responsible for full deserialization, node/depth limits, and
  managed-field policy. Keep this split explicit so framing is not mistaken
  for semantic validation.
- Filesystem v2 component payloads share the 1–31 byte stored-name policy;
  range helpers enforce the 12 KiB transfer limit before driver dispatch.
- Keep caller buffers sized from the encoded wire field width. The v2
  ReadRange length is a u32; its named width constant drives the codec and VFS
  buffer, and a protocol test checks successful round-trip and short-buffer
  rejection. Derive stored filename lengths from the string definitions so
  lookup and persistence cannot silently target truncated names.
- The QEMU storage smoke uses one `VerifyPersistentFile` helper on both the
  regular storage mount and `/configuration`. Keep create/write/read/close
  checks identical across mount routes so a second-volume regression cannot
  pass on lookup alone.
- Filesystem v2 mount decoding and VFS's shared `MountTable` reject zero-length
  and overflowing block ranges. The table carries kernel-issued device identity
  and rejects overlapping v2 ranges, including aliases of one device service;
  adjacent ranges remain valid. Device capability and partition-bound checks
  still belong to the driver and block-service boundary. Never infer device
  identity from an untrusted endpoint number.
- `OofsVolume` owns journaled storage mutations and refreshes the read view only
  after durable completion. It streams copy-on-write data through a 4 KiB
  workspace. Extent descriptors and per-mutation bitmap images are allocated
  through the caller's allocator and freed after the operation; the bitmap
  image count is bounded by the journal's 14-image budget. Object, directory,
  extent, and bitmap indexes propagate splits through full parents. New index
  pages and bitmap changes share one journal plan. `format` starts with
  group 0; a mutation creates at most one missing group per journal plan. The
  OOFS service owns the allocator arena and shares its mutation workspace
  across mounted volumes. A volume without
  allocator callbacks rejects mutations. Preserve request serialization or
  add per-request workspaces before introducing concurrent dispatch. Do not
  duplicate disk parsing or allocation policy in the IPC service adapter.
- `ValidateFilesystemV2Request` rejects opcode/header/payload mismatches before
  dispatch. CreateFile and CreateDirectory allow a zero parent revision while
  write/resize still require a nonzero object revision; preserve that boundary
  and distinguish object expectations from absent-name expectations.
- OOFS journal and read-view mount scratch buffers live in the caller-provided
  heap workspace. Keep multi-block scratch out of ring-3 service stacks, and
  keep the workspace lifetime at least as long as the mounted volume.
- `OofsMetadataPlan` counts distinct metadata home blocks and borrows 4 KiB
  images until reset. Journal writers must not release or mutate staged images
  between admission and durable installation.
- OOFS Move stages the object record and directory index changes in one journal
  plan. If source and destination keys share a leaf, the committed replacement
  must be the image after both removal and insertion. Keep the same-leaf case
  explicit in staging so it cannot regress to a valid-looking but unlinked
  object. Directory ancestry checks must treat parent ID 0 as the root sentinel
  and be bounded by the format's maximum tree depth.
- The VFS Move adapter keeps namespace names at the client boundary and
  resolves object IDs/revisions only inside the trusted filesystem route. It
  stages FolderTree changes before sending the durable request, rejects mount
  crossings and mounted descendants, and publishes the staged tree only after
  a confirmed successful reply. Keep uncertain replies fail-closed by fencing
  the affected mount.
- OOFS Remove keeps object/extent/bitmap and directory-entry changes in one
  journal plan, including streams spread across multiple leaves. Preserve that
  atomic boundary; do not implement deletion as Resize-to-zero followed by a
  separate delete commit. Empty leaves are unlinked, separators are updated,
  sparse nonempty pages are retained without rebalancing, and unary roots are
  collapsed. Reject an over-budget plan before commit. Populated directories
  return a distinct status.
- Preserve the paired fault tests around Remove's durable marker: pre-marker
  failure leaves file data reachable, while an uncertain post-marker failure
  requires remount recovery and exposes the completed deletion. The host image
  checker should run after both outcomes.

- `kernel/elf_loader.cpp` now separates segment validation from image parsing.
  It reports malformed input, unsupported permissions, address-range errors,
  and target failures distinctly.
- The initial userspace allocation layer keeps pool metadata and
  `core::Allocator` state in the caller's heap. Preserve 16-byte allocation
  alignment, guard size arithmetic, and leave room for allocator bitsets when
  sizing MiB-class pools. `calloc` multiplication must be checked, and failed
  `realloc` growth must leave the old block live. Kernel heap growth must
  remain page-rounded, process-scoped, and roll back partial mappings on
  failure.
- The initial libc descriptor layer keeps sender-bound VFS tokens, file
  offsets, and expected revisions in a dynamically grown userspace table.
  Protocol replies use allocator-backed storage; requests remain bounded by
  the VFS frame limits.
  Keep the single-threaded assumption explicit until process threads exist,
  and preserve fail-closed behavior when a VFS route or token becomes stale.
- Descriptor metadata uses fixed-width VFS identities and mount-instance IDs.
  Keep those identifiers opaque and stable for their documented lifetime so
  POSIX and future Windows metadata adapters can map them without exposing
  filesystem-local object IDs or relying on native host structure layouts.
- VFS list-entry names borrow the reply page until that page is reused. Copy
  names into the caller's `dirent` before requesting the next page, and close
  unfinished sender-bound cursors when an iterator is closed or rewound.
  Size the page buffer from the protocol's maximum entry and name bounds, and
  validate every entry before exposing it to the application.
- The first formatter is a bounded, allocation-free `snprintf` subset. Keep
  output-count overflow and terminator behavior explicit, avoid unbounded
  padding loops, and reject unsupported conversions instead of emitting
  misleading output.
- File-only stdio uses a separately allocated buffer per stream and never
  creates implicit console streams. Preserve descriptor direction changes by
  rewinding unread input before writes, retain unwritten output after a short
  transfer, and keep EOF distinct from the stream error flag.
- Userspace now compiles the shared `core/runtime.cpp` and exposes its memory
  and string functions through `userspace/include/string.h`. Keep one
  implementation so kernel and userspace behavior do not drift.
- Native syscall register setup is centralized in
  `userspace/include/ooos/user_syscall.h`; syscall adapters should not clone
  the inline assembly or silently swap the R10/R8 argument positions.
- The userspace `qsort` uses in-place heapsort and performs no allocation.
  Keep element-offset multiplication checked before comparator calls and avoid
  recursion so large arrays do not consume the small process stack.
- Loader and protocol inputs remain explicitly bounded. Kernel code stays
  freestanding and does not rely on exceptions, RTTI, or hidden allocation.
- The generic value codec allocates serialized buffers and decoded documents
  through explicit runtime callbacks. Callers release both with the same
  allocator; a `ValueDocument` must not be copied as an ownership object.
  String, byte, and map-key pointers remain valid until release. The wire
  format uses u32 payload and key lengths; recursive decode has a hard depth
  cap and a caller-selectable node budget.
- ELF writable-executable segments are rejected, but page tables do not yet
  enforce NX. EFER.NXE and per-page execute permissions are a long-term goal;
  this limitation is documented in `docs/protocols/module_abi.md`.
- `kernel/kernel.cpp` is still large and mixes boot wiring, hardware adapters,
  process switching, and smoke programs. Splitting it should follow subsystem
  boundaries and preserve the existing testable interfaces.
- `kernel/Makefile` and `tests/Makefile` repeat source dependency rules. Keep
  them explicit while their target sets differ; consider shared build
  fragments only if duplication starts causing stale or inconsistent builds.
- Older core/process increments in `.agents/PLAN.md` have been summarized;
  recent EROFS/module increments retain their completion evidence and limits.
- `ModuleMemoryTarget` now isolates page operations behind callbacks and has
  host coverage. It is used by the smoke launcher; keep general process
  lifecycle and EROFS byte access as separate testable boundaries.
- The ABI smoke module and VFS now run at ring 3 and exit through syscall 7.
  Folder namespace and mount table code live under `module/`; kernel file
  handling remains transitional while the filesystem message boundary is
  developed.
- Generic serialization, wire helpers, object policy, and EROFS image parsing
  now live in `core/` and build without kernel dependencies. The boot-image
  endpoint protocol is bounded and host-tested; its kernel adapter remains in
  the large `kernel/kernel.cpp` boot integration file until the service path is
  split into a module and a small kernel capability adapter.

## Completed quality increments

- 2026-12-27: added a file-backed integration check from formatter through
  `OofsVolume` mutation, a fresh verifier process, full-volume no-space
  handling, flush failures around the journal commit marker, fresh-process
  recovery, and `oofs check`. This exercises the empty-to-nonempty extent-root
  transition and failed copy-on-write preservation that synthetic fixtures did
  not cover. File-backed flushes do not substitute for hardware power-loss
  testing.
- 2026-12-27: replaced whole-file staging with one-block streaming for OOFS
  copy-on-write. A formatted-image test grows a file to 64 KiB, writes across a
  block boundary, restarts the verifier process, and checks the image. At that
  point the implementation supported one contiguous extent; later entries
  below record its extension to multiple extents.
- 2026-12-27: added a formatted 256 MiB image case whose contiguous allocation
  is two blocks larger than the free run in bitmap group 0. OOFS allocates in
  group 1, survives a process restart, and passes the full image checker. This
  independently covers cross-group search. Bitmap groups still must be
  present in the formatted index.
- 2026-12-27: extended file replacement to two logical extents. A formatted
  image test writes across the 128 MiB extent boundary, verifies it after a
  process restart, then shrinks the file and verifies the replacement after a
  second restart. The extent tree remains one leaf and the two-extent limit is
  explicit until tree splitting and general extent counts are implemented.
- 2026-12-27: moved OOFS mutation scratch out of static storage and out of each
  volume object. The service now obtains one process-heap extent at startup and
  passes that shared workspace to mounted volumes; host tests cover supplied
  and missing workspace behavior. It remains live for the service lifetime
  because heap contraction is not available.

- 2026-12-24: clarified ELF segment validation and error statuses; rejected
  zero alignment, which the documented module ABI does not permit.
- 2026-12-24: added a transactional page target with BSS clearing, bounded
  mapped memory, and rollback tests.
- 2026-12-24: moved the ABI smoke launcher onto the existing ring-3 process
  startup path and documented transitional ring-0 bootstrap services clearly.
- 2026-12-24: discovery registration validates the sender against endpoint
  ownership before writing registry state; protocol tests cover owner and
  endpoint visibility checks.
- 2026-12-24: process exit now removes every registry entry owned by that
  process and marks corresponding mounts unavailable before endpoint teardown.
- 2026-12-24: the EROFS module smoke now handles one bounded request through
  the normal ring-3 receive/send syscalls, and the user smoke checks the exact
  echoed response before the service exits.
- 2026-12-24: extracted the module echo wire codec into a shared freestanding
  header and added host tests for request/reply round trips and bounds.
- 2026-12-24: added a fixed-capacity discovery registry helper under the
  module public headers, with host coverage for ownership and exit cleanup.

- 2026-12-25: moved shared serialization and object policy, then EROFS parsing,
  into `core/`; added a bounded private boot-image endpoint and ring-3 smoke
  coverage. The review found one protocol encoder/decoder status mismatch; Finding 22
  records the issue and its fix. The encoder now rejects unsupported status
  values and the host test verifies it.
- 2026-12-25: moved VFS folder and mount state into the ring-3 VFS module and
  extended the folder protocol with bounded mount parameters. The sender ID
  output is 64-bit and must use a full-width destination in ring-3 services;
  Finding 23 records the fix for a stack overwrite found during this migration.
- 2026-12-25: updated the hand-encoded QEMU folder lookup fixture for the v3
  header. Its declared send length now matches the 30-byte request; Finding 24
  records the truncated request that had stalled the integration smoke.
- 2026-12-25: made the 20-byte folder request header size a shared protocol
  constant and derived the QEMU lookup fixture's array and send lengths from
  that constant and its path length. This removes the duplicated literal that
  caused Finding 24.
- 2026-12-25: separated fatal receive-syscall failures from malformed client
  requests in the VFS loop. Invalid input is dropped without terminating the
  service; the QEMU smoke checks that the next valid request is still handled.
- 2026-12-25: added a bounded filesystem service wire codec with explicit
  little-endian fields, per-operation validation, and host tests for mount
  parameters, enumeration, file chunks, completion, and malformed requests.
  The codec remains independent from VFS integration so that the filesystem
  boundary can be reviewed and tested before service migration.
- 2026-12-25: built a ring-3 EROFS service around the core parser and private
  boot-image capability. Its 8 MiB staging bound leaves room under the current
  16 MiB module mapping limit. The direct QEMU client checks discovery,
  mount, directory enumeration, lookup, and content read; VFS routing remains
  separate work. The service keeps fixed storage and bounded messages, with no
  heap dependency.
- 2026-12-25: VFS filesystem calls use the shared bounded codec and verify
  request IDs and enumeration cursor progress. Directory enumeration is
  applied to a fixed-size copy of the global folder tree and committed only
  after the complete recursive mount succeeds, keeping protocol failures from
  exposing partially populated namespace state.
- 2026-12-25: added `FolderTree::RelativePath` so VFS constructs mount-relative
  paths from its own global IDs instead of asking clients to know filesystem
  layout. The path-based read handler validates reply ownership and keeps
  filesystem-local file IDs inside the VFS-to-filesystem exchange.
- 2026-12-25: defined the block protocol with explicit 64-bit logical block
  offsets, bounded transfers, per-operation field checks, and reserved-field
  validation. Host tests cover geometry/read/write messages and invalid
  operation/length combinations before a device service is added.
- 2026-12-25: VFS now checks the filesystem reply length against the client
  request's maximum chunk before copying data. The QEMU smoke covers an exact
  three-byte read from a nonzero offset in addition to a full small-file read.
- 2026-12-25: added a ring-3 RAM block service with fixed BSS request, reply,
  and storage buffers so block operations do not consume the one-page user
  stack. The service checks geometry and transfer bounds before touching data;
  the QEMU smoke verifies a full sector write/readback.
- 2026-12-25: added bounded ACPI DMAR parsing with whole-table checksum and
  per-structure length checks. Unknown structures are skipped by validated
  length, while malformed remapping units and unsupported address widths are
  rejected before any IOMMU register access.
- 2026-12-25: ACPI discovery follows firmware-provided RSDP/RSDT/XSDT addresses
  through a bounded physical-read callback. Checksums are streamed in small
  chunks, and table data is staged only into caller-provided fixed storage.
- 2026-12-25: kept ordinary RAM mapping limited to allocator-managed physical
  memory and added a separate device-page mapper for authorized MMIO. Mapping
  counts now compare the full-width page number before indexing RAM metadata,
  so high BAR addresses cannot wrap into allocator bookkeeping.
- 2026-12-25: VT-d capability decoding is pure and host-tested. Boot maps only
  DMAR-listed register pages through the device mapping entry point, checks
  version and supported address width before installing root tables.
- 2026-12-25: VT-d startup allocates zeroed root tables and waits for RTPS and
  TES status after the corresponding commands. Empty root tables intentionally
  deny all device DMA until a device context is installed.
- 2026-12-25: PCI scanning is split into a callback-driven bounded scanner and
  a boot-only config-mechanism-1 adapter. The QEMU image attaches the modern
  IOMMU-aware virtio-blk device, and the boot check confirms its exact BDF
  without granting it a translation context.
- 2026-12-25: VT-d table encoding and 39-bit page mapping are pure helpers
  with fixed-width inputs and allocator callbacks. They reject misalignment,
  unsupported permissions, duplicate leaves, and out-of-range IOVAs before
  modifying an existing mapping.
- 2026-12-25: DMAR device scopes are parsed with per-table capacity and
  structure-bound checks. QEMU context setup matches the exact direct endpoint
  BDF instead of treating a non-include-all remapping unit as global. The IOTLB
  register offset is accepted from its architectural unit encoding rather than
  assuming QEMU places it at or above 0x100.
- 2026-12-25: process handle entries distinguish endpoints from opaque
  kernel-assigned device capabilities. Endpoint resolution rejects a device
  handle, while launch startup preserves the existing ordered handle list and
  tests the handoff without exposing the kernel capability identifier.
- 2026-12-25: process startup validates the full initial-handle block extent
  against 64-bit overflow before the first user-memory write. The regression
  test checks that an overflowing address is rejected with no partial writes.
- 2026-12-25: device DMA syscalls resolve a typed, process-local device handle
  before invoking kernel callbacks. Allocation validates page alignment and
  the IOVA output pointer; tests verify endpoint handles, malformed addresses,
  and callback arguments are handled without granting endpoint access.
- 2026-12-25: VT-d second-level page teardown clears only an existing aligned
  4 KiB leaf and reports absent mappings. It does not free page-table or data
  pages, leaving reclamation to the owner after IOTLB invalidation.
- 2026-12-25: QEMU ring-3 smoke allocates a kernel-owned page, writes it through
  the process mapping, and frees it through the scoped device handle. Allocation
  records bind process, capability, user VA, IOVA, and physical page; exit also
  attempts teardown. A full fence orders page-table updates before context and
  IOTLB invalidation commands on both allocation and release.
- 2026-12-25: PCI config reads reject oversized offsets before narrowing,
  unsupported widths, misalignment, and reads crossing byte 255. The callback
  addresses only the function bound to the device capability; QEMU ring-3 smoke
  confirms the virtio vendor/device IDs.
- 2026-12-25: PCI memory BAR sizing disables I/O, memory, and bus-master
  command bits, probes 32-bit/64-bit BARs, restores BAR values, then restores
  the command register with bus mastering clear. The decoder rejects invalid
  sizes/alignment and QEMU verifies restoration and reported ranges.
- 2026-12-25: virtio PCI capability parsing bounds the linked-list walk with
  alignment, cycle, length, duplicate-type, and capacity checks. Every standard
  MMIO region must fit inside a successfully probed memory BAR before it is
  retained for a device capability.
- 2026-12-25: MMIO register reads and writes share the validated region table,
  recheck access width/alignment and BAR bounds at dispatch, and use explicit
  uncached leaf flags for device pages. Translation reporting preserves leaf
  PWT/PCD bits without treating cache controls as access permissions.
- 2026-12-25: Virtqueue validation is isolated in `kernel/virtio_queue.cpp`.
  The MMIO adapter reads the common-config fields, then uses one pure helper to
  check queue bounds, ring sizes, alignment, overflow, overlap, and DMA
  ownership before publishing queue readiness.
- 2026-12-25: Bus-master control writes only the PCI command word with `outw`,
  preserving the adjacent write-one-to-clear status register. The capability
  adapter gates enable on queue readiness and prevents DMA-page release while
  the device can bus master.
- 2026-12-25: Process-exit DMA cleanup detaches user mappings before address
  space destruction when device teardown is deferred. The physical page stays
  allocator-owned until its IOMMU mapping is removed; failed CPU unmaps retain
  the whole address space.
- 2026-12-25: moved virtio queue ownership out of the general ABI smoke process
  into `module/services/virtio_blk.cpp`. The driver owns request descriptor
  submission and completion checks while the kernel validates ring authority
  and maps approved pages. The smoke covers a write/readback pair.
- 2026-12-25: normalized the `Yield` syscall return value before switching
  user processes. This keeps callers from mistaking the syscall number for an
  error result after they resume, and lets long-running ring-3 services yield
  while polling hardware completion.
- 2026-12-25: added a protocol-level flush smoke between write and readback.
  Devices without the optional virtio flush feature return `kUnsupported`; the
  client checks that result without treating it as a service failure.
- 2026-12-25: separated recoverable device completion errors from queue
  corruption. Valid failed completions advance the used cursor; timeout,
  notification failure, and malformed completion metadata quarantine further
  I/O instead of reusing potentially live descriptors.
- 2026-12-25: added the OOFS v4 envelope codec and mockable VFS dispatcher
  without changing folder v3 or VFS-file v1. Payloads are frame views instead
  of large copied structs; service buffers use static storage so the 16 KiB
  frame bound does not consume the ring-3 stack. Host protocol tests and QEMU
  boot smoke cover this boundary.
- 2026-12-26: added explicit codecs and VFS handlers for directory Lookup,
  paged List, and CreateDirectory. The dispatcher and codec status bounds now
  cover `kReadOnly` and `kTableFull`; the QEMU smoke exercises a mounted
  read-only create and list payload decoding.
- 2026-12-26: replaced the generic serializer's fixed byte, key, and container
  arrays with allocator-owned encoded buffers and decoded documents. Host
  tests cover 256 KiB values, 70 KiB keys, 256-entry lists/maps, allocator
  failure, and ownership after the input buffer is released.
- 2026-12-26: VFS file tokens are bound to the verified sender and mount
  incarnation, with Close and private kernel process-exit cleanup. VFS reuses
  its reply endpoint and at most 16 driver handles, avoiding per-range-call
  endpoint growth on large compatibility reads.
- 2026-12-26: v4 file Lookup returns VFS-scoped opaque IDs from a bounded
  mount/object mapping; filesystem-local IDs remain inside VFS. Filesystem v1
  lookup replies carry the file type and echoed name so the VFS can reject
  malformed driver replies before assigning an identity.
## Kernel event framework

Event protocol codecs live in `core/` so kernel and ring-3 consumers share one
wire definition. The kernel dispatcher checks endpoint ownership at
subscription time, stores bounded copied messages, and uses nonblocking sends.
The syscall boundary pumps deferred delivery; keep this out of interrupt
context because message allocation is not interrupt-safe. Preserve queued
events across transient allocation failure, and keep queue exhaustion visible
to event publishers.

Filesystem bindings derive their protocol version from kernel launch metadata.
Syscall 19 validates one public endpoint per authorized process. Keep VFS
lookup keyed by endpoint, verified owner, and protocol version; do not infer
protocol selection from discovery names.

Block-service bindings derive device identity from a caller-owned kernel
device handle. Validate both the handle type and endpoint owner in the kernel,
then validate the event sender and current endpoint owner in VFS. Keep block
binding state separate from filesystem binding state. Mount parameters carry
an endpoint selector only; they must not carry authority or a claimed device
identity.

Keep ELF-launched user stacks large enough for optimized service dispatch and
bounded protocol records. The launcher maps eight pages and preserves an
unmapped guard before the fixed device-DMA window. Heap growth stops before
both regions; device DMA virtual addresses must stay within their reserved
window and out of the stack.

Boot module staging uses the kernel allocator at the exact validated EROFS
file size. `LaunchUserImageProcess` copies the image into owned address-space
pages before returning, so the temporary staging allocation is freed on both
success and launch failure. Avoid persistent per-module scratch arrays and
arbitrary image-size ceilings; retain the format's u32 read bound and allocator
failure handling.

Mount records retain the protocol version selected from a trusted binding.
Reject unsupported versions before installing mount state, so a failed mount
cannot leave a route that later code might interpret with another codec.
V2 directory-page decoding returns borrowed name slices; consumers must finish
reading or copy those names before the reply buffer is reused.

## OOFS disk format

The v1 disk codec in `module/oofs_disk_format.cpp` validates byte offsets and
little-endian fields without mapping disk bytes onto C++ structs or allocating
memory. Views into B+ tree pages and directory keys borrow the caller's 4 KiB
block; finish use or copy them before reusing the read buffer. Keep local page
checks in this codec and cross-page invariants in the tree walker/checker:
separator bounds, global child uniqueness, sibling ordering, parent/child
consistency, and physical extent overlap require traversal state. Checksum and
digest work remains deferred per the accepted storage plan.

The host checker owns cross-page validation: global page uniqueness, internal
separator ranges, sibling-chain order, namespace reachability, extent coverage,
and physical overlap. Keep that state out of the page codec. Journal reads use
a bounded overlay lookup so a committed metadata image is inspected without
changing the input image.

`OofsReadOnlyVolume` uses one owned 4 KiB scratch page and never retains views
into a block callback's output after the next read. Copy directory keys before
loading their object records, since both trees reuse the scratch page. Keep
device-range arithmetic checked before calling the block adapter, and keep
read-only metadata overlay separate from file extent data reads.

For the OOFS service adapter, authenticate the VFS PID from kernel startup v3
against `ReceiveWithSender`, and also verify that the reply endpoint belongs to
that same process. For block replies, match both the live endpoint owner and
request ID before consuming data. Successful directory pages always advance
the filesystem cursor, including the final nonempty page; return `kEnd` on the
next request instead of using a nonadvancing sentinel.

For OOFS range lookup, choose the extent whose logical interval contains the
requested offset; a lower-bound search may need the preceding record. Directory
enumeration seeks by the parent-ID prefix and filters names after that prefix,
instead of comparing a partial key as a complete directory key. The host test
image covers lookup, a read from inside an extent, and the end of a directory
page.

## Display and standard streams

The sender and endpoint-owner outputs of the native message ABI are 64-bit
`ObjectId` values. Keep service and libc temporaries 64-bit as well; narrowing
them can overwrite adjacent stack storage or truncate authority checks.
Discovery now stores full-width process owners instead of converting them to
u32 IDs. The terminal client verifies the discovery sender and the VTerm reply
sender before accepting a response. Standard stdout is line-buffered, stderr is
unbuffered, and normal `exit` flushes open streams; `_Exit` intentionally skips
that work. Keyboard input and blocking-service timeout policy remain open.
The fixed discovery registry must accommodate all boot services and a modest
number of optional services; keep its limit in sync with the documented
registration set instead of growing it silently in one layer.
Keep discovery names in shared protocol constants so registration and lookup
cannot quietly diverge in spelling or byte length.
VTerm updates its logical screen before issuing bounded device requests. On a
device failure, restore the prior screen and cursor and mark the full screen
dirty; this keeps libc retries from duplicating accepted characters.
Bound startup discovery retries and yield between attempts; do not turn a
missing service into an unbounded wait in synchronous libc output.

Keep character and line input layered on `fread` so all regular file reads
share the stream's buffering, EOF, and error state. Validate `fgets`'s buffer
and bound before writing, and always terminate successful line results. Keep
the one-byte `ungetc` slot ahead of buffered bytes, and include it in logical
position reporting and every input-discard or seek path.
Implement `fgetpos` and `fsetpos` through `ftell` and `fseek` so file-position
tokens include unread buffering and pushback consistently.

Host tests that need userspace headers must not put `userspace/include` before
the host standard library headers when they include `<cstdio>`. Use a narrow
include path or `-idirafter`, and explicitly test the userspace errno storage
instead of the host process errno.
ELF smoke checks should derive segment probes from loaded image metadata; do
not encode a writable-section address from one link layout.

Process credential state is kernel-owned and stored in a fixed-size token set
bounded by the configured 128-token maximum. Keep process creation fail-closed
for empty or unknown sets, normalize redundant weaker tokens once at the
creation boundary, and test delegation through dominance rather than direct
token-ID equality. Keep authority out of ProcessCreate startup and message
payloads; any future user-selected delegation needs an explicitly authorized
kernel API first.
The shared effective-permission helper requires both the attached user's and
the process's token sets to satisfy a grant independently. Callers must source
both sets from trusted state; a successful process check alone is insufficient.
Keep the user-token snapshot in the private process-table slot rather than
`ProcessInfo`: the latter is copied through scheduler and syscall paths, so
adding a second maximum-sized token set there creates avoidable hot-path work.
The private VFS credential event is length-checked against both token counts
before any snapshot is stored. Preserve its 128-token bound and keep duplicate
process IDs idempotent only when the entire snapshot matches; a conflicting
snapshot must fail closed.
Object READ, WRITE, and EXECUTE grants are bounded token lists. An empty list
denies access; unknown or oversized entries fail validation. Keep policy data
out of the on-disk C++ layout and define a versioned serialized representation
before persisting it.

## 2026-12-29 ProcessCreate review

Native syscall 21 uses a fixed 40-byte little-endian request. Keep image and
vector bounds in the shared codec, validate every caller range in the syscall
handler, then copy image bytes and startup strings before invoking the ELF
launcher. The launcher owns mapping, startup-info creation, discovery-endpoint
inheritance, and scheduling. Keep the userspace disk read in libc/VFS and keep
the kernel unaware of OOFS paths. The console demo's one-shot lookup runs only
after the storage smoke has mounted OOFS, avoiding retries in ordinary boots.

## 2026-12-29 Public permission configuration

Read `configuration/permissions.oov` through the existing mounted filesystem
protocol in bounded chunks. Keep the decoded `ValueDocument` alive for as long
as `PermissionTokenOrder` borrows its dominance matrix. The userspace
allocator adapter may round up only for alignment and must fail cleanly on
overflow or heap exhaustion. Before policy load, allow only the credentialed
namespace operations required to establish the EROFS mount; keep file and v4
object access closed until decode succeeds.

## 2026-12-30 Public account database

Keep the account file as one versioned core `Value` with a bounded account
list. Encode u64 IDs as eight little-endian bytes because serialized integer
values are signed. Avoid allocating a maximum-size account/token table on the
service stack; validate each record with one bounded token array and scan
earlier entries for parent and unique-name checks. Keep the decoded users
document only where later account/session work needs its data. Require a
byte-string password hash field and never serialize plaintext.

## 2026-12-30 Writable configuration mount

Keep bootstrap seeding idempotent per file: read both EROFS seed values,
create only missing OOFS entries, and never replace a nonempty persistent
entry. Validate the mounted values before publishing the configuration mount;
any validation failure must leave VFS user-facing filesystem requests closed.
The current mount hook performs these filesystem calls synchronously while
handling the mount request, and the two-file seed is not an atomic transaction.
The configuration and storage volumes now mount, seed, and retain proof files
across the QEMU restart check. Keep the synchronous seeding limitation visible
until mount work is moved out of the request handler or made asynchronous.

## 2026-12-30 OOFS extent-tree splits

Extent mutation now records the search path and stages leaf, parent, internal,
and new-root pages with allocator-backed buffers. Keep the recorded child
ordinal and separator ordering explicit. Journal admission remains the final
bound on a split cascade. Tests exercise nonfull-parent insertion, full-root
propagation, and reads after remount. Bitmap-index tests now cover leaf and
full-parent splits plus remount.

## 2026-12-30 OOFS bitmap-index growth

The host formatter builds bitmap indexes at multiple levels, and the module
uses the same separator propagation rules for group insertion. The insertion
staging currently sits in a large lambda inside `ReplaceFileData`; extract it
into a focused helper in a later readability increment, keeping allocation,
index staging, and journal admission as visible separate steps. Keep the
one-new-group transaction bound explicit until staging can safely overlay
multiple pending index insertions. QEMU caught an oversized stack frame during
the first freestanding pass; page images now use allocator-backed buffers, and
the complete check passes with a roughly 2.6 KiB mutation frame.

## 2027-01-01 OOFS object and directory index growth

`CreateObject` now stages object and directory B+ tree split cascades in one
journal plan. Keep separator propagation and root growth covered for both
trees. Allocate 4 KiB scratch pages and bitmap state through the configured
workspace allocator; stack-local pages faulted in the ring-3 OOFS process.
The insertion and allocation routines are currently local lambdas in
`CreateObject`; consider extracting shared tree mutation helpers when another
operation needs the same behavior, without adding a generic abstraction for a
single call site.

## 2026-12-30 Small allocation alignment

Round each small ledger portion's internal size up to `alignof(max_align_t)`.
This preserves alignment for the next metadata header and for returned
allocations even when callers request odd byte counts. Keep the recorded
requested size unchanged so `Free` still validates the caller's exact size.
UBSan caught the old misaligned header access; a regression test and the full
ASan/UBSan host suite now cover allocation, release, and reuse of odd sizes.

## 2026-12-30 VFS Move/Remove payloads

Keep application namespace payloads expressed in global folder IDs and names;
translate them to volume-local IDs only inside VFS. Decode Move with explicit
component offsets and validate both names before any mount lookup. Remove uses
the shared component payload. This keeps local storage IDs out of client frames
and makes malformed lengths fail at the protocol boundary.

The VFS `FolderTree::Move` projection operation preserves a folder ID and its
descendants while reparenting it. Reject root moves, cycles, duplicate names,
and destination-capacity failures before mutating either parent. The persistent
driver operation must commit first; publish this projection only after it
returns a validated success.

## 2026-12-30 libc path removal and demo disk

Keep `remove`, `unlink`, and `rmdir` as thin C wrappers over one bounded path
resolver and the VFS Remove operation. Resolve the parent from a path prefix
instead of allocating a temporary copy. Check the target kind before sending
the mutation, return POSIX errno values for wrong-kind and trailing-separator
cases, and verify disappearance with `stat` in the disk demo smoke.

The console demo disk must reproduce the two-volume geometry expected by the
ABI smoke: separate 128-block storage and configuration ranges in one 1 MiB
image. The host seed helper mounts the first volume rather than assuming the
whole disk is one filesystem. Keep `demo-check` at 45 seconds because TCG boot,
OOFS seeding, and the child sleep can exceed the earlier 20-second limit.

## 2026-12-30 VFS permission mapping

Keep protocol-operation-to-right mapping in the small
`vfs_authorization.h` helper and cover every protocol operation plus an
unknown-value fail-closed case with a table-style unit test. VFS
uses the shared effective-permission evaluator for both trusted user and
process snapshots. Close operations remain possible for an owned token so
clients can release capabilities. The current implicit weakest-token grants
are a deliberate bootstrap stage; do not claim per-object isolation until VFS
loads and checks persisted grant fields.

Validate combined permission masks before evaluating them. Unknown bits must
deny the request instead of being ignored as if no rights were requested;
cover helper-level malformed masks as well as unknown operation enum values.

VFS configuration bytes are temporary allocations: release them after
deserialization and on every partial-read failure. Keep only decoded policy
documents that remain borrowed by the active permission and account state.

Every filesystem driver must validate the actual IPC sender against its
kernel-established VFS peer before dispatch. Include an end-to-end direct-call
denial check, then test normal access through VFS so the smoke test does not
weaken the boundary it is meant to verify.

Block services should apply the same rule at the next layer: accept requests
from their kernel-selected filesystem peer, not arbitrary clients. Keep a
direct-call denial test and cover successful hardware I/O through the mounted
filesystem path.

## 2026-12-31 Per-object permission metadata

Keep the in-memory `ObjectPermissionPolicy` and serialized `oo.permissions`
map aligned in one core decoder. Require the exact three operation keys,
validate each token against the loaded order, and leave the caller's output
unchanged on failure. Test missing metadata, valid lists, unknown tokens,
wrong value types, and duplicate or extra keys. Preserve empty lists as an
explicit deny rather than confusing them with absent metadata.

## 2026-12-31 OOFS v2 object metadata

Keep the object B+ tree value a bounded descriptor. Store serialized metadata
up to 32 bytes inline; larger values use copy-on-write extents in the reserved
high-bit stream namespace. Validate the metadata map before mutation, validate
descriptor length/inline consistency while decoding, and ensure extent
coverage matches the descriptor after restart and in `tools/oofs check`. Never
free an external metadata stream separately from its object-record commit.

Filesystem v2 and VFS v4 field Get/Set must retain caller ownership checks and
expected-revision checks end to end. Build map updates from decoded borrowed
values, serialize while all source documents are alive, and release every
temporary through the caller-provided allocator on success and failure. Keep
managed `oo.*` fields outside the ordinary Set path. Test missing fields,
stale revisions, malformed serialized values, large values, and the persistent
VFS-to-OOFS route.

Concrete VFS grant checks load the managed `oo.permissions` Value through the
filesystem-v2 reply endpoint. Give each nested request a unique internal ID,
verify both driver ownership and the echoed ID, and release decoded temporary
documents on every path. Directory checks must walk the bounded namespace
parent chain so a caller cannot bypass an ancestor's EXECUTE grant by using a
previously learned folder ID. Keep explicit-grant allow/deny coverage separate
from the weakest-token missing-field default.

When removing an object, free its file and metadata extent streams in the same
journal plan as its directory and object records. Cross-leaf deletion updates
parent separators, unlinks empty leaves, preserves sparse nonempty pages, and
collapses unary roots. Keep the full mutation within the 14-image journal
budget or reject it without persistent changes.

Keyboard modifier state must distinguish a physical press from typematic make
bytes. Toggle keys change state on the first make edge and rearm on release;
cover repeated make bytes in the Set 1 decoder tests.

OOFS staged transactions keep their metadata overlay separate from disk until
one journal commit. Every reader used by later staged operations must see the
overlay, while nontransactional service reads must remain fenced from it. Test
the old on-disk view before commit, merged state after remount, abort cleanup,
and recovery at each journal flush boundary.

VFS transaction tokens are opaque to clients and bind to the verified sender,
service endpoint, and mount incarnation. Forward only the private driver token.
When abort discards staged revisions, invalidate affected file tokens so a
caller cannot continue with a revision from data that no longer exists.

Keep transaction-local VFS projections explicitly bounded and scoped to the
client token, verified sender, parent folder, service, and mount incarnation.
Reserve a projection slot before issuing a persistent mutation. Remove the
projection on commit, abort, process exit, or ambiguous failure. Do not use a
transaction-local lookup result as a global namespace entry before commit.
In libc, retain the client token when Commit/Abort fails or returns a malformed
reply so the caller can retry or reconcile the operation; clear it only after a
well-formed successful finish reply.

Transaction revision tracking is per-volume and allocated through the mount's
mutation workspace. Free it on every transaction finish and mount reset. A
created object starts at revision 1; further staged updates keep that value.
For an existing object, all staged updates return its original revision plus
one, so VFS must accept an unchanged revision only when the validated
transaction token is present.

Save request fingerprints are deterministic and non-cryptographic. Include the
operation and every semantic payload byte in order, while excluding per-hop
request IDs and private VFS tokens so retries can be compared. Never use this
fingerprint for authentication, integrity protection, or authorization. Keep
the receipt outcome and fingerprint in the same durable commit before claiming
restart-safe QuerySave.

OOFS receipt records are bounded by the format's fixed 128-entry limit. Sort
the B+ tree by opaque SaveID bytes, but choose eviction by a separate monotonic
sequence; key order is not recency. Encode the fingerprint, outcome, and
sequence explicitly in little-endian fields. Keep the receipt catalog and
pages in the same journal plan as the transaction result, and test remounts on
both sides of each flush boundary.
