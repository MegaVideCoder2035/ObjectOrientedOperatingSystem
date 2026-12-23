# VFS and Filesystem Routing (prototype)

Status: prototype. This document defines the VFS namespace, POSIX-style path
rules, mount behavior, filesystem driver boundary, and routing rules for the
kernel VFS. The code is in `kernel/vfs.cpp`, `kernel/vfs_namespace.cpp`,
`kernel/mount_table.cpp`, and `kernel/filesystem.cpp`.

## Interfaces

- `kernel/include/ooos/vfs_namespace.h` defines `FolderTree`. It owns only the
  folder namespace: root, child names, folder IDs, and parent links.
- `kernel/include/ooos/mount_table.h` defines `MountTable`. It maps one folder
  to one mounted filesystem service and tracks mount availability.
- `kernel/include/ooos/filesystem_driver.h` defines `FileStatus`, file limits,
  and `FileSystemDriver`. The driver interface uses explicit function pointers,
  so it has no global-constructor dependency in the freestanding kernel.
- `kernel/include/ooos/vfs.h` defines `VirtualFileSystem`. It combines the
  namespace, mount table, path resolver, and driver calls.

## Path rules

- An absolute path starts with `/` and resolves from the root folder.
- A relative path resolves from the folder ID supplied with the request.
- `.` keeps the current folder.
- `..` moves to the parent folder. `..` at the root stays at the root.
- Repeated slashes collapse. A trailing slash is allowed when resolving a
  folder.
- An empty or null path is invalid. A null output folder is invalid.
- A component is at most `kMaximumFolderName` = 31 bytes.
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
- In this prototype the folder namespace and file driver storage are shared in
  kernel memory. The service processes and endpoints are separate. A later
  increment can give each mounted driver its own directory namespace.

## File operations

`FileRequestMessage::object` is a parent folder ID for create and lookup, and a
file ID for read and write. Read and write requests carry a byte offset. The
VFS calls the filesystem driver interface for create, lookup, offset read,
offset write, and size.

Limits:

- Maximum file name: 31 bytes.
- Maximum stored content: 128 bytes for the in-memory driver.
- Maximum protocol content per request or reply: 45 bytes
  (`kMaximumFileMessageSize` minus the 19-byte header).
- File reads and writes are chunked. Clients send one chunk per request and
  join read chunks until the reported file size is reached. A standard client
  library or file API should hide this chunking from applications.
- Reads at or past the end return zero bytes with the file size. Writes grow
  the file and zero-fill any gap. A zero-length write at offset 0 truncates
  the file.
- The dictionary driver stores at most 16 files. Owners may write their files;
  other requesters get `kPermissionDenied` on write.

## Open work

- Requester capability tokens are not implemented. The file service still uses
  the kernel-supplied sender process ID for owner checks, and payload object IDs
  are not authorization handles.
- Per-mount directory namespaces and a mount cross-service protocol are not
  implemented; the prototype shares one folder tree.
- Names are byte strings without a defined character set or normalization.
  Dot and dot-dot are handled by the path parser, not stored as folder names.
