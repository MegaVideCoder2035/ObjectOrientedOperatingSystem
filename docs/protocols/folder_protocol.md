# Folder Service Protocol (prototype)

Status: prototype. The format matches `kernel/include/ooos/folder_protocol.h`
and `kernel/folder_protocol.cpp`. The current wire version is
`kFolderProtocolVersion` = 3. Every request and reply carries a version byte
and a 32-bit request ID. The service copies the request ID into its reply.

Version 2 added path lookup. Version 3 adds opaque mount parameters.

## Participants

- A requester process sends a folder request to the folder service.
- The folder service sends a folder reply to the reply endpoint named in the
  request.

The VFS is one ring-3 service process with a public listening endpoint. A
folder is namespace data, not a process, mailbox, or endpoint. The
requester learns its endpoint ID through discovery, creates a public reply
endpoint, and puts its endpoint ID in the request. The VFS opens a send handle
for that endpoint and verifies that the reply endpoint belongs to the sender.

## Limits

- Maximum encoded message size: `kMaximumFolderMessageSize` = 112 bytes.
- Maximum folder name length: `kMaximumFolderName` = 31 bytes.
- Maximum path length for `kLookupPath`: `kMaximumFolderPath` = 44 bytes.
- Protocol version: `kFolderProtocolVersion` = 3.
- Request header size: 20 bytes.
- Reply size: 18 bytes.
- All multi-byte integers are unsigned 32-bit little-endian values.

## Folder Request

Request header layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 3) |
| 1 | 4 | request ID |
| 5 | 1 | opcode (`FolderRequest`) |
| 6 | 4 | start folder ID |
| 10 | 4 | service ID |
| 14 | 4 | reply endpoint ID |
| 18 | 1 | name or path length |
| 19 | 1 | mount parameter length |
| 20 | variable | name/path bytes followed by mount parameter bytes |

Opcodes:

| Value | Name | Meaning |
|---|---|---|
| 1 | `kCreate` | create a child folder under `folder` with `name` |
| 2 | `kLookup` | find `name` under `folder` |
| 3 | `kMount` | mount filesystem-type service `service` at `folder`, passing opaque parameters |
| 4 | `kLookupPath` | resolve a POSIX-style path from `folder` and return its mount route |

For `kCreate` and `kLookup`, the name length is 1 to 31. A mount has no name;
its parameter length may be 0 to 48 bytes. `kLookupPath` has a path length of
1 to 44 and no parameters. An encoded request is 20 plus the name/path and
parameter lengths, and must fit in 112 bytes. Only mount requests can carry
parameters; VFS stores and forwards them without interpreting their contents.

Path rules are defined in `docs/protocols/vfs.md`: absolute paths start at the
root, relative paths start at `folder`, `.` and `..` are supported, repeated
slashes collapse, and a trailing slash is allowed for folder resolution.

`EncodeFolderRequest` rejects a null output pointer, a null length pointer, an
unsupported version, an unknown opcode, or an invalid length with
`kInvalidRequest`. It rejects a buffer that is too small or an encoded length
over 112 with `kBufferTooSmall`.

`DecodeFolderRequest` rejects a null input pointer, a null request pointer,
length below 20 or above 112, an unsupported version, an unknown opcode, an
invalid length for the opcode, and a length that does not equal
`20 + name length + parameter length` with `kMalformed`. It copies the name or path and adds a null
terminator in the decoded structure.

## Folder Reply

Reply layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 3) |
| 1 | 4 | request ID copied from the request |
| 5 | 1 | `ServiceStatus` |
| 6 | 4 | folder ID |
| 10 | 4 | mounted service ID (0 when the result has no mount) |
| 14 | 4 | mounted service public endpoint ID (0 when the result has no mount) |

The reply is always 18 bytes. `EncodeFolderReply` rejects a null pointer, an
unsupported version, or an unknown status with `kInvalidRequest`, and rejects
capacity below 18 with `kBufferTooSmall`. `DecodeFolderReply` rejects a null
pointer, a length other than 18, an unsupported version, or an unknown status
with `kMalformed`.

`ServiceStatus` values:

| Value | Name | Meaning |
|---|---|---|
| 0 | `kOk` | request succeeded |
| 1 | `kInvalidName` | name or path is empty or malformed |
| 2 | `kNotFound` | folder or service was not found |
| 3 | `kAlreadyRegistered` | a child folder with that name already exists |
| 4 | `kTableFull` | service or folder table is full |
| 5 | `kPermissionDenied` | caller may not perform the operation |
| 6 | `kAlreadyMounted` | folder already has a mount |
| 7 | `kInvalidMount` | mount target, mounted service, or path mount is invalid or unavailable |

For `kCreate`, `kLookup`, and `kLookupPath`, a successful reply sets `folder`
to the target folder. When the target has a mounted service, `service` and
`endpoint` identify that mount so the requester can route file operations to
it. For `kMount`, a successful reply returns the mounted folder, service, and
endpoint. The folder service looks up the endpoint through the kernel service
registry. If the mounted service is not registered, the reply is
`kInvalidMount`.

## Current limits and open decisions

- Folder IDs, service IDs, and reply endpoint IDs are raw 32-bit identifiers.
  They are not capability handles. Authorization does not yet use capability
  tokens; the folder service checks operation validity, while requester
  authorization is deferred.
- Names are byte strings without a specified character set or normalization
  rule. `.` and `..` are path syntax, not folder names.
- Folder service errors are limited to `ServiceStatus`.
- The prototype folder table holds at most 16 folders and 8 children per folder.
- Folder v3 remains a compatibility protocol. Object protocol v4 shares the
  VFS listener and implements directory operations plus sender-bound file
  Open/Describe/ReadRange/Close. Its envelope and payloads are documented in
  `oofs.md`. Native object operations are not routed directly to the endpoint
  disclosed in a folder reply.
