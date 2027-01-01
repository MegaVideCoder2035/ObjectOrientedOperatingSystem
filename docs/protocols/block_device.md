# Block Device Protocol (version 1)

Status: bounded request/reply codec and host tests are implemented. This is the
message boundary between a filesystem service and a block device service. A
public endpoint identifies the device service; the protocol has no caller-
supplied device ID. Hardware-facing services still require kernel-mediated
per-device capability handles.

Each request includes a reply endpoint owned by the sender. The device service
must verify reply endpoint ownership before sending. Messages use explicit
little-endian encoding.

## Limits and request format

- Request header: 24 bytes.
- Maximum data transfer: 4096 bytes.
- Maximum blocks per request: 8; the device also checks its logical block size
  against the byte limit.
- Maximum message: 4120 bytes.

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | protocol version (`1`) |
| 1 | 4 | request ID |
| 5 | 1 | operation (`1` geometry, `2` read, `3` write, `4` flush) |
| 6 | 4 | reply endpoint ID |
| 10 | 8 | first logical block number |
| 18 | 4 | block count |
| 22 | 2 | write-data length |
| 24 | variable | write bytes, for `kWrite` only |

Geometry and flush requests have zero block number, count, and data length.
Read has a nonzero block count and no request payload. Write has a nonzero block
count and 1 to 4096 payload bytes; the device verifies that payload length
equals block count times logical block size. A service must reject requests
whose byte range overflows or exceeds device geometry.

## Reply format

The reply header is 24 bytes followed by read data when status is `kOk`.

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | version (`1`) |
| 1 | 4 | request ID copied from request |
| 5 | 1 | status |
| 6 | 4 | logical block size |
| 10 | 8 | total logical block count |
| 18 | 2 | transferred byte count |
| 20 | 4 | reserved, must be zero |
| 24 | variable | bytes read |

Statuses are `kOk`, `kInvalidRequest`, `kOutOfRange`, `kReadOnly`, `kIoError`,
`kUnsupported`, and `kPermissionDenied`. Failed replies have zero transferred
bytes. Geometry uses `kOk` and returns block size and total blocks. Successful
reads and writes report the requested byte count; reads include those bytes as
payload, while writes return no payload. Flush reports zero transferred bytes.

## Current scope

The codec and host tests cover geometry, read, write, 64-bit block numbers,
reply geometry, malformed lengths, invalid operations, and request limits. The
ring-3 `virtio-blk` service accepts requests only from its kernel-selected OOFS
process. The ABI smoke verifies that a direct geometry request returns
`kPermissionDenied`. The QEMU persistent-storage check exercises geometry,
read, write, and flush through VFS and OOFS, then verifies a VFS-written file
after restart. OOFS probes Flush before exposing a writable mount and rejects
the mount when Flush is unsupported or fails. This does not qualify the
device's ordering or power-loss guarantees. The service validates used-ring ID
and length plus device status. Timeout recovery remains future work.
