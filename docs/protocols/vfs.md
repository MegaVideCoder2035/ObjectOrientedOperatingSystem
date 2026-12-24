# VFS and Filesystem Routing (prototype)

Status: prototype. This document defines the VFS namespace, POSIX-style path
rules, mount behavior, filesystem driver boundary, and routing rules. The
current ring-3 VFS entry point is `module/services/vfs.cpp`, with namespace
and mount table implementations in `module/services/`. Transitional kernel
folder/file services and host-test-only filesystem code remain under `kernel/`.

The target service model has one ring-3 VFS process that owns the global folder
namespace and mount-point table. Each filesystem type has one ring-3 driver
process, and that process can serve multiple mounted instances. A mount
request names the filesystem type and carries instance parameters such as a
device or partition. The VFS keeps those mount-point records and routes
requests to the selected driver process. The kernel keeps EROFS access for
loading boot modules and exposes a private read capability that returns bounded
raw byte ranges to selected ring-3 processes. The EROFS filesystem-type driver
uses that capability and the core image parser; the kernel does not perform VFS
path resolution through the capability.

## Interfaces

- `module/include/ooos/vfs_namespace.h` defines `FolderTree`. It owns only the
  folder namespace: root, child names, folder IDs, and parent links.
- `module/include/ooos/mount_table.h` defines `MountTable`. Each record maps a
  folder to a filesystem-type service, a unique mounted-instance ID, and
  bounded opaque driver parameters. Multiple records can name one service ID,
  so one filesystem-type process can serve multiple mounts.
- `kernel/include/ooos/filesystem_driver.h` defines `FileStatus`, file limits,
  and `FileSystemDriver`. The driver interface uses explicit function pointers,
  so it has no global-constructor dependency in the freestanding kernel.
- `kernel/include/ooos/erofs_file_system.h` defines the read-only EROFS
  driver. It creates the folders implied by image paths and exposes image
  files through the driver interface.
- `kernel/include/ooos/vfs.h` defines `VirtualFileSystem`. It combines the
  namespace, mount table, path resolver, EROFS reader, and driver calls.
- The in-memory `DictionaryFileSystem` is kept for host tests only. It is not
  part of the kernel boot path or the VFS driver path.

## Path rules

- An absolute path starts with `/` and resolves from the root folder.
- A relative path resolves from the folder ID supplied with the request.
- `.` keeps the current folder.
- `..` moves to the parent folder. `..` at the root stays at the root.
- Repeated slashes collapse. A trailing slash is allowed when resolving a
  folder.
- An empty or null path is invalid. A null output folder is invalid.
- A component is at most `kMaximumFolderName` = 31 bytes.
- Folder and file names cannot be `.` or `..`, and cannot contain `/`, `\`,
  or control bytes (`0x00`-`0x1F`, `0x7F`). Names that break path semantics
  are rejected with `kInvalidName`.
- A full path is at most `kMaximumFolderPath` = 44 bytes.
- The root folder has ID 1 and starts as its own parent.
- Folder IDs are allocated in order and are not reused by the prototype tree.
- Path lookup resolves folders only. File names stay with the file service.

Error values from `ResolvePath`:

| Status | Meaning |
|---|---|
| `kOk` | Path resolved. |
| `kInvalidName` | Null or empty path, null output, or an over-limit path or component. |
| `kNotFound` | Invalid start folder or a missing component. |
| `kInvalidMount` | A mount crossed by the path is unavailable. |

## Mounts and routing

The target mount record contains the VFS folder, filesystem-type driver
service, unique instance ID, and driver-specific instance parameters. One
driver process can own many such records; there is no process per mount. The
Folder protocol version 3 carries up to 48 opaque parameter bytes in each mount
request. The ring-3 VFS stores them with the mount and forwards the selected
filesystem service ID and parameters as the mount boundary is extended.

A mount attaches a filesystem service ID to a folder ID. A folder has at most
one mount.

- `GetMount` returns `kNotFound` when the folder has no mount.
- `GetMount` returns `kInvalidMount` when the mount exists but its service is
  unavailable.
- A mount is marked unavailable when its service fails or stops. Restarting an
  `ensure_alive` service rebinds the mount to the new service ID and makes it
  available again.
- `FolderService` finds the mounted service for a folder or its nearest
  mounted ancestor. A missing ancestor mount returns `kNotFound`; an
  unavailable one returns `kInvalidMount`.
- Folder path lookup returns the target folder ID, the mounted service ID, and
  the service's public endpoint ID. A client opens a send handle to that
  endpoint and sends file requests to the mounted service.
- The file service accepts create and lookup requests for a folder only when
  the folder's nearest mounted service matches its own service ID. A mismatch
  returns `kNotFound`.
- In this prototype the VFS mounts one embedded read-only EROFS image at
  `/erofs` through `MountErofs`. Other folders such as `/system` can still be
  mounted to services, but file operations only reach the EROFS driver.
- EROFS is mounted first during boot, before other filesystem mounts. Its
  image paths become folders below `/erofs`, and `/erofs` is mounted to the
  file service ID. A client resolves `/erofs/etc`, gets the file service
  endpoint, and sends lookup and read requests there.
- The current VFS process owns its folder namespace and mount table. The
  transitional kernel file service still owns EROFS file data and handles file
  operations; routing those operations through filesystem-type processes is
  the next migration boundary.

## File operations

`FileRequestMessage::object` is a parent folder ID for create and lookup, and a
file ID for read and write. Read and write requests carry a byte offset. The
VFS calls the filesystem driver interface for create, lookup, offset read,
offset write, and size.

Limits and behavior:

- Maximum file name: 31 bytes. EROFS image path components must fit this VFS
  limit.
- The mounted EROFS image is read-only. Create and Write return `kReadOnly`
  for EROFS folders and files. Unmounted folders and missing files return
  `kNotFound`.
- Maximum protocol content per request or reply: 45 bytes
  (`kMaximumFileMessageSize` minus the 19-byte header).
- File reads and writes are chunked. Clients send one chunk per request and
  join read chunks until the reported file size is reached. A standard client
  library or file API should hide this chunking from applications.
- Reads at or past the end return zero bytes with the file size.
- The in-memory dictionary driver is only for host tests. It stores at most 16
  files and 128 bytes per file; owners may write their files.

## Open work

- Requester capability tokens are not implemented. The file service still uses
  the kernel-supplied sender process ID for owner checks, and payload object IDs
  are not authorization handles.
- Per-mount filesystem namespaces and cross-service file-operation routing
  remain future work. The folder protocol now transports opaque mount
  parameters.
- Names are byte strings without a defined character set or normalization.
  Dot and dot-dot are rejected as stored folder and file names. The path
  parser still accepts them as path components.
