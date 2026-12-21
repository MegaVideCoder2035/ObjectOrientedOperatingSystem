# File Service Protocol (prototype)

Status: prototype. The format matches `kernel/include/ooos/file_protocol.h`
and `kernel/file_protocol.cpp`. The current wire version is
`kFileProtocolVersion` = 1. Every request and reply carries a version byte and
a 32-bit request ID. The service copies the request ID into its reply.

## Participants

- A requester process sends a file request to the file service.
- The file service sends a file reply to the reply endpoint named in the
  request.

The current implementation runs file services inside the kernel as C++ objects.
It does not yet run them as separate service processes.

## Limits

- Maximum encoded message size: `kMaximumFileMessageSize` = 64 bytes.
- Maximum request or reply payload: `kMaximumFileProtocolPayload` = 48 bytes.
- Protocol version: `kFileProtocolVersion` = 1.
- Request header size: 15 bytes.
- Reply header size: 11 bytes.
- All multi-byte integers are unsigned 32-bit little-endian values.

## File Request

Request header layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 1) |
| 1 | 4 | request ID |
| 5 | 1 | opcode (`FileRequest`) |
| 6 | 4 | object ID (file or parent folder, depending on opcode) |
| 10 | 4 | reply endpoint ID |
| 14 | 1 | payload length (0 to 48) |
| 15 | payload length | payload bytes |

Opcodes:

| Value | Name | Meaning |
|---|---|---|
| 1 | `kCreate` | create a file; payload carries the name |
| 2 | `kLookup` | look up a file; payload carries the name |
| 3 | `kRead` | read file content |
| 4 | `kWrite` | write file content; payload carries content bytes |

Total encoded length is `15 + payload_length` and must be at most 64 bytes.

`EncodeFileRequest` rejects a null output pointer, a null length pointer, an
unsupported version, an unknown opcode, and a payload length over 48 with
`kInvalidRequest`. It rejects a buffer that is too small or an encoded length
over 64 with `kBufferTooSmall`.

`DecodeFileRequest` rejects a null input pointer, a null request pointer,
length below 15 or above 64, an unsupported version, an unknown opcode, a
payload length over 48, and a length that does not equal
`15 + payload_length` with `kMalformed`.

## File Reply

Reply layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 1) |
| 1 | 4 | request ID copied from the request |
| 5 | 1 | `FileStatus` |
| 6 | 4 | file ID |
| 10 | 1 | content length (0 to 48) |
| 11 | content length | content bytes |

Total encoded length is `11 + content_length` and must be at most 64 bytes.

`EncodeFileReply` rejects a null pointer, an unsupported version, an unknown
status, and a content length over 48 with `kInvalidRequest`. It rejects a
buffer that is too small or an encoded length over 64 with `kBufferTooSmall`.

`DecodeFileReply` rejects a null pointer, a null reply pointer, length below 11
or above 64, an unsupported version, an unknown status, a content length over
48, and a length that does not equal `11 + content_length` with `kMalformed`.

`FileStatus` values:

| Value | Name | Meaning |
|---|---|---|
| 0 | `kOk` | request succeeded |
| 1 | `kInvalidName` | name is empty or malformed |
| 2 | `kNotFound` | file was not found |
| 3 | `kAlreadyExists` | file already exists |
| 4 | `kTableFull` | file table is full |
| 5 | `kPermissionDenied` | caller may not perform the operation |
| 6 | `kBufferTooSmall` | caller buffer is too small |
| 7 | `kInvalidContent` | content is invalid or too long |

## Current limits and open decisions

- File IDs and reply endpoint IDs are raw 32-bit identifiers, not capability
  handles.
- File content is capped at 48 bytes per reply, while the in-kernel filesystem
  stores up to 128 bytes per file. Larger reads and writes need chunked
  requests or limits derived from `kMaximumMessageSize`.
- The protocol does not define file permissions or requester authorization
  fields.
- Names are byte strings without a specified character set or normalization
  rule.
