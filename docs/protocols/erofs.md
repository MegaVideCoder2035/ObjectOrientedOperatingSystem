# OOOS EROFS Boot Image Format (version 1)

Status: implemented read-only boot image format and ring-3 filesystem service.
This is an OOOS-defined format, not the Linux EROFS format. It is used for
essential boot files and is structurally validated; image checksums and
cryptographic digests are deferred.

The reusable reader lives in `core/include/ooos/erofs.h` and
`core/erofs_image.cpp`. Kernel boot-image access remains in `kernel/`; the
ring-3 filesystem service is `module/services/erofs.cpp`. The image holds files
only; folders are implied by path strings. A transitional kernel EROFS adapter
remains for old boot tests.

## Participants

- The core reader validates a read-only image and answers path lookup, entry
  enumeration, and bounded reads.
- A private kernel endpoint returns bounded raw boot-image byte ranges to a
  ring-3 filesystem process holding its send capability. See
  `boot_image_capability.md`.
- The ring-3 EROFS process stages the embedded image (up to 8 MiB) and serves
  filesystem protocol v1 mount, unmount, enumerate, lookup, and read requests.
  It accepts requests only from the kernel-selected VFS process; other
  senders receive `kPermissionDenied`. Create, write, and create-directory
  return `kReadOnly`; flush is a no-op.
- The ring-3 VFS mounts the service, enumerates its directories into the
  global namespace, and routes path reads through filesystem lookup/read.
- The kernel loader also uses the core reader directly to load essential boot
  modules.
- `tools/mkerois.cpp` creates the image from `boot/etc/boot.conf` and generated
  module images; the kernel embeds it as read-only data.

## Common rules

- All multi-byte integers are unsigned 32-bit little-endian values.
- The image is read-only. Host code must not change its bytes while an
  `ErofsImage` reader uses it.
- Image size includes the superblock, entry table, and file data. Bytes beyond
  `image_size` are ignored.
- Offsets and sizes are 32-bit values. Offset-plus-size checks use 64-bit
  arithmetic to prevent overflow.

## Superblock

The superblock is 64 bytes at offset 0.

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 8 | magic | ASCII `OOOEROFS` |
| 8 | 4 | version | must be 1 |
| 12 | 4 | header size | must be 64 |
| 16 | 4 | image size | total image bytes; <= supplied buffer size |
| 20 | 4 | entry count | 0 to 128 |
| 24 | 4 | entry table offset | >= 64 |
| 28 | 4 | data offset | >= end of entry table |
| 32 | 4 | flags | must be 1 (read-only) |
| 36 | 28 | reserved | all zero |

The version is checked first. A different version returns
`kUnsupportedVersion`; other superblock failures return `kInvalidImage`.

## Entry table

The table starts at `entry table offset` and holds 80-byte entries.

| Offset | Size | Field |
|---|---|---|
| 0 | 64 | null-terminated relative path, at most 63 characters |
| 64 | 4 | file data offset |
| 68 | 4 | file size in bytes |
| 72 | 8 | reserved; all zero |

Paths use `/` between components. They have no leading/trailing slash, empty,
`.` or `..` component, backslash, or control byte (`0x00`-`0x1F`, `0x7F`).
Paths must be unique and null-terminated within 64 bytes. File data begins at
or after `data offset` and ends within `image_size`. Files are at most 4 MiB.
The entry table cannot overlap the superblock and must fit in the image. An
empty file has size zero and an offset within the data region.

## Limits

| Constant | Value |
|---|---|
| `kErofsVersion` | 1 |
| `kErofsSuperblockSize` | 64 |
| `kErofsEntrySize` | 80 |
| `kErofsMaximumImageSize` | 16 MiB |
| `kErofsMaximumEntries` | 128 |
| `kErofsMaximumPath` | 63 characters |
| `kErofsMaximumFileSize` | 4 MiB |

The module staging limit is 8 MiB, smaller than the core reader's 16 MiB
validation limit.

## Reader API

`ErofsImage::Initialize(image, size)` validates the whole image before use.
It returns `kUnsupportedVersion` for a valid magic with another version and
`kInvalidImage` for invalid buffer/layout, duplicate or malformed paths, bad
flags/reserved bytes, or out-of-range data. `IsInitialized()` reports reader
state. `EntryAt` copies an indexed record and normalized path;
`Lookup` accepts a normalized relative path; `Read` copies at most the supplied
capacity from a file and returns zero bytes at or past end. Null or undersized
arguments return the documented argument/buffer status from the core API.

## Build and current route

The host command is `mkerois --output <image> [--file <image-path>=<host-path>]...`.
It sorts entries and writes deterministic version 1 images. The build embeds
`build/kernel/boot.erofs` in kernel read-only data. At boot, the kernel loader
reads essential module bytes directly, while the VFS separately mounts the
ring-3 EROFS service at `/erofs` and routes the smoke client's path read through
the normal VFS and filesystem protocols.

The kernel launches EROFS with the VFS process ID in the trusted-peer startup
extension. EROFS verifies the actual IPC sender before dispatching filesystem
operations. The ABI smoke sends a direct mount request and expects
`kPermissionDenied`, then exercises the mounted image through VFS.

## Future work

- Larger or multiple EROFS mounts if essential boot modules outgrow the
  embedded image.
- Checksums and SHA-256 validation, deferred in favor of structural validation
  for version 1.
