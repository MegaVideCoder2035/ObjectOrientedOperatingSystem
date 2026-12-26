# OOFS: Object Oriented File System (v1 design proposal)

**Status:** proposed; no OOFS formatter, driver, or transaction implementation
exists. The filesystem v2 common envelope and initial field, namespace, and
range payload codecs are implemented alongside the v4 VFS envelope and
dispatcher. VFS
supports directory lookup, paged listing, and create-directory requests. Other
v4 operations remain unsupported. The design direction is approved: one
ring-3 VFS process receives every application filesystem request, and one
ring-3 OOFS driver process serves all OOFS volumes. OOFS records are passive
dictionary data. A directory does not create a process, thread, endpoint,
mailbox, discovery registration, or permanent IPC handle.

This proposal supersedes any folder-as-receiver interpretation. It preserves
the current VFS process split and specifies a small redo journal. The current
VFS and protocol state are in `vfs.md`, `folder_protocol.md`,
`vfs_file_service.md`, and `filesystem_service.md`.

## Scope and boundaries

- Single user, public fields, one writer per volume, durable atomic saves
  across multiple objects on one volume, with optional batching.
- No protected sharing, snapshots, encryption, hard links, cross-volume
  commits, or concurrent writers in v1.
- VFS owns request dispatch, global folder IDs, path rules, mount routing,
  caller sessions, namespace changes, and replies.
- OOFS owns local object records, dictionaries, indexes, allocation, journal,
  and recovery. One OOFS process can serve multiple mounted volumes.
- Device services own geometry, bounded I/O, flush, and hardware queues. The
  kernel owns message transport, trusted sender identity, endpoint ownership,
  device isolation, and early EROFS image access. It has no OOFS parser or
  per-file registration.

```mermaid
flowchart TD
  C[Applications and compatibility wrappers] -->|all filesystem requests| V[One ring-3 VFS process]
  V -->|mount and object operations| O[One OOFS driver for all OOFS volumes]
  V -->|existing read path| E[EROFS driver]
  O -->|block protocol v1| B[Block-device service]
  B -->|device capability| K[Kernel]
  E -->|private boot-image capability| K
```

Creating a million folders on two OOFS volumes still uses one VFS and one
OOFS process. Persisted records do not have runtime processes or callable
methods. Identity, kind, fields, containment, and invariants live in records;
shared C++ handlers operate on decoded data. Never store a C++ instance or
callable address on disk.

## IDs, namespace, and bounded memory

| Identifier | Lifetime and meaning |
|---|---|
| Endpoint ID | Names a service or reply destination. Applications send filesystem requests only to VFS. |
| Global folder ID | VFS-issued u32; root is 1; never reused during a VFS lifetime. |
| Mount instance | VFS-issued u32, paired internally with the service incarnation; revoked on detach/failure. |
| Local object ID | Persistent u64 scoped to a volume; root is 1; monotonic, never wraps or reused, and never exposed as an application handle. |
| Open/transaction token | Opaque VFS table key bound to sender lifetime, VFS incarnation, and mount instance; no separate endpoint. |
| Save ID | Client-generated 128-bit retry identity; distinct from per-hop request IDs. |

For mounted directories, VFS maps global IDs to a mount and driver-local
directory key. The mount root uses the existing mount-point ID. The driver
owns persistent entries; VFS folder entries are projections. Keep an inverse
mapping so lookup and rename preserve IDs for live folders, and invalidate
removed IDs. Never store VFS IDs in OOFS records. After VFS restart, clients
rediscover VFS and resolve paths again.

Keep the prototype's recursive mount staging for EROFS and small legacy
mounts. Native mounts stage only their root and fetch children on demand. Use
a dynamic namespace index. Pin mount points, their ancestors, active
operations, and open references. Evict names, child lists, and decoded records
under pressure. Retaining issued v3 IDs still costs one mapping per visited
directory: cap that table and return `kTableFull` before accepting an
operation that needs another ID. Do not silently recycle a live ID. New API
folder tokens may be released after traversal to avoid permanent mappings for
temporary components.

Path policy starts at root for absolute paths and at the supplied folder for
relative paths. Repeated separators, `.` and `..` are handled by VFS; `..` at
a mounted root follows the VFS parent and remains at global root when already
there. Stored names are byte-exact, 1–31 bytes, and reject slash, backslash,
control bytes, `.` and `..`. No Unicode normalization is implied. Existing
path messages remain limited to 44 bytes; longer paths use multiple new
component-token operations.

## Protocol migration

Existing wire formats stay unchanged:

| Boundary | Existing contract | Proposed evolution |
|---|---|---|
| Client to VFS | Folder v3 handles namespace/create/mount; VFS file v1 reads 1–45 bytes by path. | Add object protocol v4 to the same VFS listener, identified by first byte 4. Keep v1/v3 parsers unchanged. |
| VFS to filesystem driver | Filesystem v1 defines mount, unmount, enumerate, lookup, read, create, write, flush, and create-directory. | The v2 common envelope and operation/status tags are implemented. Add operation payload codecs and VFS negotiation/dispatch for local directory keys, field operations, revisions, transactions, receipts, and 64-bit sizes. Writable native mounts require explicit v2 confirmation. EROFS stays on v1. |
| Driver to device | Block v1 supports geometry, read, write, flush, up to 8 logical blocks and 4096 bytes per transfer. | Require successful flush, exclusive writer control, and recovery from timed-out I/O for writable mounts. |
| Legacy kernel service | `file_protocol.md` is transitional. | New operations never route through the kernel file service. |

The existing folder v3 reply may disclose a mounted endpoint and keeps its
layout for compatibility. For native mounts, treat it as informational. OOFS
rejects direct application calls even when the endpoint is known. It
authorizes the configured VFS process using trusted sender metadata and a
launcher-provided binding; missing binding fails closed. Direct EROFS driver
smoke tests remain separate from the application API.

Filesystem v1 uses u32 IDs, offsets, and lengths. A compatibility mount may
use a mount-local u32 alias table for u64 object IDs, but must explicitly
reject unrepresentable sizes or exhausted aliases. Never truncate. Never
compose separate v1 writes into an atomic save. Select protocol version only
from a kernel-issued trusted mount binding that associates the service
endpoint, verified owner, and protocol version. Confirm the selected version
during mount; fail closed if the binding is absent or mismatched.

### Proposed v4 envelope

Object protocol v4 is a proposal with a 16 KiB maximum frame and 12 KiB range
data limit. Request fields, in order, are version u8, request ID u32, opcode
u8, reply endpoint ID u32, payload length u16, then bounded payload. Replies
are version u8, request ID u32, status u8, payload length u16, then payload.
All integers are little-endian. Reject mismatched lengths, unknown operations,
and invalid field combinations. Existing codecs retain their current limits.
The envelope operation tags and common status values are specified below.
Payloads implemented by the prototype are specified in the next section;
remaining operation payloads are not yet wire ABI.

The envelope codec assigns operation byte values in the order shown below.
Operation-specific payloads are implemented for Lookup, List,
CreateDirectory, Open, Describe, ReadRange, and Close. These file operations
use the current filesystem v1 compatibility path; native OOFS storage remains
unimplemented. Other tags remain recognized but return `kUnsupported`.

| Value | Operation |
|---:|---|
| 1–8 | Lookup, List, CreateDirectory, CreateFile, Open, Describe, Get, ReadRange |
| 9–14 | Set, Patch, WriteRange, Resize, Move, Remove |
| 15–19 | Begin, Commit, Abort, QuerySave, Sync |
| 20–21 | Mount, Unmount |
| 22 | Close |

The initial envelope status byte assignments are: 0 `kOk`, 1
`kInvalidRequest`, 2 `kNotFound`, 3 `kAlreadyExists`, 4 `kPermissionDenied`,
5 `kNoSpace`, 6 `kStaleToken`, 7 `kConflict`, 8 `kInvalidMount`, 9
`kTransactionTooLarge`, 10 `kOutcomeUnknown`, 11 `kUnsupported`, and 12
`kIoError`, 13 `kReadOnly`, and 14 `kTableFull`. Operation-level use of these
values is still part of each operation's API specification.

### Implemented first operation payloads

Lookup and CreateDirectory share a component payload: parent global folder ID
u32, component length u8, and one component of 1–31 bytes. Names reject slash,
backslash, control bytes, `.` and `..`. Lookup replies with kind u8, identity
u64, and size u64. Directory identity is the global folder ID and size is
zero. File Lookup returns an opaque VFS-scoped u64 identity, never the
driver's local object ID. The VFS maps the identity to mount folder, service,
mount instance, and local object ID. Repeated lookups of the same file in one
mount instance return the same identity; a replacement object or remounted
instance gets a new identity. IDs are not reused during a VFS lifetime. The
prototype retains at most 256 identities and returns `kTableFull` before
issuing another. List keeps file identities at zero until it has an operation
that can use a global file identity. Open uses the same component payload and
replies with an open token u64 and file size u64. Only regular files resolvable
by the filesystem v1 lookup path can be opened. CreateDirectory replies with
the new global folder ID u32.

Describe and Close use an open-token payload containing token u64. Describe
replies with size u64. ReadRange uses token u64, offset u64, and requested
length u32. Requested length is 1–12 KiB. The reply contains bytes only and
may be shorter at end of file. The v1 adapter reads in chunks of at most 45
bytes and rejects offsets that cannot be represented by v1. Close returns an
empty success reply and invalidates the token. Tokens are bound to the
verified sender process and current mount folder, service, and instance. A
different sender or an unknown token returns `kStaleToken`; an unmounted or
replaced route returns `kInvalidMount`. The VFS holds 32 tokens and returns
`kTableFull` when all slots are occupied. `Get` remains unsupported until the
filesystem driver exposes typed field reads.

VFS receives a private lifecycle endpoint handle at launch. The kernel sends
the standard eight-byte process-exit event from its root process to this
endpoint. VFS clears all open tokens and list cursors owned by the exited
process. If the exited process owns a cached filesystem endpoint, VFS marks
its mounts unavailable. Clients can explicitly release tokens with Close;
process exit and VFS restart also release them.

List request payload is folder ID u32, opaque cursor token u64, and maximum
entry count u16 (1–128). Cursor zero starts a listing. Reply payload is entry
count u16, next cursor token u64 (zero means complete), then entries. Each
entry contains kind u8, name length u8, identity u64, size u64, and name bytes.
Directory identities are global folder IDs; file identities are zero because
List does not open files. A continuation token is bound to the trusted
sender, folder, and mount service/instance. Tokens from another sender, an
unknown slot, or a changed mount return `kStaleToken`. The prototype holds 16
active listing cursors and reports `kTableFull` when exhausted.

CreateDirectory first stages the global folder mapping. On a mounted folder it
then calls filesystem v1 `kCreateDirectory`; only a successful driver reply
publishes the staged mapping. A read-only EROFS mount returns `kReadOnly`. An
unmounted synthetic folder is created in volatile VFS state. The current
namespace remains fixed-capacity; dynamic native indexes and lazy mount
population are later work.

VFS uses `ReceiveWithSender` and `OpenSendHandleWithOwner`, binds sessions and
staged work to verified sender identity, and never trusts a payload PID. It
assigns a fresh downstream request ID and records client, original request ID,
reply handle, expected driver, mount incarnation, and operation. Two clients
may reuse the same client request ID. The v4 design uses one
VFS-owned reply endpoint for driver responses; the prototype reuses one reply
endpoint and caches up to 16 driver send handles to avoid consuming a new
process handle per filesystem operation. Drivers verify VFS ownership, and
VFS captures each driver endpoint owner and matches the actual sender,
downstream ID, and live route. Stale or wrong-sender replies are rejected.

Process bounded work in round-robin order and park pending I/O in a bounded
table. A full client channel can still block synchronous Send; a pending table
alone does not isolate stalls. Use bounded nonblocking reply delivery or
equivalent transport support before claiming stall isolation. Release locks
before replies.

## Object model

An object record has stable local ID, kind, revision, parent ID, and named
fields. Root ID 1 has no persistent parent. A containing directory entry
supplies the name; the record keeps a reverse name for validation. This is
diagnostic notation, not an encoding:

```text
Directory 9   revision 20
  oo.kind       "Directory"                 immutable
  oo.policy     {create:1, detach:1}         managed
  oo.children   {"atlas":42, "notes":55}    indexed

Document 42   revision 7   parent 9   name "atlas"
  oo.kind       "Document"                  immutable
  oo.policy     {edit:1, move:1, remove:1}   managed
  title         "Coast survey"              mutable
  contents      <byte string, 8388608 bytes>
  layers        [{name:"soundings", depth:12}]
  oo.size       8388608                     derived
```

Use the allocator-backed generic value encoding in
`docs/protocols/value_serialization.md`. It includes null, boolean, integer,
string, byte-string, list, and string-keyed map values. Byte and key lengths
use u32 fields; payloads can grow to the format and allocator limits. Local
references are not part of this encoding. References grant no authority and
do not create extra parents. OOFS rejects duplicate field keys, invalid bounds,
excessive nesting, and unknown mandatory tags. Reserve `oo.` for managed
fields. Never execute methods stored on media.

Use a B+ tree keyed by local object ID, a directory index keyed by parent and
component, and separate field and extent indexes for large records. Inline
values up to 128 bytes. Store larger byte ranges outside the dictionary so a
title edit does not rewrite file content. Derive size from logical content
length. Resize by truncate or zero extension and clear unused tails before
re-exposing bytes. A structured document with no byte view rejects stream
operations. Compatibility drivers may project foreign file content as one
byte-string field.

All v1 fields are public. Parent ID is containment and validation context,
never caller authority. VFS checks operation policy and OOFS rechecks
persistent invariants at commit. Field update requires edit on target, create
on destination, detach on source parent, and move/remove on target as
applicable. Read-only mounts override mutations. Ordinary field operations
cannot change policy, identity, derived fields, or immutable values. Keep
persistent changes behind VFS; do not publish writable kernel mirrors. There
is no application confidentiality in this single-user policy.

## Proposed mount parameters

Keep the existing 20-byte form within the filesystem protocol's 48-byte
parameter capacity:

| Offset | Size | Field |
|---|---:|---|
| 0 | 4 | block service endpoint ID |
| 4 | 8 | first device logical block |
| 12 | 8 | number of device logical blocks |

Values are unsigned little-endian. VFS forwards bytes unchanged. OOFS checks
trusted device selection, nonempty range, overflow, alignment, partition
bounds, and exclusive access. Reject overlapping writable mounts even through
different service aliases. An endpoint number alone grants no device
authority. Partition-table discovery is outside this format.

## Volume layout and small redo journal

Filesystem block size is 4096 bytes. The proposed fixed journal is 64 KiB and
has an explicit per-transaction cap of 14 replacement metadata blocks:

| Volume-relative blocks | Purpose |
|---|---|
| 0 and 1 | Matching geometry superblocks with volume identity, version, feature bits, root, and fixed index locations |
| 2 | Journal header with sequence, count, and home-block list |
| 3–16 | Up to 14 replacement metadata block images |
| 17 | Commit marker bound to journal sequence |
| 18 onward | Allocation bitmap, object/field indexes, directory pages, receipts, and extents |

Count every distinct changed metadata home block, including bitmap, index
splits, receipt, and allocator blocks. Reserve and validate the complete plan
before publication. The sample transaction changes 12 pages (two directory,
four object, two field, one extent metadata, two bitmap, one receipt); three
more split pages exceed the cap and the save fails intact with
`TransactionTooLarge`, mapped to `kNoSpace` where v1 status is the only
available result. Payload data is written separately. A small logical change
can exceed the journal budget. Increasing journal size requires a format
decision.

`module/oofs_journal.cpp` implements only this admission boundary. It accepts
borrowed 4 KiB replacement images, deduplicates repeated home-block entries by
keeping the latest image, rejects blocks 0–17 and addresses outside the volume,
and refuses a fifteenth distinct metadata image. The caller must keep every
image alive until the plan is reset. No journal bytes are written yet.

### Ordered commit protocol

1. Begin with a durably empty commit marker. Write new payload into reserved
   free blocks, preserving old live blocks. Flush.
2. Write the header and all replacement metadata images. Flush.
3. Write the sequence-matching commit marker and flush. This is the durable
   decision. Never report definite abort after the marker may have reached
   storage.
4. Install every home image and flush. Readers see the previous complete view
   or the new coherent view, never partially installed metadata. Publish VFS
   changes after the driver confirms a coherent committed view.
5. Clear and flush the marker before journal reuse or freeing old blocks. The
   first implementation replies success after cleanup. A failure after durable
   commit requires recovery, never partial compensating undo.

On mount, validate geometry and bounds before journal access. Replay a valid
committed sequence idempotently, flush and clear before exposing the volume.
An empty marker leaves old home metadata authoritative and uncommitted
allocations unreachable. Reject duplicate, reserved, out-of-volume home
addresses and malformed committed records. Ambiguous outcome stops writable
recovery. Fence timed-out writes before trusting disk state.

There are no checksums or digests in this proposal. Structural validation
does not detect every torn or corrupted write. Writable operation requires a
qualified device/adapter that guarantees ordered flushes and atomic commit
marker transitions, including clearing. Block protocol v1 does not certify
those properties; refuse writable mount without that contract. Broader
torn-write and corruption protection needs a separate integrity design.

| Medium | Scheduling within each flush phase |
|---|---|
| Conventional HDD | Prefer contiguous allocation, sort independent requests by address, and batch small saves to reduce seeks. |
| SSD | Coalesce changes per metadata page, batch commits, and measure write cost. Block v1 has no discard. |
| USB, SD, eMMC | Require confirmed persistence, drain before removal, and invalidate state on media change. |
| Virtual/persistent-memory adapter | Require the same durability, alignment, and failure guarantees through cache layers. |
| Raw flash, sequential zones, write-once | Require a translation layer; fixed journal rewrites preclude direct writable use. |

The current virtio-blk service supports bounded read, write, and flush, one
request at a time. Flush may be unsupported. One 4 KiB OOFS block fits eight
512-byte sectors or one 4 KiB sector. Split as required by block limits and
never assume split writes are atomic. Timeout recovery, partition fencing, and
the end-to-end OOFS mount are not implemented.

## Atomic namespace changes and saves

For `CreateDirectory(parent=17, name="maps")`, VFS validates folder 17, the
name, and the route; it reserves a global mapping before asking the selected
driver to persist the change. The driver verifies absence and policy, then
creates the local record and parent index in one commit. After durable success
VFS installs the reserved mapping, invalidates listings, and replies. A failed
commit discards the mapping. A lost completion makes the route unavailable
until reconciliation; if disk commit succeeded but cache install failed, VFS
rebuilds from disk and does not claim rollback. Unmounted synthetic folders
are volatile and must not shadow names inside a persistent mount.

A multi-object save uses `Begin`, `Expect`, staged `Set`/`WriteRange`/`Move`/
`Patch`, then `Commit`. All objects must belong to one volume. The driver
checks all observed revisions, including name misses, at commit; each changed
record advances once. Failure before the commit marker leaves all objects
unchanged. The save is admitted only if all distinct metadata images fit in
the journal.

- One publishing transaction per volume. Optional batches have a defined
  order and share one durability barrier; never split one save across commits.
- Reserve conflicting names and guard mount topology during publication.
  Block affected reads or serve the prior complete view. Invalidate parent
  listings before releasing waiters. Unrelated volumes can progress.
- Reject move cycles under serialization. Do not move/remove mount points or
  their ancestors. Enumeration cursors carry parent revision and last key;
  restart on revision change.
- Commit a bounded receipt table with metadata, keyed by save ID and storing
  request fingerprint and outcome. Identical retries return the saved outcome;
  conflicting reuse is rejected. After uncertain reply recover and query.
  Missing/evicted evidence returns `OutcomeUnknown`; do not replay blindly.
- Reap unsubmitted work after verified exit/expiry. Submitted work must finish
  or recover even if its client exits. The current process-event protocol
  reaches selected bootstrap services only; ring-3 VFS lifecycle delivery or
  equivalent lifetime tracking is needed before exit cleanup. Driver failure
  invalidates routes/tokens and fences old I/O before remount. Never expose a
  covered namespace as fallback.

## Implementation sequence and review checks

1. [partial] VFS front end: retain folder/file codecs; add the v4 envelope,
   shared object dispatcher, and mockable backend callback. Unit coverage
   checks two senders reusing request IDs, reply-owner mismatch, malformed
   frames, stale-token status propagation, and existing root/mount routing.
   Next, specify operation payloads and replace the unsupported VFS handler
   with namespace and storage operations.
2. Namespace: add lazy native entries, pending mutations, revision
   invalidation, and mount epochs. Check stable IDs on rename and bounded cache
   behavior while preserving EROFS boot/read smoke.
3. Storage engine: implement bounded codecs, host formatter/checker, and
   simulated device. Test malformed metadata, full media, marker transitions,
   interrupted replay, and duplicate save IDs. Generic serialization stays in
   `core/`; OOFS policy stays in `module/`.
4. Integration: load OOFS after EROFS, mount two partitions through the same
   VFS and driver, and verify no cross-volume save, client-visible local ID,
   or endpoint per folder.
5. Release gate: on qualified storage, acknowledged saves survive restart;
   interrupted saves expose complete old/new view; process and endpoint counts
   do not grow with directory count; VFS rebuilds namespace after crash.

The old two-generation allocator proposal is superseded by the journal
admission model above. Tests in this section are acceptance criteria, not
implemented coverage.
