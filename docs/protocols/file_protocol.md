# Transitional Kernel File Service Protocol (prototype)

Status: legacy transitional protocol. This format matches
`kernel/include/ooos/file_protocol.h`
and `kernel/file_protocol.cpp`. The current wire version is
`kFileProtocolVersion` = 2. Every request and reply carries a version byte and
a 32-bit request ID. The service copies the request ID into its reply.

Version 2 adds chunked file reads and writes. Large data is split into small
chunks that fit in one bounded message. A standard client library or file API
should hide the chunking from applications: it splits large writes into chunks
and joins chunked replies into one result.

## Participants

- A requester process resolves a folder path through the folder service and
  routes file requests to the service endpoint returned in the folder reply.
- The file service sends a file reply to the reply endpoint named in the
  request.

The file service is a temporary kernel-resident bootstrap service. It runs as a
separate kernel-level service process with a public listening endpoint, as
described in `docs/protocols/service_lifecycle.md` and
`docs/protocols/service_discovery.md`. The requester learns the file service
endpoint ID from a folder path lookup, creates a public reply endpoint, and
puts its endpoint ID in the request. The service opens a send handle for that
endpoint with its kernel privilege.

## Limits

- Maximum encoded message size: `kMaximumFileMessageSize` = 64 bytes.
- Request header size: `kFileRequestHeaderSize` = 19 bytes.
- Reply header size: `kFileReplyHeaderSize` = 19 bytes.
- Maximum request or reply payload:
  `kMaximumFileProtocolPayload` = `kMaximumFileMessageSize -
  kFileRequestHeaderSize` = 45 bytes.
- Protocol version: `kFileProtocolVersion` = 2.
- All multi-byte integers are unsigned 32-bit little-endian values.

## File Request

Request header layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 2) |
| 1 | 4 | request ID |
| 5 | 1 | opcode (`FileRequest`) |
| 6 | 4 | object ID |
| 10 | 4 | reply endpoint ID |
| 14 | 4 | byte offset in the file (0 for create and lookup) |
| 18 | 1 | payload length (0 to 45) |
| 19 | payload length | payload bytes |

Opcodes:

| Value | Name | Meaning |
|---|---|---|
| 1 | `kCreate` | create a file; `object` is the parent folder ID, payload carries the name |
| 2 | `kLookup` | look up a file; `object` is the parent folder ID, payload carries the name |
| 3 | `kRead` | read one chunk; `object` is the file ID, `offset` is the chunk start, payload is empty |
| 4 | `kWrite` | write one chunk; `object` is the file ID, `offset` is the chunk start, payload carries content bytes |

Total encoded length is `19 + payload_length` and must be at most 64 bytes.

`EncodeFileRequest` rejects a null output pointer, a null length pointer, an
unsupported version, an unknown opcode, and a payload length over 45 with
`kInvalidRequest`. It rejects a buffer that is too small or an encoded length
over 64 with `kBufferTooSmall`.

`DecodeFileRequest` rejects a null input pointer, a null request pointer,
length below 19 or above 64, an unsupported version, an unknown opcode, a
payload length over 45, and a length that does not equal
`19 + payload_length` with `kMalformed`.

This protocol is not the current client-to-VFS path-read protocol. New path
reads use `docs/protocols/vfs_file_service.md`; VFS-to-filesystem operations
use `docs/protocols/filesystem_service.md`. The kernel file service and this
protocol remain for transitional boot clients and are scheduled for removal.

For create and lookup, the service accepts the parent folder only when the
folder's nearest mounted service matches this file service. Otherwise the
reply is `kNotFound`. This directs file operations to the service endpoint
returned by a folder path lookup for the mounted folder. See
`docs/protocols/vfs.md`.

## File Reply

Reply layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 2) |
| 1 | 4 | request ID copied from the request |
| 5 | 1 | `FileStatus` |
| 6 | 4 | file ID |
| 10 | 4 | byte offset of the returned content chunk |
| 14 | 4 | file size after the operation, or the current size for read and lookup |
| 18 | 1 | content length (0 to 45) |
| 19 | content length | content bytes |

Total encoded length is `19 + content_length` and must be at most 64 bytes.

`EncodeFileReply` rejects a null pointer, an unsupported version, an unknown
status, and a content length over 45 with `kInvalidRequest`. It rejects a
buffer that is too small or an encoded length over 64 with `kBufferTooSmall`.

`DecodeFileReply` rejects a null pointer, a null reply pointer, length below 19
or above 64, an unsupported version, an unknown status, a content length over
45, and a length that does not equal `19 + content_length` with `kMalformed`.

`FileStatus` values:

| Value | Name | Meaning |
|---|---|---|
| 0 | `kOk` | request succeeded |
| 1 | `kInvalidName` | name is empty or malformed |
| 2 | `kNotFound` | file or parent folder was not found or is not on this service |
| 3 | `kAlreadyExists` | file already exists |
| 4 | `kTableFull` | file table is full |
| 5 | `kPermissionDenied` | caller may not perform the operation |
| 6 | `kBufferTooSmall` | caller buffer is too small |
| 7 | `kInvalidContent` | content is invalid or too long |
| 8 | `kReadOnly` | the mounted filesystem is read-only, or a file cannot be changed on it |

## Chunked reads and writes

A read request names a file ID and a start offset. The reply returns up to 45
bytes starting at that offset. `reply.offset` echoes the request offset,
`reply.total_length` is the current file size, and `reply.content_length` is
the number of bytes returned. A read at or past the end returns `kOk` with
`content_length` 0 and the file size. To read a whole file, a client repeats
the request with `offset += content_length` until `content_length` is 0 or the
offset reaches `total_length`.

A write request names a file ID, a start offset, and up to 45 content bytes.
The reply echoes the offset and reports the new file size in `total_length`.
A write overwrites bytes at the offset. If the write passes the old end, the
file grows and the gap is zero-filled. A zero-length write at offset 0
truncates the file to zero bytes. Errors return offset 0 and leave the file
unchanged where possible.

Requests for create and lookup are not chunked; names are at most 31 bytes.

## Current limits and open decisions

- File IDs and reply endpoint IDs are raw 32-bit identifiers, not capability
  handles. Requester authorization is deferred; owner checks use the
  kernel-supplied sender process ID.
- The mounted EROFS boot filesystem is read-only. Create and Write return
  `kReadOnly`. EROFS files can be larger than one protocol chunk; readers join
  chunk replies until `total_length` is reached. The in-memory dictionary
  driver is kept only for host tests and stores at most 16 files and 128 bytes
  per file.
- The protocol does not define file permissions or requester authorization
  fields.
- Names are byte strings without a specified character set or normalization
  rule.
- Client applications should not manage chunks directly. A standard file API
  or library should split writes and join reads. The prototype kernel user
  program sends one chunk per request because its file content is short.
