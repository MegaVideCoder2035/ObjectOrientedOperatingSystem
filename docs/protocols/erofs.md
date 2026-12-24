# OOOS EROFS Boot Image Format (version 1)

Status: version 1 format and shared core reader implemented. This is an
OOOS-defined minimal read-only format, not the Linux EROFS format. The format
is chosen by the project owner so the kernel can validate and read essential
boot files without a large parser or host tool dependency.

The reusable reader lives in `core/include/ooos/erofs.h` and
`core/erofs_image.cpp`. Kernel boot-image access remains in `kernel/`; the
ring-3 filesystem service is implemented in `module/services/erofs.cpp`. The
image itself holds files only in this version; folders are implied by the path
strings. A transitional kernel EROFS adapter remains for existing boot tests,
while the ring-3 VFS-to-filesystem routing is being connected.

## Participants

- The core EROFS reader validates a read-only image and answers path lookup,
  entry enumeration, and bounded reads.
- A private kernel endpoint can return bounded raw boot-image byte ranges to a
  ring-3 filesystem process holding its send capability. The byte protocol is
  specified in `docs/protocols/boot_image_capability.md`.
- The ring-3 EROFS process reads the embedded image through its private kernel
  capability and serves filesystem protocol v1 mount, enumerate, lookup, and
  read requests. It accepts empty mount parameters and images up to 8 MiB;
  create, write, and create-directory return `kReadOnly`.
- The boot smoke test reads `boot/abi_smoke.elf` from the image and maps its
  validated ELF segments into a temporary address space.
- The host image builder `tools/mkerois.cpp` creates the image at build time
  from `boot/etc/boot.conf` and the generated `module/` ABI smoke executable.
  The kernel build embeds the image as read-only data.

The ring-3 EROFS service is launched from the embedded image and is registered
with discovery. The ring-3 VFS does not yet issue filesystem protocol requests,
so mounting EROFS into the live VFS namespace remains the next integration
step. The kernel loader continues to use the core reader directly to load
essential boot modules.

## Common rules

- All multi-byte integers are unsigned 32-bit little-endian values.
- The image is read-only. Host code must not change its bytes while an
  `ErofsImage` reader uses it.
- The image size includes the superblock, entry table, and file data. Bytes in
  the supplied buffer beyond `image_size` are ignored.
- Offsets and sizes are 32-bit values. All offset-plus-size checks use 64-bit
  arithmetic so they cannot overflow.

## Superblock

The superblock is 64 bytes at offset 0.

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 8 | magic | ASCII `OOOEROFS` |
| 8 | 4 | version | must be 1 |
| 12 | 4 | header size | must be 64 |
| 16 | 4 | image size | total image bytes; must be <= supplied buffer size |
| 20 | 4 | entry count | 0 to 128 |
| 24 | 4 | entry table offset | >= 64 |
| 28 | 4 | data offset | >= end of entry table |
| 32 | 4 | flags | must be 1 (read-only) |
| 36 | 28 | reserved | every byte must be zero |

The version is checked before the other fields. A different version returns
`kUnsupportedVersion`. All other superblock checks return `kInvalidImage`.

## Entry table

The entry table starts at `entry table offset` and holds `entry count` entries.
Each entry is 80 bytes.

| Offset | Size | Field |
|---|---|---|
| 0 | 64 | path: null-terminated relative path, at most 63 characters |
| 64 | 4 | file data offset in the image |
| 68 | 4 | file size in bytes |
| 72 | 8 | reserved; every byte must be zero |

Entry rules:

- Paths use `/` between components. A path has no leading or trailing slash,
  no empty component, no `.` or `..` component, and no `\` or control byte
  (`0x00`-`0x1F`, `0x7F`).
- A path must have a null terminator within its 64 bytes.
- Paths must be unique. A duplicate path makes the image invalid.
- `file data offset` must be at or after `data offset`.
- `file data offset + file size` must not pass `image size`.
- File sizes are at most 4 MiB (`kErofsMaximumFileSize`).
- The entry table must not overlap the superblock, and it must fit in the
  image. The data offset must not point inside the entry table.
- An empty file has size 0. Its offset still must be within the data region.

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

## Reader API

`ErofsImage::Initialize(image, size)` validates the complete image before the
reader becomes usable. It returns:

| Status | Meaning |
|---|---|
| `kOk` | Image is valid. |
| `kInvalidImage` | Null or wrong-sized buffer, bad magic or layout, duplicate path, malformed entry path, bad flags or reserved bytes, or out-of-range file data. |
| `kUnsupportedVersion` | Magic is valid but the version is not 1. |

`ErofsImage::IsInitialized()` reports whether a valid image is loaded.
`ErofsImage::EntryAt(index, file, path, capacity, path_length)` copies one
entry's file offset, size, and null-terminated normalized path. It returns
`kNotFound` for an out-of-range index and `kInvalidArgument` for a null
argument or a path buffer that is too small.

`ErofsImage::Lookup(path, file)` accepts only a normalized relative path that
follows the path rules above. It returns `kInvalidArgument` for a null path or
null output, `kInvalidPath` for a malformed path, `kNotFound` if no entry
matches, and `kOk` with the file offset and size.

`ErofsImage::Read(file, offset, output, capacity, length)` copies up to
`capacity` bytes from `offset`. A read at or past the end returns `kOk` with
zero bytes. It rejects a null length, a null output with non-zero capacity, and
a file record outside the image with `kInvalidArgument`.

## Build step

The host tool `tools/mkerois.cpp` is documented as follows:

```
mkerois --output <image> [--file <image-path>=<host-path>]...
```

It reads each host file, validates image paths and limits, sorts entries by
path, and writes a deterministic version 1 image. It rejects missing arguments,
unreadable host files, invalid or duplicate image paths, too many entries,
files over 4 MiB, and images over 16 MiB.

The kernel Makefile builds `build/kernel/mkerois`, creates
`build/kernel/boot.erofs` from `boot/etc/boot.conf` and
`build/module/abi_smoke.elf`, and includes the image in `.rodata` through a
generated assembly object. `kernel/erofs/boot_image.cpp` exposes the image
bytes to the kernel.

## Future work

- Starting ELF modules read from EROFS as kernel-level service processes.
- Multiple or larger EROFS mounts if boot modules outgrow the single embedded
  image.
