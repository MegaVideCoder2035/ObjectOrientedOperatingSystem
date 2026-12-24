# VFS File Read Protocol (version 1)

Status: bounded client-facing request/reply codec, host tests, and ring-3 VFS
read handling are implemented. It gives
clients a path-based read request so the VFS can resolve the folder in its
global namespace, find the containing mount instance, and perform the
filesystem-local lookup and read without exposing mount-relative paths or
filesystem object IDs.

Each request carries a client-owned reply endpoint. VFS must verify that the
reply endpoint belongs to the message sender before replying. Messages use
explicit little-endian encoding; C++ layout is not part of the wire format.

## Request format

Maximum message size is 93 bytes. Multi-byte values are unsigned
little-endian.

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | version (`1`) |
| 1 | 4 | request ID |
| 5 | 1 | operation (`1`: read) |
| 6 | 4 | reply endpoint ID |
| 10 | 1 | directory path length |
| 11 | 1 | file name length |
| 12 | 4 | file offset |
| 16 | 1 | maximum result bytes (`1` to `45`) |
| 17 | 1 | reserved, must be zero |
| 18 | variable | path bytes followed by file-name bytes |

The path is relative to the VFS root or begins with `/`. VFS applies its
documented POSIX-style path rules. The name is exactly one component, no longer
than 31 bytes, and cannot be `.` or `..`. Both fields are bounded and may not
contain control bytes or backslashes.

## Reply format

The reply header is 12 bytes followed by zero to 45 data bytes.

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | version (`1`) |
| 1 | 4 | request ID copied from request |
| 5 | 1 | `FilesystemStatus` |
| 6 | 4 | total file length |
| 10 | 1 | data length |
| 11 | 1 | reserved, must be zero |
| 12 | variable | read data |

`kOk` may return an empty chunk at or beyond end of file. Other statuses carry
no data. `kNotFound`, `kPermissionDenied`, and `kIoError` retain their
filesystem protocol meanings. The response does not expose filesystem-local
object IDs; VFS looks up the file for each request and issues the bounded read.

## Current scope

The wire codec is host-tested for request/reply round trips, boundary limits,
and malformed messages. VFS resolves the client path, finds the nearest mount,
derives a relative path from its folder tree, and issues filesystem lookup/read
requests. The QEMU smoke verifies a full read through VFS and EROFS. Only reads
are exposed by this client protocol version; create/write/flush are future
operations.
