# Virtual File System and Filesystem Routing

Status: implemented prototype. The ring-3 VFS owns the global folder tree and
mount table, mounts filesystem services through v1 or trusted v2 bindings,
enumerates directories, and serves the legacy path-read protocol. Native v4
supports create-directory/file, sender-bound open tokens, ranged reads/writes,
field Get/Set, resize, same-volume Move, remove, close, close-list, and
revision-aware descriptor metadata on the current OOFS v2 path. Clients page
directory listings through the VFS and can release unfinished cursors. A QEMU two-boot check verifies a
file written through VFS and a directory moved through VFS survive restart on
the same virtio image. Cross-volume moves are rejected. Multi-object
transactions, broader filesystem limits, and device-level power-loss testing
remain.

OOFS target: all application filesystem requests use the same VFS process and
one public request endpoint. Folder and file records are passive data, never
one process or endpoint per record. The v4 envelope codec and dispatcher share
the VFS listener with the existing folder v3 and file v1 codecs; those wire
contracts remain unchanged. V4 implements directory and file Lookup, paged
List, CreateDirectory, file Open, Describe, bounded ReadRange, Get, Set, and
Close.
CloseList releases sender-bound listing cursors. Describe returns size,
revision, VFS file identity, and mount instance for
descriptor metadata. File Lookup returns an opaque VFS-scoped identity backed
by a bounded table and never exposes a filesystem-local object ID. Open tokens are sender-bound and
mount-instance-bound. The kernel provides a private process-exit endpoint so
VFS can reclaim tokens and listing cursors. See `oofs.md` for native storage
limits and the remaining transaction work.

## Architecture

There is one VFS process. It owns namespace and mount-point state. Each
filesystem implementation is one ring-3 service process and may serve several
mount instances. A block-device service is a separate ring-3 process. The
kernel mediates hardware access and retains only the embedded EROFS read path
needed to load boot modules.

```mermaid
flowchart LR
  C[Client process] -->|folder and path-read protocols| V[VFS process]
  V -->|mount, enumerate, lookup, read| F[Filesystem-type service]
  F -->|geometry, read, write, flush| B[Block-device service]
  B -->|bounded device capability syscalls| K[Kernel]
  K --> D[Hardware device]
  K -. embedded boot-image read capability .-> E[EROFS service]
```

The last edge is a boot exception: the EROFS service reads the embedded image
through a private kernel capability. It does not use a block-device service.
The current OOOS EROFS module is read-only. The OOFS design proposal is in
`oofs.md`; it is not implemented yet.

## Protocol boundaries

| Boundary | Protocol | Current responsibility |
|---|---|---|
| Clients to VFS namespace and mount control | `folder_protocol.md`, version 3 | Create/lookup folders, mount a filesystem endpoint with opaque parameters, and resolve a path to its nearest mount route. |
| Clients to VFS file reads | `vfs_file_service.md`, version 1 | Resolve a directory path, perform filesystem-local lookup and a bounded read, and return the requested chunk. |
| VFS to filesystem service | `filesystem_service.md`, versions 1 and 2 | Preserve v1 for EROFS and legacy routes. OOFS v2 handles trusted mounts, lookup/enumerate/range reads and basic create/write/resize mutations. |
| Filesystem service to block-device service | `block_device.md`, version 1 | Query geometry and issue bounded block reads, writes, and flushes. OOFS uses this route for formatted images and journaled mutations. |
| Kernel boot loader to embedded image | `boot_image_capability.md` and `erofs.md` | Load essential modules and let the ring-3 EROFS service stage the embedded read-only image. |

All protocols use explicit little-endian byte encoding. Endpoint IDs in payloads
are names used to open send handles; they are not transferable capability
handles. On requests with a reply endpoint, the receiving service checks that
the endpoint owner matches the message sender. The filesystem service sees the
VFS as its sender for routed operations; end-user authorization propagation is
not implemented.

## Namespace and path rules

The root folder has ID 1. `FolderTree` stores folders only; file objects and
their format-local IDs remain in filesystem services. A folder has at most one
mount. Folder IDs are allocated in order and are not reused in this prototype.

- Absolute paths start at the VFS root; relative paths start at the supplied
  folder ID.
- `.` keeps the current folder. `..` moves to the parent, with root remaining
  its own parent. Repeated slashes collapse and a trailing slash is accepted
  for folder resolution.
- Paths are byte strings, at most 44 bytes. A component is at most 31 bytes.
  Stored names cannot be `.` or `..`, contain slash or backslash, or contain
  control bytes. No Unicode normalization is defined.
- Path resolution returns the target folder and the nearest mounted service
  route. A mount that exists but is unavailable returns `kInvalidMount`.

The folder reply has both `service` and `endpoint` fields. In the current
prototype both contain the selected filesystem service endpoint ID.
For the proposed native object API these fields are informational only; an
application must still send operations to VFS, and the native driver must
reject direct application requests.

## Mount and routing behavior

The mount request names an existing VFS folder, a filesystem service endpoint,
and up to 48 opaque parameter bytes. VFS records a mount-instance ID and calls
that service's `kMount`. It then recursively calls `kEnumerate`, adding
directory entries to a staged copy of the global folder tree. File entries
stay in the filesystem service. VFS publishes the staged tree only after
enumeration succeeds; on failure it calls `kUnmount` best-effort and removes
the mount record.

The service protocol defines `kUnmount`, but the current folder protocol has
no unmount request. Mount parameters are stored and forwarded; VFS does not
interpret device or partition fields. One filesystem process can receive
several mount instances, each with its own instance ID and parameter bytes.

Boot creates `/erofs`, mounts the embedded EROFS service there, and uses the
normal VFS-to-filesystem route for the smoke read. EROFS receives the boot
image through its private kernel read capability, then serves mount,
enumeration, lookup, and read operations.

## File reads

`VfsFileProtocol` v1 accepts a directory path, one file-name component, byte
offset, and maximum result length from 1 to 45 bytes. VFS resolves the
directory, finds the nearest mount, derives the path relative to that mount,
then calls filesystem `kLookup` followed by `kRead`. Filesystem-local object
IDs do not leave the filesystem service. A read at or past end returns an
empty successful chunk and total file length.

The current client protocol exposes reads only. Although
`FilesystemProtocol` v1 defines create, write, flush, and create-directory,
there is no path-based VFS request for those operations. The EROFS service
returns `kReadOnly` for create/write/create-directory and succeeds on flush as
a no-op. A future OOFS service is expected to use the block-device protocol
for durable reads and writes.

## Current and transitional code

- Current VFS: `module/services/vfs.cpp`; namespace and mount table:
  `module/services/vfs_namespace.cpp` and `module/services/mount_table.cpp`.
- Current EROFS filesystem service: `module/services/erofs.cpp`; shared image
  parser: `core/erofs_image.cpp`.
- Current client read codec: `module/protocols/vfs_file_protocol.cpp`.
- Current VFS-to-filesystem codec:
  `module/protocols/filesystem_protocol.cpp`.
- `docs/protocols/file_protocol.md` describes the older kernel-resident file
  service protocol. That service and protocol are transitional and are not the
  ring-3 VFS read path.
- The host-only dictionary filesystem is a unit-test fixture. The durable
  native filesystem is the proposed OOFS service, not that fixture.

Get and Set use caller-owned open tokens. Get returns a serialized Value and
the revision read; Set carries an expected revision and one serialized Value.
Set cannot change managed `oo.*` fields. The OOFS adapter persists the updated
map through its journal. Multi-object transactions, VFS enforcement of the
concrete `oo.permissions` field, unmount, and broader filesystem limits remain
future work. Other filesystem adapters may still report field operations as
unsupported.

## VFS object protocol v5

Protocol v5 keeps the v4 reply format and adds an explicit transaction token
to every request header. The request header is 20 bytes: version u8, request
ID u32, operation u8, reply endpoint u32, transaction token u64, and payload
length u16. All integers are little-endian. A zero token means the request is
outside a transaction. Mutating operations carry the caller's opaque token;
VFS validates its sender and mount binding before forwarding the corresponding
driver transaction ID. Existing v4 request frames are rejected by the version
check rather than decoded with shifted fields.

`Begin` uses token zero and carries folder ID u32 followed by a 128-bit save
ID. Its successful reply contains the VFS-issued opaque u64 token. `Commit`
and `Abort` carry that token in the request header and have empty payloads;
VFS fingerprints successful staged mutations in order and sends the fingerprint
to the filesystem driver. `QuerySave` uses token zero and the same folder-ID
plus save-ID payload as Begin. It returns the 16-byte fingerprint and one
outcome byte (committed or aborted).
Tokens are sender-bound, mount-bound, and invalidated on process exit or
terminal completion. Mutations must carry the token in the header when they
belong to the transaction; zero selects ordinary mutation semantics. VFS
forwards only its private driver transaction ID. Set, WriteRange, and Resize
are currently routed transactionally. Abort invalidates open file tokens for
the mount so clients cannot retain revisions from discarded staged data.
Create, Remove, and Move are routed transactionally. OOFS retains QuerySave
receipts in memory for one mounted-volume lifetime; persistence across
unmount/remount or restart remains pending.

## VFS v5 field payloads

All integers are little-endian. `Get` carries token u64, field-name length u16,
and field-name bytes. Its successful reply carries revision u64 followed by
one complete core-serialized Value. `Set` carries token u64, expected revision
u64, field-name length u16, field-name bytes, and one complete serialized
Value. Its successful reply uses the existing mutation result: new revision
u64 and unchanged file size u64. Field names are byte-exact and are not
normalized. A returned value fits the filesystem v2 reply payload limit
(16 KiB minus its 49-byte reply header); callers use range operations for
large file contents.
