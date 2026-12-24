# Service Discovery Protocol (prototype)

Status: prototype. This document defines the service model, the kernel-level
global registry, and the version 1 discovery wire format. The wire format
matches `kernel/include/ooos/discovery_protocol.h` and
`kernel/discovery_protocol.cpp`.

## Service model

A service is a message server. It owns one listening endpoint, like a server
socket listening on a port. A client finds the service by name, then connects
to the listening endpoint.

- The kernel keeps one authoritative registry of service names, owners, and
  public listening endpoints. The registry is available before any filesystem
  or module is loaded.
- A client asks the discovery service for a service by name. The discovery
  service is a kernel-level bootstrap service with a public endpoint.
- A service registers and unregisters through discovery messages. Registration
  succeeds only when the request sender owns the named public endpoint. The
  registry records that process as the service owner; only that owner (or the
  root kernel process) can unregister it.
- The reply carries the public endpoint ID of the service. The client calls
  `OpenSendHandle` with that ID to get a send handle. This fails if the
  endpoint is not public or is closed.
- A service must handle more than one client. In the current prototype the
  service loop handles one request per step. Later versions can use polling,
  asynchronous state, threads, or subprocesses. A request carries the client's
  public reply endpoint until connection objects exist. The reply endpoint must
  be owned by the request sender; ring-3 discovery checks it through the normal
  public-endpoint handle operation.
- Names are byte strings without a character set or normalization rule in
  version 1. A name is 1 to 31 bytes.

Discovery is lookups by name only. Endpoint IDs are raw identifiers in
version 1. The public flag on the endpoint is the access check. Capability
handles and connection objects remain open work.

## Limits

- Maximum encoded message size: `kMaximumDiscoveryMessageSize` = 64 bytes.
- Maximum service name length: `kMaximumServiceName` = 31 bytes.
- Protocol version: `kDiscoveryProtocolVersion` = 1.
- Lookup and unregister request header size: 11 bytes.
- Register request header size: 15 bytes.
- Reply size: 10 bytes.
- All multi-byte integers are unsigned little-endian values.

## Discovery Request

Header layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 1) |
| 1 | 4 | request ID |
| 5 | 1 | opcode (`DiscoveryRequest`) |
| 6 | 4 | reply endpoint ID |

Lookup and unregister place name length at offset 10 and name bytes at offset
11. Register uses service endpoint ID at offset 10, name length at offset 14,
and name bytes at offset 15.


Opcodes:

| Value | Name | Meaning |
|---|---|---|
| 1 | `kLookup` | find the public endpoint of a service by name |
| 2 | `kRegister` | register a public endpoint owned by the request sender |
| 3 | `kUnregister` | unregister a service owned by the request sender |

Lookup and unregister lengths are `11 + name_length`. Register length is
`15 + name_length`. All forms fit in the 64-byte message limit.

`EncodeDiscoveryRequest` rejects a null output pointer, a null length pointer,
an unsupported version, an unknown opcode, a zero name length, a name longer
than 31 bytes, or a register request with endpoint ID zero using
`kInvalidRequest`. It rejects a buffer that is too small or an encoded length
over 64 with `kBufferTooSmall`.

`DecodeDiscoveryRequest` rejects a null input pointer, a null request pointer,
invalid length, unsupported version, unknown opcode, invalid name length, a
zero register endpoint, or a length inconsistent with the selected opcode
using `kMalformed`. It copies the name and adds a null terminator in the
decoded structure.

## Discovery Reply

Reply layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol version (must be 1) |
| 1 | 4 | request ID copied from the request |
| 5 | 1 | `ServiceStatus` |
| 6 | 4 | public listening endpoint ID |

The reply is always 10 bytes. `ServiceStatus` values are defined in
`kernel/include/ooos/service.h` and in `docs/protocols/folder_protocol.md`.
For lookup, `kOk` means the service exists, `kNotFound` means no service has
that name, `kInvalidName` means the name is malformed, and
`kPermissionDenied` means the service has no public endpoint. For registration,
`kOk` returns the registered endpoint; duplicate names return
`kAlreadyRegistered`. A caller that does not own the endpoint gets
`kPermissionDenied`. For unregister, `kOk` returns the former endpoint and
removes the name; a non-owner gets `kPermissionDenied`.

`EncodeDiscoveryReply` rejects a null pointer, an unsupported version, an
unknown status, or a null endpoint when the status is `kOk` with
`kInvalidRequest`. It rejects capacity below 10 with `kBufferTooSmall`.
`DecodeDiscoveryReply` rejects a null pointer, a null reply pointer, a length
other than 10, an unsupported version, an unknown status, or a null endpoint
with `kOk` with `kMalformed`.

## Current limits and open decisions

- Discovery replies carry raw endpoint IDs. Authorization relies on the public
  endpoint flag and on `OpenSendHandle`.
- There is no TTL, caching, lease, or service version field. Kernel process
  exit cleanup removes registrations owned by the exiting process and marks
  its mounts unavailable.
- Connection objects, bulk data streams, and concurrent request handling have
  no wire format yet.
- The long-term rule is that only the VFS and EROFS stay kernel-resident.
  Discovery, the folder service, and the file service are temporary kernel
  bootstrap services until the loader can start them from EROFS or permanent
  storage.

## Client handoff

The kernel writes the discovery service public endpoint ID into the startup
info block of each user process. The field is at offset 8 in startup info
version 2; see `docs/protocols/native_message_abi.md`. The user process calls
`OpenSendHandle` with that ID to get a send handle. The process also calls
`CreateEndpoint` to make a public reply endpoint and receives both the receive
handle and the endpoint ID. It then sends a discovery request with the reply
endpoint ID and receives the discovery reply on the reply handle.

## Service process execution

Currently, the discovery service, folder service, and file service run as
separate transitional ring-0 bootstrap processes. Each has its own address
space and a kernel stack shared through the kernel identity mapping. The
service loop is compiled into the kernel and yields cooperatively to the
scheduler between loop iterations. The intended service model is ring 3;
loaded services request hardware access through the kernel. In the current
bootstrap implementation, `BootServiceManager::RunServiceThread`
steps its lifecycle entry, and the timer interrupt calls
`ServiceProcessManager::Poll` to restart failed `ensure_alive` services.
The service thread blocks itself after a failure and restarts from the
lifecycle start callback when its backoff expires.
