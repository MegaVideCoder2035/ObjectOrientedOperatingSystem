# OOFS: Object Oriented File System (v2 format)

**Status:** the host tool formats and checks OOFS volumes. The ring-3 OOFS
service mounts formatted images, reads files, and uses a fixed redo journal for
metadata commits and replay. Host tests cover create-directory/file and
copy-on-write writes/resizes across remounts, including crossing a 4 KiB block
boundary. A file-backed integration test formats an image with `tools/oofs`,
writes 26 four-block files through the volume adapter, checks no-space
preservation, verifies all contents from a fresh process, and validates the
full image with `oofs check`. A separate formatted image persists a 64 KiB
file with a cross-block write across process restart. Mutable file data can
span multiple bitmap groups. Exact-sized extent descriptors and a bounded set
of bitmap images are allocated through the OOFS service's `core::Allocator`
for each mutation, then freed when the operation ends. The file-backed
integration writes across two logical group boundaries, verifies three
extents after restart, shrinks the file, and checks the result. Extent leaves
now split at object boundaries, propagate separators through internal pages,
and split a full root by creating a new root. Tests cover insertion into a
nonfull parent, a full-root cascade, and reads after remount. Splits that
would divide one object's extent records across leaves remain unsupported.
`oofs format` seeds only group 0; `oofs format-eager` builds a bitmap tree and
group for every volume group. A mutation can create one missing group
by placing its bitmap page at the group's first block, then reserving any
bitmap-index split pages in the same group. Leaf and internal bitmap-index
splits propagate through full parents and grow a new root when needed. The
bitmap page, index changes, allocation bits, and file metadata commit together.
Mutations that need a second newly created group or exceed the 14-image journal
bound fail intact.
The journal admits at most 14 distinct replacement metadata blocks; the
mutation reserves room for its catalog, object, and extent pages and reports
`TransactionTooLarge` when the required bitmap or metadata images exceed that
bound.
Host callback and file-backed tests inject flush failures before and after the
commit marker; separate processes verify old-view preservation and committed
replay, and the image checker accepts both results. These tests do not
establish power-loss behavior on a persistent QEMU disk. VFS v4 routes
create-file, write-range, and resize through filesystem v2 with sender-bound
tokens and revision checks. Create, write, resize, remove, and same-volume
Move route through OOFS. The QEMU two-boot check exercises and verifies the
VFS Move result after restart. Multi-object
transactions and durable-device fault tests remain incomplete.
The filesystem v2 common envelope and v4 dispatcher are implemented alongside
their payload codecs. The design direction is approved: one ring-3 VFS process
receives every application filesystem request, and one ring-3 OOFS driver
process serves all OOFS volumes. OOFS records are passive dictionary data. A
directory does not create a process, thread, endpoint, mailbox, discovery
registration, or permanent IPC handle.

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
| Client to VFS | Folder v3 and file v1 remain compatibility paths. | Object protocol v5 uses the same listener, a distinct first-byte version, and a 64-bit explicit transaction token in every request. VFS validates token owner and mount before forwarding. Folder v3 and file v1 parsers remain unchanged. |
| VFS to filesystem driver | Filesystem v1 defines mount, unmount, enumerate, lookup, read, create, write, flush, and create-directory. | The v2 envelope, mount binding, local directory mapping, enumeration, lookup, range read, create-directory/file, write, resize, field operations, and OOFS journal transactions are implemented. VFS v5 begins/commits/aborts sender/mount-bound transactions and forwards their driver IDs for Set, WriteRange, and Resize. OOFS persists VFS-computed save fingerprints and outcomes in its receipt tree in the same journal commit as transaction results. Transactional namespace operations, one revision advance per changed object, arbitrary 64-bit file sizes, and full integration remain. Writable native mounts require explicit v2 confirmation. EROFS stays on v1. |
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

### VFS object protocol v5 envelope

Object protocol v5 has a 16 KiB maximum frame and 12 KiB range data limit.
Request fields, in order, are version u8, request ID u32, opcode u8, reply
endpoint ID u32, opaque transaction token u64, payload length u16, then bounded
payload. Replies remain version u8, request ID u32, status u8, payload length
u16, then payload. All integers are little-endian. Reject mismatched lengths,
unknown operations, and invalid field combinations. Existing folder v3 and
file v1 codecs retain their current limits. V5 replaces the v4 request layout;
v4 frames are rejected by the version check. The envelope operation tags and
common status values are specified below. Payloads implemented by the
prototype are specified in the next section; unsupported operations remain
reserved in the envelope.

The envelope codec assigns operation byte values in the order shown below.
Operation-specific payloads and VFS dispatch are implemented for Lookup, List,
CreateDirectory, CreateFile, Open, Describe, ReadRange, WriteRange, Resize,
Move, Remove, Close, and CloseList. Native mutations route through filesystem
v2; EROFS reads retain their v1 compatibility path. Remove deletes files and
empty directories as one journaled update. File extent and allocation bitmap
records are released in that same plan; a plan exceeding the journal budget is
rejected intact. Nonempty directories are rejected. Get, Set, Patch, and
transaction operations remain unsupported or incomplete.

Host fault tests interrupt Remove before and after the journal commit marker.
Before the marker, remount retains the complete old file and its data. After a
possibly durable marker, remount replays the deletion and exposes no directory
entry or allocated extents.

Move and Remove use namespace names rather than exposing driver-local object
IDs. Remove uses the existing component payload: parent global folder ID u32,
component length u8, and component bytes. Move uses source parent global folder
ID u32, source component length u8 and bytes, destination parent global folder
ID u32, destination component length u8 and bytes. The VFS resolves both
parents through its current mount table, then translates the request to local
object IDs. Both names use the existing 1–31 byte component validation.

The filesystem v2 Move request places the source parent, object ID, and
expected object revision in the common header. Its payload is source-name
length u8 and bytes, destination parent ID u64, destination-name length u8 and
bytes. VFS looks up the source to obtain its local object ID and current
revision. OOFS validates both directory parents, rejects destination conflicts
and directory cycles, and journals the object-parent update with removal and
insertion of directory index entries. VFS stages folder-tree reparenting and
publishes it only after the driver confirms the durable move. Cross-volume
moves and moves that carry a mounted subtree are rejected. Full object and
directory index leaves now split with parent propagation, and full internal
roots grow by one level. New index pages are reserved in existing bitmap
groups; tree pages, bitmap updates, object state, and catalog roots share the
same journal plan. A split that exceeds the 14-image budget is rejected intact.
Index-page allocation currently requires an already indexed bitmap group with
free space; lazy creation of a group during index growth remains future work.

Remove takes the source parent, object ID, and expected revision in the
filesystem v2 header and the component name as a component payload. OOFS checks
that a directory is empty, and for files stages all extent and bitmap releases
alongside deletion of the object and parent index entries. The entire change is
one journal commit, or it is rejected intact when metadata exceeds the journal
budget. VFS stages the corresponding folder-tree removal and invalidates open
tokens after a confirmed commit. Nonempty directories return
`DirectoryNotEmpty`.

| Value | Operation |
|---:|---|
| 1–8 | Lookup, List, CreateDirectory, CreateFile, Open, Describe, Get, ReadRange |
| 9–14 | Set, Patch, WriteRange, Resize, Move, Remove |
| 15–19 | Begin, Commit, Abort, QuerySave, Sync |
| 20–21 | Mount, Unmount |
| 22 | Close file token |
| 23 | CloseList cursor |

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
replies with open token u64, file size u64, and current revision u64. Legacy
read-only filesystems report revision zero. Only regular files can be opened.
CreateDirectory replies with the new global folder ID u32.

Describe and Close use an open-token payload containing token u64. Describe
replies with size u64, current revision u64, VFS-scoped file identity u64, and
mount instance u64. The file identity is stable for that object during one VFS
lifetime; the mount instance distinguishes routes and remounts. Writable clients
send the revision as `expected_revision` with WriteRange and Resize. Successful
mutations reply with the new revision u64 and size u64; clients use those
values for their next mutation. A conflict leaves the descriptor revision
unchanged, so the client can Describe and decide whether to retry. ReadRange
uses token u64, offset u64, and requested length u32. Requested length is
1–12 KiB. The reply contains bytes only and may be shorter at end of file.
The v1 adapter reads in chunks of at most 45 bytes and rejects offsets that
cannot be represented by v1. Close returns an empty success reply and
invalidates the token. Tokens are bound to the
verified sender process and current mount folder, service, and instance. A
different sender or an unknown token returns `kStaleToken`; an unmounted or
replaced route returns `kInvalidMount`. The VFS holds 32 tokens and returns
`kTableFull` when all slots are occupied. `Get` remains unsupported until the
filesystem driver exposes typed field reads.

The libc `fstat` projection uses the VFS file identity as `st_ino`, the mount
instance as `st_dev`, and exposes regular-file type, link count 1, byte size,
and the OOOS `st_revision` extension. `stat` currently accepts regular files.
Ownership and timestamps are not available. These fixed-width fields provide a
source-level basis for later Windows `_stat64` and handle-information adapters;
they do not claim binary compatibility with a Windows CRT structure.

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
Directory identities are global folder IDs. V2-backed files receive their
opaque VFS identity; legacy files may report zero. A continuation token is bound to the trusted
sender, folder, and mount service/instance. Tokens from another sender, an
unknown slot, or a changed mount return `kStaleToken`. The prototype holds 16
active listing cursors and reports `kTableFull` when exhausted.
`CloseList` accepts a cursor token and releases an unfinished listing after
checking the verified sender, so closing a userspace iterator does not retain
a VFS slot until process exit.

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
  oo.permissions {read:[1], write:[2], execute:[1]} managed
  oo.children   {"atlas":42, "notes":55}    indexed

Document 42   revision 7   parent 9   name "atlas"
  oo.kind       "Document"                  immutable
  oo.owner      <8-byte little-endian user ID> immutable
  oo.permissions {read:[1], write:[2], execute:[]} managed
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
fields. Every object kind stores access policy in its own `oo.permissions`
field. Its value is a map with exactly three keys, `read`, `write`, and
`execute`; each value is a list of configured permission-token u32 IDs. An
empty list denies that operation. Missing `oo.permissions` means the configured
weakest token grants all three operations, preserving the selected bootstrap
default. A present malformed map or unknown token makes the object invalid and
must fail closed. VFS evaluates the field against both the trusted user and
process token snapshots. Directory EXECUTE controls traversal, while listing
also requires READ. Never execute methods stored on media.

Every OOFS v2 object created through VFS also stores `oo.owner` as exactly
eight little-endian bytes containing the creator's kernel-authenticated user
ID. VFS supplies this ID from the private process credential snapshot in the
same create request, and OOFS persists it in the object metadata map as part
of the journaled creation. Legacy records without `oo.owner` are treated as
owned by bootstrap user ID 1. VFS exposes a dedicated revision-checked
SetPermissions operation: the owner or a process whose user and process token
sets both satisfy the strongest configured token may change `oo.permissions`.
Ordinary Set cannot alter either managed field. Changing the owner is not
supported by this operation.

The permission contract belongs to the logical VFS object and is independent
of the backing filesystem. Each filesystem adapter must keep the metadata
associated with that object and expose it through the filesystem protocol.
OOFS stores common small metadata inline in the object record and updates it
atomically with that record. The implemented v2 descriptor is specified below.
VFS v4 loads `oo.owner` and `oo.permissions` from OOFS v2, checks both trusted
user and process token snapshots against concrete object grants, and permits
the owner or strongest-token superuser to update grants through a dedicated
operation. Missing permission metadata uses the weakest-token default, while
malformed metadata fails closed. Directory
permissions are checked for the requested directory and each VFS ancestor;
listing additionally requires READ on the listed directory. EROFS and v1
mounts still use the default grant because their current protocols do not
expose object metadata. The disk libc smoke contains an owner-authorized grant
change, a denied read, restoration of the weakest-token grant, and cleanup.
The current `demo-check` times out before it reports process completion, so
this runtime path is not yet verified. Host tests verify owner persistence and
that ordinary Set cannot modify the managed permission field.

### Variable-size object metadata

The current 48-byte object value is a fixed-width index record, not a
fundamental object-size limit. Keep the B+ tree value fixed and make it a
descriptor for the logical object's metadata:

| Offset | Width | Meaning |
|---:|---:|---|
| 0 | 1 | Kind: directory 1, file 2 |
| 1 | 1 | Flags, initially zero |
| 2 | 6 | Reserved, zero |
| 8 | 8 | Revision |
| 16 | 8 | Parent object ID |
| 24 | 8 | File content size; zero for directories |
| 32 | 8 | Serialized metadata byte length |
| 40 | 1 | Inline metadata length: encoded length if ≤32, otherwise zero |
| 41 | 32 | Inline metadata bytes, zero padded |
| 73 | 7 | Reserved, zero |

The value is 80 bytes. The metadata is one generic serialized `Value` map,
including `oo.permissions`, kind-specific fields, and future object metadata.
When its encoded length is at most 32 bytes, store it inline. When larger,
store the full serialized value in copy-on-write extents. Use the same extent
tree with a separate stream-ID namespace: ordinary object IDs identify file
contents, and the high-bit form `object_id | (1 << 63)` identifies that
object's metadata stream. Persistent object IDs must therefore remain below
`2^63`. The descriptor's metadata length determines the stream length; reject
gaps, overlap, malformed values, and arithmetic overflow on read.

This removes a fixed record-size cap on logical metadata while keeping B+ tree
pages bounded. Actual size is limited by the serialized-value format, volume
space, and journal admission for the extent and allocation-index changes. A
metadata update writes replacement payload
blocks and flushes them first, then journals the new descriptor, extent index,
and allocation bitmap together. Reclaim old metadata extents only after the
new descriptor is durable. Metadata exceeding the generic serialized-value
u32 payload limit or available volume space is rejected explicitly. File
contents remain a distinct stream and are not embedded in the metadata map.

This is an intentional incompatible on-disk change. OOFS runtime tools and
drivers now accept v2 only; v1 is deprecated and has no runtime compatibility
path. Existing v1 volumes must be recreated or exported before use with v2.
There is no planned v1 runtime reader or migration utility. Existing v1 media
must be exported by an external tool or recreated before using v2. Existing
v1 readers reject v2 images.

Use a B+ tree keyed by local object ID, a directory index keyed by parent and
component, and the extent index for large metadata and file-content streams.
Inline field values up to 128 bytes inside the serialized metadata map. Store
larger byte ranges outside the dictionary so a title edit does not rewrite
file content. Derive size from logical content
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

Values are unsigned little-endian. VFS forwards bytes unchanged. The mount
parameter decoder and mount table check a nonempty range and overflow; VFS
uses kernel-issued device identity to reject overlapping writable ranges even
through service aliases. OOFS verifies the block-service endpoint owner and
the device's geometry before mounting. An endpoint number alone grants no
device authority. Partition-table discovery is outside this format.

## Volume layout and small redo journal

Filesystem block size is 4096 bytes. The proposed fixed journal is 64 KiB and
has an explicit per-transaction cap of 14 replacement metadata blocks:

| Volume-relative blocks | Purpose |
|---|---|
| 0 and 1 | Matching fixed geometry superblocks with volume identity, version, feature bits, and root-catalog location |
| 2 | Journal header with sequence, count, and home-block list |
| 3–16 | Up to 14 replacement metadata block images |
| 17 | Commit marker bound to journal sequence |
| 18 | Fixed root catalog containing current B+ tree roots and allocation/receipt roots |
| 19 onward | Object/directory roots, fixed receipt pages at 21–23, then allocation bitmap, indexes, and extents |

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
image alive until the plan is reset. `OofsJournalStore` now writes journal
images and headers in order, flushes the commit marker before installing home
blocks, and replays committed images idempotently during recovery. Failures
after the marker may be durable return `kOutcomeUnknown` and require recovery.

### On-disk encoding v2

All integers are little-endian. Every block and record has an explicit byte
layout; C++ structure layout is never written directly. Unknown nonzero
reserved fields, out-of-range pointers, duplicate keys, and malformed page
counts are rejected. Checksums remain deferred.

Superblocks 0 and 1 are identical immutable geometry anchors. Each begins with
these fields; all remaining bytes through byte 4095 are zero:

| Offset | Width | Field |
|---:|---:|---|
| 0 | 8 | Magic bytes `OOFSv2` followed by two zero bytes |
| 8 | 4 | Format version, 2 |
| 12 | 4 | Filesystem block bytes, 4096 |
| 16 | 8 | Volume block count |
| 24 | 16 | Volume UUID bytes |
| 40 | 8 | Format generation, initially 1 |
| 48 | 8 | Feature bits; exactly zero in format v2 |
| 56 | 8 | Root catalog block, exactly 18 in v2 |
| 64 | 8 | Root object ID, exactly 1 in v2 |
| 72 | 8 | Reserved, zero |

Both copies must validate and match byte-for-byte in their defined fields.
The fixed root catalog at block 18 starts with magic `OORC`, version u16,
header bytes u16, and catalog generation u64 at offsets 0, 4, 6, and 8. The
rest of its 4096-byte block is a sequence of u64 block numbers at offsets 16,
24, 32, 40, 48, and 56: object tree root, directory tree root, extent tree
root, field-index root, allocation-bitmap root, and receipt-index root. Zero
means the optional tree is empty; the object and directory roots are required
for a formatted volume. Header bytes is 64 and bytes 64–4095 are zero.
The root catalog generation is monotonic and must not wrap. The root catalog is
a journal home block, so root splits do not require rewriting either geometry
anchor.

The mount parameter's first block and block count use the device's logical
block units. On mount, query block geometry and accept only logical block
sizes that divide 4096; require the first block and count to align to
`4096 / device_block_bytes`, then convert to volume-relative 4 KiB blocks with
checked arithmetic. The converted count must equal the superblock count.

Journal block 2 is a 4096-byte header. It contains magic `OOJH` at 0, version
u16 at 4, image count u16 at 6, sequence u64 at 8, then `count` home-block
u64s beginning at 16. The count is 1–14 for a committed journal, home blocks
are unique and in `[18, volume_block_count)`, and the rest of the block is
zero. Block 17 is clear only when all bytes are zero. A committed marker has
magic `OOJC`, version u16, zero reserved u16, and the same sequence u64 at
offsets 0, 4, 6, and 8; remaining bytes are zero. Metadata image `i` is in
journal block `3+i` and replaces home block `i` in the header.

The read-only driver builds an in-memory overlay from a structurally valid
committed journal and reads matching home blocks from the journal images. The
writer replays committed images to home blocks, flushes, then clears the marker
and flushes again. A malformed or ambiguous journal rejects writable recovery.
The journal admission helper's reserved range continues to protect blocks
0–17; block 18 root-catalog updates count toward the 14-image limit.

`module/oofs_disk_format.cpp` implements bounded decoders for the superblock
pair, root catalog, journal overlay map, object values, directory keys, extent
records, bitmap blocks, and v2 B+ tree page-local invariants. `tools/oofs.cpp`
formats a zeroed volume with the root object, empty directory index, and an
initial bitmap tree. `format` seeds group zero; `format-eager` initializes all
groups. Its checker walks object, directory, extent, and
bitmap B+ tree graphs, checks leaf links and separators, validates namespace
parentage and extent coverage/non-overlap, and reads a structurally valid
committed journal through a read-only metadata overlay. For every nonempty
object metadata value, it reconstructs inline or extent-backed bytes and uses
the shared core decoder to require a serialized map. It does not replay a
journal into the image.

`module/oofs_readonly.cpp` implements a fixed-memory, callback-backed reader.
The caller supplies block geometry, a partition range, and a synchronous
device-block read callback. Mount checks the superblock pair, journal marker,
root catalog, bitmap root page when present, and root object. Metadata reads
apply a structurally validated committed journal overlay without writing to
the device. The reader supports object lookup, paged directory enumeration,
and bounded file range reads through the extent tree. The callback boundary
leaves endpoint ownership and VFS caller authorization to the ring-3 service
adapter.

### B+ tree pages and keys

Blocks 19 and above hold fixed-size B+ tree pages. A page header is 40 bytes:

| Offset | Width | Field |
|---:|---:|---|
| 0 | 4 | Magic `OOBT` |
| 4 | 2 | Page version, 1 |
| 6 | 1 | Tree kind: object 1, directory 2, extent 3, field 4, bitmap 5, receipt 6 |
| 7 | 1 | Level; zero is a leaf |
| 8 | 2 | Entry count |
| 10 | 2 | Key bytes for this tree kind |
| 12 | 2 | Leaf value bytes; zero for internal pages |
| 14 | 2 | Reserved, zero |
| 16 | 8 | Page generation; no greater than catalog generation |
| 24 | 8 | Right sibling block for leaves, zero for internal pages |
| 32 | 8 | First child for internal pages, zero for leaves |

Leaf records follow at byte 40 as packed `key || value` pairs. Internal pages
store a first child in the header, then packed `separator-key || right-child`
pairs (`key || u64 block number`). Each internal key is the first key in its
right child. Keys are strictly ordered. All page pointers stay within the
volume and point to the same tree kind. Entry count must fit the page exactly;
unused bytes at the end are zero. Leaf sibling links point to the next leaf in
strict key order and are zero only at the final leaf. Traversal is bounded by
the volume block count; cycles and repeated child pointers are invalid. A
nonoptional empty tree uses a zero-entry root leaf with no sibling; non-root
leaves are never empty. The optional extent tree may instead use a zero root
pointer when empty. Deletion may leave nonempty pages sparse and does not redistribute
entries. Empty leaves are unlinked, and unary internal roots collapse until
the root is a leaf or has multiple children. An empty extent tree uses a zero
root pointer. Extent writes split a full leaf and propagate its first-right-key
separator up the recorded search path. A full internal page is split around a
promoted separator; a full root grows by one level. New pages and every changed
ancestor are part of the same redo-journal plan as bitmap and object changes.
The 14-image admission limit still applies, and a split that cannot fit is
rejected before commit.

The first tree shapes are:

| Tree | Key | Leaf value |
|---|---|---|
| Object | object ID u64, numeric order | 80-byte descriptor: kind/flags, revision, parent, content size, metadata size, 32 inline metadata bytes |
| Directory | parent ID u64, name length u8, name area 31 bytes | child object ID u64; compare parent numerically, then component bytes lexicographically with shorter prefix first |
| Extent | object ID u64 then logical byte offset u64, numeric tuple order | physical start block u64, block count u32, valid bytes in final block u32 |
| Bitmap index | allocation group index u64, numeric order | bitmap block address u64 |
| Receipt | opaque SaveID, 16 bytes compared bytewise | 16-byte VFS fingerprint, outcome u8, sequence u64 |

An allocation bitmap block begins with `OOBM`, version u16, header size u16
(16), and group index u64. The remaining 4080 bytes contain 32,640 bits in
little-endian bit order. Bit 1 means allocated. A bit at group `g`, offset `i`
represents volume block `g * 32640 + i`. Groups without an index entry are
free. Blocks 0–23 are fixed metadata and marked allocated in group zero.
Every bitmap and bitmap-index page is also marked allocated, along with each
object, directory, extent, and payload block in use. The
bitmap index uses the normal B+ tree page rules, including internal nodes and
leaf links. A transaction journals changed bitmap blocks and changed bitmap
index pages with the object metadata they protect.

Directory names are exact stored component bytes, 1–31 bytes, with zero
padding after the name. Object kind is directory 1 or file 2. Root object 1 is
a directory with parent 0 and size 0; every other object's parent resolves to
a directory record. Directory size and all reserved object bytes are zero.
File extents cover the
logical range `[0, logical_size)` without gaps or overlap. An extent's logical
byte span is `(block_count - 1) * 4096 + valid_bytes_in_final_block`; the valid
byte count is 1–4096 and is 4096 except on the final extent when the file ends
partway through its last block. Physical extents may not overlap metadata or
each other. Empty files have no extents. Extent payload blocks are raw bytes;
the last partial block's unused tail is zero. The extent key's logical offset
plus its byte span must not overflow u64.

The field tree remains reserved and its root must be zero. The receipt tree
stores up to 128 entries keyed by the opaque 16-byte SaveID. Its value is the
16-byte VFS-computed staged-request fingerprint, an outcome byte (`1` committed,
`2` aborted), and a monotonically increasing u64 retention sequence. SaveIDs
are ordered bytewise; retention is by sequence, so key order does not affect
which entry is evicted. Formatter blocks 21 and 22 are the receipt leaves and
block 23 is their internal root when the entries need two leaves. These pages
are reserved from the allocation bitmap. The tree holds at most 98 entries in
one leaf and splits across two leaves for 99–128 entries. A commit rewrites
the catalog and receipt pages with the associated transaction metadata in one
redo-journal group. The 14-image limit still applies. A volume whose receipt
root is zero can be read, but cannot begin a transaction that needs durable
receipt tracking.

`ReadMetadata` returns inline metadata or follows
the high-bit extent stream. `SetMetadata` validates a serialized Value map and
replaces it copy-on-write, journaling descriptor, extent-index, and bitmap
updates together. Remove journals the object, directory entry, all file-data
and external-metadata extent leaves, changed ancestors, predecessor sibling
links, and allocation bitmap changes together. Empty leaves are unlinked and
freed, changed subtree minimum keys propagate through their ancestors, and
unary roots collapse. Nonempty leaves may remain sparse. The complete mutation
is rejected before commit if its distinct metadata images exceed the 14-image
journal limit. The bounded
read-only path validates the bitmap root page, while writable allocation
validates bitmap records before using their bits. Internal-node key sizes
match their tree kind. A root pointer of zero means empty only for optional
trees.

For v2 Enumerate, the driver descends to the first directory key for the
parent and walks its leaf chain. The request offset is the zero-based ordinal
among that parent's entries; the reply cursor is the ordinal after the last
returned item. This keeps the filesystem protocol independent of physical
page addresses and lets VFS hold a bounded opaque continuation token.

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
request at a time. OOFS probes flush support before exposing a writable mount;
an unsupported or failed probe rejects the mount. This establishes protocol
support only. It does not prove that a device or its cache stack honors ordered
stable writes or atomic marker transitions. One 4 KiB OOFS block fits eight
512-byte sectors or one 4 KiB sector. Split as required by block limits and
never assume split writes are atomic. Timeout recovery, partition fencing, and
device-level durability qualification remain unimplemented.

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

The current OOFS volume stages journal metadata images in a dynamic overlay.
Subsequent mutations read the overlay, while the underlying device remains on
the old view. `Abort` discards it; `Commit` merges distinct home blocks and
publishes them in one journal commit. The service implements Begin, object and
name-miss Expect, Commit, and Abort, and fences reads and unrelated writes while
a transaction is active. VFS v5 exposes sender/mount-bound Begin, Commit, and
Abort, and routes Set, WriteRange, and Resize through the driver transaction
ID. VFS computes a deterministic 128-bit non-cryptographic fingerprint over
the ordered successful staged mutation frames and sends it with Commit and
Abort. QuerySave returns the fingerprint and committed/aborted outcome.
Receipt lookup uses the persistent receipt tree. The volume loads the bounded
tree for admission and eviction, and QuerySave searches the on-disk B+ tree.
The receipt catalog and pages are journaled alongside the transaction's object
changes or the abort outcome, so a remount sees the same fingerprint and
outcome after recovery. VFS uses the staged view for permission checks, rejects
unsupported transactional namespace mutations, and invalidates mount file tokens after
Abort. Host volume tests
cover staged metadata and Move, abort, remount, and failures at each journal
flush boundary; VFS transaction service integration still needs direct
end-to-end coverage.

- One publishing transaction per volume. Optional batches have a defined
  order and share one durability barrier; never split one save across commits.
- Reserve conflicting names and guard mount topology during publication.
  Block affected reads or serve the prior complete view. Invalidate parent
  listings before releasing waiters. Unrelated volumes can progress.
- Reject move cycles under serialization. Do not move/remove mount points or
  their ancestors. Enumeration cursors carry parent revision and last key;
  restart on revision change.
- Keep the 128 newest durable save receipts per volume, evicting the oldest.
  The persistent bounded receipt tree rejects duplicate retained IDs and
  supports QuerySave across remount. Identical retries return the saved
  fingerprint and outcome; conflicting reuse is rejected. After uncertain reply recover
  and query.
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
