# Filesystem Service Protocol (prototype)

Status: versions 1 and 2 define the message boundary between the ring-3 VFS and one
ring-3 process for each filesystem type. The VFS owns global folder IDs and
mount points. A filesystem service owns format-specific state for each mount
instance. Filesystem v2 Get/Set are implemented for OOFS and are reachable
through VFS v5 sender-bound file tokens. The OOFS service supports journaled
transactions; VFS exposes Begin/Commit/Abort and routes Set, WriteRange, and
Resize with sender/mount-bound tokens. VFS supplies staged-request fingerprints
and QuerySave replies include the saved fingerprint and outcome. Durable
receipt persistence, transactional namespace operations, and direct VFS
transaction integration coverage remain incomplete.

Each operation is one request and one reply on the filesystem service's public
endpoint. The requester creates a reply endpoint and includes its ID in the
request. The service verifies that the reply endpoint belongs to the request
sender before replying. Messages are explicitly encoded; native C++ structure
layout is never used on the wire.

## Limits and request format

- Protocol version: `kFilesystemProtocolVersion` = 1.
- Request header: 28 bytes.
- Maximum relative path: 44 bytes.
- Maximum component name: 31 bytes.
- Maximum mount parameters: 48 opaque bytes.
- Maximum read or write chunk: 45 bytes.
- Maximum request size: 196 bytes.
- All multi-byte fields are unsigned little-endian integers.

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | version |
| 1 | 4 | request ID |
| 5 | 1 | operation |
| 6 | 4 | VFS mount-instance ID |
| 10 | 4 | filesystem-local object ID |
| 14 | 4 | offset, or enumeration cursor |
| 18 | 4 | reply endpoint ID |
| 22 | 1 | relative path length |
| 23 | 1 | name length |
| 24 | 1 | mount parameter length |
| 25 | 1 | data length |
| 26 | 2 | maximum result length |
| 28 | variable | path, name, parameters, and data in that order |

The payload fields are concatenated in header order. Their lengths must exactly
match the request size. `path` is relative to the mount root and has no leading
slash. For lookup and create operations it names the parent directory; `name`
is the final component. An empty path means the mount root. Nonempty paths are
normalized relative paths: they have no leading, trailing, or repeated slash,
empty, dot, or dot-dot components, control bytes, or backslashes. Names are
one component and follow the same restrictions.

## Operations

| Value | Operation | Request meaning |
|---:|---|---|
| 1 | `kMount` | Attach the VFS-assigned mount instance with opaque parameters. |
| 2 | `kUnmount` | Release one mount instance. |
| 3 | `kEnumerate` | Return one child of `path` at cursor `offset`; advance the cursor in the reply. |
| 4 | `kLookup` | Find `name` in `path`; return a filesystem-local file ID, size, and `kFile` entry type. |
| 5 | `kRead` | Read at most `maximum_result_length` bytes from `object` at `offset`. |
| 6 | `kCreate` | Create an empty file named `name` in `path`. |
| 7 | `kWrite` | Write the data bytes to `object` at `offset`. |
| 8 | `kFlush` | Flush one file (`object`) or the whole mount when object is zero. |
| 9 | `kCreateDirectory` | Create directory `name` in `path`; VFS then assigns its global folder ID. |

The VFS sends `kMount` before using a mount instance and `kUnmount` when the
mount is removed. A service may support multiple instances at once. Instance
IDs are assigned by the VFS and are unique for the lifetime of its mount
table. The service must reject requests for unknown instances.

`kEnumerate` returns one entry per reply. A successful reply names a directory
or file and gives a cursor strictly greater than the request cursor. The VFS
repeats until the service returns `kEnd`. This bounds each response and lets
the VFS recursively populate its global folder tree. A file entry also carries
its filesystem-local object ID and total byte length.

`kLookup` and `kCreate` return a filesystem-local file object ID. Lookup also
returns `entry_type = kFile` and echoes the requested name. Reads and writes
use that ID together with the mount-instance ID, so object IDs from two mounts
cannot collide. Read and write are chunked. A successful read returns
the requested offset, current total file length, and zero to 45 data bytes; a
successful write returns the new total file length. A read beyond end returns
an empty successful chunk.

`kCreateDirectory` returns a filesystem-local directory object ID. VFS assigns
the global folder ID and retains the association for later operations.

`FilesystemStatus` values:

| Value | Name | Meaning |
|---:|---|---|
| 0 | `kOk` | Operation succeeded. |
| 1 | `kEnd` | Directory enumeration is complete. |
| 2 | `kInvalidRequest` | Fields are invalid for the operation. |
| 3 | `kNotFound` | Mount, directory, or file was not found. |
| 4 | `kAlreadyExists` | The requested entry already exists. |
| 5 | `kReadOnly` | The operation would modify a read-only filesystem. |
| 6 | `kNoSpace` | The filesystem has no room for the operation. |
| 7 | `kIoError` | The driver could not complete the operation. |
| 8 | `kPermissionDenied` | The caller is not authorized for the operation. |

## Reply format

The reply header is 22 bytes, followed by the entry name and then data:

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | version |
| 1 | 4 | request ID copied from the request |
| 5 | 1 | `FilesystemStatus` |
| 6 | 4 | filesystem-local object ID |
| 10 | 4 | total file length |
| 14 | 4 | next enumeration cursor |
| 18 | 1 | entry type (`kNone`, `kDirectory`, or `kFile`) |
| 19 | 1 | name length |
| 20 | 1 | data length |
| 21 | 1 | reserved, must be zero |
| 22 | variable | entry name followed by data |

`kOk` carries operation results. `kEnd` ends directory enumeration and has no
entry name or data. Other statuses also have no name or data. The codec rejects
unknown versions, operations, statuses, entry types, invalid field
combinations, nonzero reserved bytes, and lengths that do not exactly match
the encoded payload.

## Current scope

The ring-3 EROFS service consumes mount, unmount, enumerate, lookup, read,
create, write, flush, and create-directory requests only from the
kernel-selected VFS process. Direct callers receive `kPermissionDenied`. Its
boot-image mount accepts empty mount parameters and stages images up to 8 MiB
in its process address space. It returns `kReadOnly` for create, write, and
create-directory; flush succeeds because there is no dirty state. The QEMU ABI smoke client
verifies that a direct mount request is denied, then mounts embedded EROFS
through VFS and verifies a complete path-based read.

The ring-3 VFS calls `kMount` and recursively calls `kEnumerate` when a folder
mount request selects a filesystem endpoint. It stages directory entries in a
copy of its global folder tree and publishes that copy only after enumeration
succeeds. File entries and object IDs remain in the filesystem service. For a
path-based client read, VFS derives a mount-relative directory path and calls
`kLookup` then `kRead`. The QEMU smoke mounts embedded EROFS and verifies a
complete path-based read through VFS.

## Filesystem protocol v2 envelope

Version 2 is the native object interface for OOFS. Version 1 remains unchanged
for EROFS and compatibility mounts. The first byte selects the version. Both
versions use explicit little-endian encoding, verify that the reply endpoint
belongs to the request sender, and keep local object IDs inside VFS/driver
traffic. V2 uses 64-bit filesystem-local object IDs, revisions, offsets,
logical sizes, cursors, and transaction IDs. It does not expose those IDs to
applications.

Request and reply frames are limited to 16 KiB. A byte-range operation is
limited to 12 KiB per request. Payloads are borrowed byte views in the codec;
field-value payloads use the shared allocator-backed `core` value encoding.
The common envelope codec checks version, operation/status range, endpoint and
mount IDs, exact frame length, and payload bounds. Operation-specific codecs
must validate required and forbidden common fields and payload structure.

V2 Enumerate reply payloads begin with an entry count u16. Each entry then
contains type u8, name length u8, local object ID u64, revision u64, logical
size u64, and the name bytes. Names use the same 1–31 byte component rules as
other v2 namespace operations. IDs and revisions must be nonzero. Pages carry
at most 128 entries and fit within the 16 KiB v2 frame limit. The shared codec
returns borrowed name views into the reply payload.

The 56-byte request header is:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | version, value 2 |
| 1 | 4 | downstream request ID |
| 5 | 1 | operation |
| 6 | 4 | VFS mount-instance ID |
| 10 | 4 | VFS reply endpoint ID |
| 14 | 8 | filesystem-local object ID, or zero when unused |
| 22 | 8 | filesystem-local parent ID, or zero when unused |
| 30 | 8 | expected revision, or zero when unused |
| 38 | 8 | byte offset, or zero when unused |
| 46 | 8 | driver transaction ID, or zero when unused |
| 54 | 2 | payload length |
| 56 | variable | operation payload |

The 49-byte reply header is:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | version, value 2 |
| 1 | 4 | request ID copied from request |
| 5 | 1 | status |
| 6 | 8 | filesystem-local object ID, or zero when unused |
| 14 | 8 | transaction ID, or zero when unused |
| 22 | 8 | current/new object revision, or zero when unused |
| 30 | 8 | logical object size, or zero when unused |
| 38 | 8 | next enumeration cursor, or zero when unused |
| 46 | 1 | entry type: none, directory, or file |
| 47 | 2 | payload length |
| 49 | variable | operation result payload |

Operation byte assignments are Mount 1, Unmount 2, Enumerate 3, Lookup 4,
ReadRange 5, CreateFile 6, CreateDirectory 7, Get 8, Set 9, Patch 10,
WriteRange 11, Resize 12, Move 13, Remove 14, Begin 15, Expect 16, Commit 17,
Abort 18, QuerySave 19, Sync 20, and SetPermissions 21. Status bytes are Ok 0, End 1,
InvalidRequest 2, NotFound 3, AlreadyExists 4, ReadOnly 5, NoSpace 6,
Conflict 7, Unsupported 8, IoError 9, PermissionDenied 10,
TransactionTooLarge 11, OutcomeUnknown 12, InvalidMount 13, and TableFull 14.

The first operation payload codecs are defined as follows:

- `Get` payload: field-name length u16 followed by 1–16,326 field-name bytes.
  The successful reply payload is one complete core-serialized `Value`; the
  reply revision is the revision from which it was read.
- `Set` payload: field-name length u16, field-name bytes, then one complete
  core-serialized `Value`. The request carries target object ID, expected
  revision, and optional transaction ID in the common header.
- `SetPermissions` uses the same payload shape as `Set`, but accepts only the
  managed `oo.permissions` field. VFS authorizes the object owner or a caller
  whose user and process snapshots both satisfy the configured strongest
  token. The target revision remains mandatory. Ordinary Set cannot change
  managed fields.
- `Patch` payload: one complete core-serialized `Map` value whose entries are
  the fields to change. The request carries target object ID, expected
  revision, and optional transaction ID in the common header.

Namespace and range payloads are also encoded:

- `Lookup` uses component length u8 followed by one byte-exact component of
  1–31 bytes. `CreateFile` and `CreateDirectory` use that component followed
  by an owner user ID u64. Components reject slash, backslash, control bytes,
  `.` and `..`. Their parent is in the `parent_id` header field. VFS takes the
  owner ID from the kernel-issued credential snapshot, never from the
  application request.
- `Enumerate` carries maximum entry count u16, from 1 through 128. The parent
  and cursor are in `parent_id` and `offset`.
- `ReadRange` carries requested length u32, from 1 through 12 KiB. Object and
  byte offset are in the common header. `WriteRange` carries 1–12 KiB of raw
  bytes in its payload with object and offset in the header.
- `Resize` carries the requested logical size u64.
- `Move` carries source component length u8 and bytes, destination parent ID
  u64, destination component length u8, and new component bytes. Source parent,
  object ID, and expected object revision are in the common header.
- `Begin` and `QuerySave` carry the client-generated save ID as 16 opaque
  bytes. Begin has no transaction ID; its successful reply returns the
  transaction ID. Commit and Abort carry the VFS-computed 16-byte staged
  request fingerprint and identify the transaction in the common header.
  QuerySave replies with that fingerprint followed by one outcome byte:
  `kCommitted` (1) or `kAborted` (2). A missing receipt returns
  `OutcomeUnknown`.
- `Expect` carries no payload for an existing object; object ID and expected
  revision are in the header. The expected revision must be nonzero. To expect
  a name to remain absent, object ID is zero, parent ID identifies the
  directory, expected revision is the parent's revision, and the component
  payload names the absent entry. Commit rechecks both the parent revision and
  the absence of that name.
- OOFS `Mount` carries its 20-byte block selector and range: block-service
  endpoint u32, first logical block u64, logical block count u64. The codec
  rejects zero endpoint/count and range overflow; the driver still verifies
  device authority and partition bounds. OOFS also requires a successful
  block Flush before mounting a writable volume; unsupported or failed Flush
  rejects the mount. This checks protocol support, not the physical device's
  ordering or power-loss guarantees. VFS rejects overlapping writable v2
  ranges using the kernel-issued device identity, including ranges supplied
  through aliases of one block endpoint. Adjacent ranges are valid. Unmount
  and Sync carry no payload.
- `Remove` carries one component payload: name length u8 and name bytes. Target
  object ID, source parent ID, and expected object revision are in the common
  header. The filesystem service rechecks the parent/name/object/revision
  tuple before deleting the directory index and object record atomically.

The request validator enforces header/payload combinations. Unused object,
parent, revision, offset, and transaction fields are zero. Lookup uses a zero
expected revision. CreateFile and CreateDirectory accept zero when the caller
does not supply a parent revision; a nonzero value remains available for an
expected parent revision. The current OOFS driver serializes create operations
and rechecks name absence, but does not yet enforce that optional parent
revision. Write and resize mutations require a nonzero expected object revision.
Begin, Commit, Abort, Expect, and QuerySave use the transaction/save fields
described above; component and value payloads are not accepted under unrelated
opcodes. Drivers repeat validation at their trust boundary and then apply mount
policy.

The v2 codec checks the outer TLV type and length for these value payloads.
Drivers still perform full bounded deserialization and enforce `oo.` managed
field rules. SetPermissions is admitted only from the trusted VFS peer and
updates only `oo.permissions`. Set/Patch payloads fit within the 16 KiB frame
limit; larger byte
fields use WriteRange. Save-ID, empty, and OOFS mount-parameter helpers are
also encoded. The codec supplies framing and payload validation. The OOFS
service now stages a single transaction per volume, checks object revisions and
name misses, supports Abort, and commits a merged metadata plan. VFS computes a
fingerprint over successful staged mutation frames and includes it with Commit
or Abort. OOFS persists that fingerprint and the outcome in a bounded receipt
B+ tree as part of the same redo-journal group. QuerySave returns the stored
fingerprint/outcome after remount; retained duplicate SaveIDs are rejected and
the oldest of 128 receipts is evicted. The libc wrapper exposes this as
`QueryObjectSave(folder, save_id, fingerprint, outcome)` and validates the
reply size and outcome before returning it. An unknown save maps to `EIO`,
since the caller cannot safely infer whether an unrecorded operation committed.
See `oofs.md` for the record layout and journal limits.

The common envelope and enum values are encoded in
`module/protocols/filesystem_v2_protocol.cpp`. VFS now admits a v2 mount only
from a matching kernel-issued binding, validates the 20-byte OOFS block-range
parameters, and sends the v2 Mount request. Its object API can resolve a name
with v2 Lookup and read file data with 64-bit object IDs and offsets. VFS maps
mounted local directory IDs to global folder IDs and keeps file identities
opaque to clients. The current local-directory map is bounded; a full map
returns a table-full status instead of reusing an ID.

VFS consumes v2 Enumerate directory pages for List and records local directory
IDs only as callers visit them. It requests bounded pages and returns opaque
VFS folder IDs and file identities. It routes create-file, write-range, and
resize to v2 with a sender-bound token and expected revision. OOFS persists
these basic mutations through its redo journal. OOFS stages exact-sized extent
descriptors and a bounded set of bitmap images through the service allocator,
then frees the buffers after each operation. Files can span multiple bitmap
groups while their extent records fit the current single-leaf index. The v1
extent leaf holds 126 records and is not split; mutations that exceed the 14
metadata-image journal bound return `TransactionTooLarge`. Bitmap-index growth
and durable-device verification remain outstanding; see `oofs.md` for current
storage bounds.

VFS may select v1 or v2 only from a kernel-issued trusted mount binding that
associates the service endpoint, its verified owner, and the protocol version.
Discovery endpoint numbers and service-name strings alone do not establish
the version or authorize a mount. The kernel authorizes a protocol version at
module launch; syscall 19 lets that module register an endpoint it owns. The
kernel validates ownership and publishes a private
`FilesystemBindingAvailable` event. VFS stores the verified binding and
requires the version selected by the trusted binding. A mount is admitted
only after VFS finds a trusted binding, and its mount record stores the
selected protocol version with the endpoint and parameters. V1 mounts use the
existing path and eager directory population. V2 mounts start with local root
object ID 1 and resolve children on demand. The two wire protocols remain
separate; V2 requests never pass through the v1 codec.

An OOFS v2 mount parameter names a block-service endpoint. VFS accepts that
endpoint only when it has a live `BlockServiceBindingAvailable` event from the
kernel, including the verified owner and kernel-issued device identity. A
numeric endpoint in mount parameters or discovery is not sufficient. When the
bound block process exits, VFS marks its OOFS mounts unavailable.

The ring-3 EROFS process obtains the embedded image through the private
boot-image capability, stages it in its address space, and serves read-only
operations. The separate ring-3 `virtio-blk` service implements the block
protocol for its trusted OOFS peer. The ring-3 OOFS service uses it for native
formatted-volume reads and journaled basic mutations. The older kernel folder and file services
remain transitional and are not the current ring-3 VFS route.
