# Folder Service Protocol (prototype)

Status: prototype. The format matches `kernel/include/ooos/folder_protocol.h`
and `kernel/folder_protocol.cpp`. The current wire version is
`kFolderProtocolVersion` = 1. Every request and reply carries a version byte
and a 32-bit request ID. The service copies the request ID into its reply.

## Participants

- A requester process sends a folder request to the folder service.
- The folder service sends a folder reply to the reply endpoint named in the
  request.

The current implementation runs folder and file services inside the kernel as
C++ objects. It does not yet run them as separate service processes.

## Limits

- Maximum encoded message size: `kMaximumFolderMessageSize` = 64 bytes.
- Maximum folder name length: `kMaximumFolderName` = 31 bytes.
- Protocol version: `kFolderProtocolVersion` = 1.
- Request header size: 19 bytes.
- Reply size: 10 bytes.
- All multi-byte integers are unsigned 32-bit little-endian values.

## Folder Request

Request header layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 1) |
| 1 | 4 | request ID |
| 5 | 1 | opcode (`FolderRequest`) |
| 6 | 4 | folder ID |
| 10 | 4 | service ID |
| 14 | 4 | reply endpoint ID |
| 18 | 1 | name length (1 to 31) |
| 19 | name length | name bytes (no null terminator on the wire) |

Opcodes:

| Value | Name | Meaning |
|---|---|---|
| 1 | `kCreate` | create a child folder under `folder` with `name` |
| 2 | `kLookup` | find `name` under `folder` |
| 3 | `kMount` | mount `service` at `folder` |

Total encoded length is `19 + name_length` and must be at most 64 bytes.

`EncodeFolderRequest` rejects a null output pointer, a null length pointer, an
unsupported version, an unknown opcode, a zero name length, or a name longer
than 31 bytes with `kInvalidRequest`. It rejects a buffer that is too small or
an encoded length over 64 with `kBufferTooSmall`.

`DecodeFolderRequest` rejects a null input pointer, a null request pointer,
length below 19 or above 64, an unsupported version, an unknown opcode, a zero
name length, a name longer than 31 bytes, and a length that does not equal
`19 + name_length` with `kMalformed`. It copies the name and adds a null
terminator in the decoded structure.

## Folder Reply

Reply layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 1) |
| 1 | 4 | request ID copied from the request |
| 5 | 1 | `ServiceStatus` |
| 6 | 4 | folder ID |

The reply is always 10 bytes. `EncodeFolderReply` rejects a null pointer, an
unsupported version, or an unknown status with `kInvalidRequest`, and rejects
capacity below 10 with `kBufferTooSmall`. `DecodeFolderReply` rejects a null
pointer, a length other than 10, an unsupported version, or an unknown status
with `kMalformed`.

`ServiceStatus` values:

| Value | Name | Meaning |
|---|---|---|
| 0 | `kOk` | request succeeded |
| 1 | `kInvalidName` | name is empty or malformed |
| 2 | `kNotFound` | folder or service was not found |
| 3 | `kAlreadyRegistered` | service name is already registered |
| 4 | `kTableFull` | service or folder table is full |
| 5 | `kPermissionDenied` | caller may not perform the operation |
| 6 | `kAlreadyMounted` | folder already has a mount |
| 7 | `kInvalidMount` | mount target or service is invalid |

## Current limits and open decisions

- Folder IDs, service IDs, and reply endpoint IDs are raw 32-bit identifiers.
  They are not capability handles.
- Names are byte strings without a specified character set or normalization
  rule.
- Authorization is checked by the folder service; the protocol has no
  capability or rights field yet.
- Folder service errors are limited to `ServiceStatus`.
