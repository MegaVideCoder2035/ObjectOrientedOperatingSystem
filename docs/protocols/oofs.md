# OOFS: Object Oriented File System (proposed version 1)

Status: design proposal for review; no OOFS formatter, driver, or on-disk
reader/writer is implemented. The project direction is a native dictionary
filesystem with a small write-ahead journal. This document makes a concrete
starting proposal; exact binary encodings and crash guarantees need owner
approval before implementation.

OOFS is intended to be the durable native filesystem. It stores directories
and files as typed objects with named fields. A compatibility filesystem can
present a foreign file as an object whose content is one byte-string field.
The ring-3 OOFS service owns format parsing and metadata policy, and can serve
multiple mount instances. VFS owns the global path tree and mount table. OOFS
uses the block-device protocol for storage; the kernel does not parse OOFS.
Current service boundaries are described in `vfs.md` and
`filesystem_service.md`.

## Goals and non-goals

- Persist a variable number of objects and files; no build-time file-count
  constant.
- Represent directories, files, and their metadata with the shared
  JSON-like/dictionary object model.
- Support bounded create, lookup, enumerate, read, write, and flush requests
  over filesystem protocol v1.
- Recover a single interrupted metadata transaction with a small redo journal.
- Start with one writable mount per volume and one in-flight transaction per
  mounted volume.
- Defer permissions, concurrent writers, checksums, compression, snapshots,
  hard links, and multi-device striping.

## Proposed volume geometry

The proposal uses 4096-byte filesystem blocks, little-endian fields, and a
volume-relative block address space. The device logical block size must divide
4096. A mount supplies the block service endpoint, first logical device block,
and logical block count; the filesystem service checks that all OOFS accesses
stay inside this partition range. The current filesystem protocol allows 48
opaque mount-parameter bytes, enough for these proposed fields.

| OOFS block(s) | Purpose |
|---|---|
| 0 | Primary superblock |
| 1 | Backup superblock |
| 2..17 | Fixed 16-block redo journal (64 KiB) |
| 18..N-1 | Allocation bitmap, object dictionary records, and data extents |

The superblock records format version, block size, volume block count, journal
location/length, allocation metadata location/length, object-index location/
length, root object ID, and feature flags. Reserved fields must be zero and
unknown incompatible feature bits reject the mount. Both superblock copies
must agree on immutable geometry; a valid copy may repair a structurally
invalid peer. If both are valid but disagree, mount fails rather than guessing.

This is a proposal, not a frozen byte-level ABI. Exact field widths, alignment,
and whether the backup superblock is worth its space remain review items.

## Object and dictionary model

Object ID 1 is the root directory. Object IDs are nonzero 64-bit values and
are never reused while referenced by a live directory entry. The object index
maps IDs to allocated metadata records. A record is a bounded dictionary of
named, typed fields. Proposed primitive values are null, boolean, unsigned
integer, UTF-8 string, byte string, list, map with string keys, and object
reference. Record and value encodings are length-prefixed and reject unknown
mandatory types, duplicate keys, invalid lengths, and out-of-volume extents.

A directory record has a kind field and a children map from component name to
object ID. A file record has a kind field, byte length, and content storage
reference. Small file contents may be inline in the record; larger content is
stored in allocated data extents. The proposed initial threshold is 128 bytes.
Names are single path components, at most 31 bytes, with the existing VFS
restrictions; path normalization and global folder IDs remain VFS concerns.
Object dictionaries can include additional application metadata, but fields
needed by the filesystem have reserved names and types. Mutability and
permission policy are not yet defined by this format proposal.

The object index and allocation map are on-disk structures rather than fixed
arrays. Their capacity derives from the mounted volume. The initial index may
be a bounded B-tree or a compact sorted table; selecting the exact index
structure is an unresolved design choice because it affects growth and update
cost. The first implementation should choose one structure and version it,
not support multiple experimental variants in version 1.

## Journal and update ordering

The journal is a single-writer redo log for metadata transactions. A
transaction contains a monotonically increasing sequence, the home block
numbers and replacement bytes for changed metadata blocks, and a commit
record. It must fit in the fixed 16-block journal; oversized operations fail
with `kNoSpace` before publishing partial metadata. At most one transaction
is outstanding per mounted volume.

Proposed commit sequence:

1. Write new file data to newly allocated blocks, preserving old data blocks
   until metadata commits; flush the block service.
2. Write the transaction header and complete metadata redo payload to the
   journal; flush.
3. Write the commit record; flush. This is the transaction's durable commit
   point.
4. Replay the committed metadata blocks to their home locations; flush.
5. Clear the journal header/commit state; flush, then release old data blocks.

On mount, a structurally valid committed transaction is replayed before the
volume is exposed. An incomplete/uncommitted transaction is discarded; its
newly written data blocks are unreachable and may be reclaimed by allocation
reconciliation. A journal record with impossible bounds or inconsistent
sequence is a mount error and must not be replayed. Writes and flushes use the
block-device protocol; if a device reports flush unsupported, writable mount
must fail because this ordering cannot be promised.

Version 1 proposes no checksum or digest. Structural validation catches
invalid lengths and ranges but cannot reliably detect every torn or
bit-corrupted journal/superblock write. The journal therefore provides
ordering and replay for the assumed device write/flush behavior, not a claim
of protection against arbitrary media corruption. Polynomial checksums and
SHA-256 remain planned shared-core capabilities, not part of this initial
format.

## Filesystem service behavior

One OOFS ring-3 process serves all OOFS mounts. Each mount instance has its
own validated partition range, root object, allocator state, and journal
recovery state. It implements filesystem protocol v1 mount, unmount,
enumerate, lookup, create, create-directory, read, write, and flush. VFS
continues to own global folder IDs and routes paths to this service. OOFS
object IDs stay local to the filesystem service and are always paired with
the VFS mount-instance ID on requests.

The block service endpoint is a name used by the OOFS process to open a send
handle. It is not itself a capability. The service must only use a device
endpoint explicitly supplied in the mount parameters and must validate every
block range against the selected partition. Device authorization and service
identity propagation are still limited by the current prototype; the format
does not pretend to solve that kernel/service policy issue.

## Proposed mount parameter encoding

The initial proposal uses 20 bytes:

| Offset | Size | Field |
|---|---:|---|
| 0 | 4 | block service endpoint ID, unsigned little-endian |
| 4 | 8 | first device logical block |
| 12 | 8 | number of device logical blocks |

The range must be nonempty, non-overflowing, and within the block geometry
reported by the selected service. Partition-table discovery is outside the
OOFS format; a later storage manager or mount client supplies the selected
range. This encoding is provisional and should be confirmed before code
depends on it.

## Implementation sequence after design approval

1. Freeze the v1 encoding and limits in this document.
2. Add core codecs/validators for superblocks, dictionary values, records,
   object-index entries, and journal records.
3. Add a host formatter and image/volume inspection utility.
4. Add an OOFS ring-3 service using block protocol v1, first read-only, then
   metadata mutations with the journal ordering above.
5. Mount a partition-backed OOFS volume through VFS and test remount,
   interrupted transactions, full media, malformed metadata, and I/O errors.
