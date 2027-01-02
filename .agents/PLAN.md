# Development Plan

This is the forward plan, not a commit diary. Keep completed work summarized
once, put wire and storage contracts in `docs/protocols/`, and update the
current focus when a milestone is verified. Continue autonomously through
implementation, bug search, fixes, and code-quality review; ask the user only
when a material design choice is needed.

## Project direction

Build a small x86-64 system where the kernel provides protection and
mechanisms, while ring-3 services implement policy. Grow storage through VFS,
and develop display, input, executable loading, libc, identity, and permission
enforcement alongside tests. Keep all filesystem and device drivers in
`module/`, generic serialization and object policy in `core/`, and applications
and libc in `userspace/`.

## Current implementation

- **Kernel:** ELF64 ring-3 process creation, isolated address spaces, process
  heaps, endpoint and device-capability handles, message transport, typed
  private kernel events, timer sleep, and bounded hardware operations.
- **Core:** allocator-based containers and serialization, wire helpers,
  object identity and permission policy, ELF and EROFS parsing.
- **Services:** discovery, one VFS namespace service, EROFS, OOFS, virtio-blk,
  VGA text, virtual terminal, logical keyboard, and a PS/2 driver.
- **Storage:** VFS routes filesystem requests; OOFS provides indexed objects,
  directories, extents, allocation, a redo journal, revisions, transactions,
  and durable save receipts. The QEMU disk path verifies data after restart.
- **Userspace:** process heap and C allocation functions, file and directory
  APIs, metadata, streams, terminal input/output, process creation, and a
  disk-loaded console demo.
- **Identity:** trusted process credential snapshots, token-order policy,
  `/configuration` bootstrap data, object owners, and managed per-object
  permissions are implemented in stages. The full account/session workflow
  and complete VFS grant coverage remain active work.

See `.agents/ARCHITECTURE.md` for ownership and `docs/protocols/` for exact
contracts.

## Active work, in order

### 1. Finish VFS and OOFS transactional behavior

1. Publish namespace mutations only after durable OOFS completion. Keep VFS
   cache state, object records, parent indexes, and revisions consistent for
   create, move, and remove.
2. [partial] Exercise expected-revision conflicts, duplicate transaction IDs, full
   journal admission, driver loss, uncertain completion, and restart recovery
   through the real VFS → OOFS → block service path. The libc `write` and
   `pwrite` wrappers refresh revisions before sending mutations, so test stale
   revision rejection with raw VFS v5 requests rather than those wrappers. The
   disk demo now sends an explicit-revision range write and verifies a stale
   writer receives a conflict without changing the newer byte. Journal limits,
   driver loss, uncertain completion, and interrupted device I/O remain open.
3. [done] Verify the 128-entry receipt policy end to end. The three-boot
   console demo checks committed and aborted outcomes and data across restart,
   repeats QuerySave and compares fingerprints, rejects Begin with a retained
   SaveID, adds enough receipts to evict the oldest, then confirms retained and
   evicted results after another restart. Host volume tests cover the same
   retention boundary.
4. Test device timeout and interrupted commit behavior with a block adapter
   whose successful flush guarantee is documented. Keep writable mount
   disabled where the guarantee is unavailable.

Storage bounds to preserve and expose in tools/docs: at most 14 distinct
metadata replacement images per journal commit; at most one new bitmap group
per mutation; one file's extent records must fit an extent leaf. Reject an
oversized operation before publication.

### 2. Complete object permission enforcement

1. Apply `oo.permissions` at every VFS operation: directory EXECUTE for path
   traversal, READ for listing/content, WRITE for mutation, and checks on all
   relevant source, target, and destination objects.
2. Preserve the configured weakest-token default when an object has no grant
   metadata. An empty grant denies; malformed metadata fails closed.
3. Permit grant updates only through the dedicated revision-checked operation
   when the caller is the object's owner **or** satisfies the configured
   strongest token. Ordinary field Set must reject managed `oo.*` values.
4. Add allow/deny tests across EROFS and OOFS, all token combinations, nested
   directories, and persistent restart. Prove a denied request changes no
   bytes, revision, namespace entry, or receipt.

### 3. Build account and session workflows

1. Keep the versioned account list and policy under `/configuration`. EROFS
   supplies the bootstrap seed; writable OOFS is the live source. Store
   password hashes only, never plaintext.
2. Specify hash algorithm, salt generation, password reset, recovery, and
   account ID allocation before implementing password-bearing updates.
3. Implement ring-3 account and authentication/session services. The kernel
   attaches trusted user identity and token snapshots at launch; services do
   not accept identity or token authority from message payloads.
4. Add user creation, home-directory setup, session launch, child inheritance,
   logout, and failure recovery. Launch the account's configured shell in a
   virtual terminal. Exercise this path with OOSH under two different users.

### 3a. OOSH implementation track (planned)

Follow the [OOSH design](../docs/oosh.md). Host interpreter work can begin
independently of authentication. Keep the session and permission gates above
for deployment.

1. [partial] Implement the host-testable lexer and parser under
   `userspace/oosh/`. The current slice handles words, strings, signed
   integers, variables, let bindings, calls, and pipelines. It has a libc
   malloc/free allocator adapter and an arena-owned parsed program. Host tests
   cover command and expression forms, pipelines, malformed input, and empty
   source. Next, add nested expression parsing and evaluator behavior, then
   compare script and interactive execution and test allocation failure.
2. Add closures, catchable errors, hygienic macro expansion, command calls
   and typed pipelines. Test name capture, recursion limits, evaluation
   order, quoted paths and literal arguments containing shell syntax.
3. Build the ring-3 ELF and bridge VTerm, VFS v5, discovery, message exchange
   and process launch. Test stale revisions, denied access, bad replies,
   unknown commit outcomes and cleanup on errors.
4. Package the global OOSH library and implement personal configuration.
   Test interactive defaults, script opt-in and recovery without a profile.
   Verify ordinary users cannot replace the library or affect other sessions.
5. Implement SH and CMD wrappers in OOSH. Test command precedence, ordered
   executable search, argv boundaries and failed launches. Specify child exit
   notification, stream inheritance and terminal handoff before job control.
6. Exercise familiar SH and CMD commands in QEMU. Run a script from disk,
   repeat its operations through keyboard input and check the saved objects
   after restart. Integrate authenticated launch when sessions are available.

### 4. Add resource limits

Use validated monotone resource-share tables from configuration. Compute
effective limits from both user and process policy. Enforce heap growth and
child-process creation first, then add storage and CPU only when accounting is
available. Test exact limits, exhaustion, delegation, and cleanup on exit.
Do not advertise limits the system does not measure.

## Long-term direction

- Add more concrete device and keyboard drivers. Keep device policy in ring-3
  services; load keyboard layout data through VFS. The basic QWERTY layout is
  part of EROFS.
- Add filesystem adapters such as FAT32 and ext2 behind the same VFS object
  model. OOFS remains the default native filesystem; metadata and permissions
  should work across filesystems where their capabilities permit.
- Grow the C library and compatibility layers. POSIX and Windows compatibility
  have equal priority; both should map to the same documented native identity,
  file ID, and mount-instance model.
- Add a message-based tiling window system and terminal emulator that can
  host the same OOSH REPL as the text terminal.
- Keep NX a long-term memory-protection goal. Prioritize basic correctness,
  bounded authority, and testable service boundaries first.
- Keep reusable polynomial checksums, SHA-256, and Mersenne Twister visible as
  future `core/` candidates. Define consumers, seed source, and security
  properties before implementation. Image checks remain structural for now.

## Cross-cutting completion gates

- Check overflow, address validity, ownership, and bounds at every syscall,
  protocol, parser, and storage boundary.
- Use kernel sender metadata and trusted launch bindings for authority. Treat
  endpoint numbers and discovery names as routing data, not credentials.
- Document protocol version, byte encoding, limits, errors, and object
  lifetime. Do not depend on C++ structure layout or implicit padding.
- Release handles, allocations, process state, and pending I/O safely on
  failure, exit, restart, and unmount.
- Test success, malformed input, boundary behavior, denial, and failure
  recovery. Use host tests for pure logic and QEMU for real process/service,
  device, persistence, and restart paths.
- Run a bug-search increment every three to five implementation increments;
  record confirmed defects in `.agents/BUGS.md`, fix them, then review code
  quality and readability.

## Build and verification entry points

`make test` runs host tests. `make check` builds and checks the system in QEMU.
`make demo-check` verifies the disk-loaded console application, and
`make keyboard-input-check` checks the keyboard-to-terminal input path. Run
the narrowest relevant checks while iterating, then the full set for a
milestone.
