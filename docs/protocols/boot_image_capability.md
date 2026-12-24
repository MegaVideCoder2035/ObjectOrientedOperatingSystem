# Boot Image Read Capability (version 1)

Status: implemented for ring-3 module startup. The kernel creates one private
endpoint for the embedded boot EROFS image and passes a send handle only to a
selected process at launch. The kernel endpoint returns bounded raw byte
ranges; it does not resolve paths or keep VFS namespace or mount state.

## Capability and lifetime

- The endpoint is owned by the kernel root process and is not public.
- A process can send requests only when the kernel gave it a send handle.
- The endpoint remains available for the lifetime of the boot image. It is
  currently created during boot and is not closed during normal operation.
- A reply endpoint must be owned by the sending process. The kernel checks this
  owner before sending a response.
- The kernel services one queued request after each native send syscall. The
  initial implementation is synchronous and supports one request in flight per
  client.
- The capability exposes image bytes, not filesystem operations. Ring-3 code
  uses the reusable parser in `core/` to inspect EROFS contents.

## Read request

All values are little-endian. The request is exactly 16 bytes.

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | protocol version, `1` |
| 1 | 1 | operation, `1` (read bytes) |
| 2 | 4 | request ID |
| 6 | 4 | reply endpoint ID |
| 10 | 4 | image byte offset |
| 14 | 2 | requested byte count, from 1 through 1024 |

Malformed requests are consumed and ignored. Requests cannot write to the
image. An offset at or beyond the end returns a successful zero-byte result.

## Read reply

The reply is a 12-byte header followed by zero to 1024 data bytes.

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | protocol version, `1` |
| 1 | 1 | status: `0` success |
| 2 | 4 | copied request ID |
| 6 | 4 | total image size |
| 10 | 2 | returned data byte count |
| 12 | variable | raw bytes from the requested offset |

Malformed requests are consumed and ignored. The kernel sends no reply if the
reply endpoint is closed or belongs to a different process. Clients can read a
whole image by repeating bounded reads until they have copied the reported
image size.

## Implementation

- Shared wire definitions and codecs: `module/include/ooos/boot_image_protocol.h`.
- Kernel endpoint and immutable image access: `kernel/kernel.cpp`.
- Ring-3 capability smoke client: `module/examples/abi_smoke.cpp`.
- Host protocol tests: `tests/unit/protocol/boot_image_protocol_test.cpp`.
