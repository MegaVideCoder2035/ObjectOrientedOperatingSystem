# Generic value serialization

The reusable JSON-like value codec lives in `core/serialization.cpp`. Kernel
and userspace callers supply allocation and release callbacks from their own
runtime. The codec performs no hidden allocation and keeps no global state.

## Wire format

All integers are little-endian. Every value begins with a five-byte header:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | `ValueType` |
| 1 | 4 | Payload length in bytes |
| 5 | variable | Payload |

Null has an empty payload. Boolean has one byte, integer has eight bytes, and
string and byte values contain their raw bytes. A list payload concatenates
encoded child values. A map payload contains each entry as key length u32, key
bytes, then one encoded value. Map entries retain caller order; duplicate-key
policy belongs to the object or protocol using the codec.

The payload and byte/key lengths use u32 fields. Therefore one encoded value
is limited to a u32-sized payload plus its header, and allocation can fail
earlier if the caller runtime has insufficient memory. There are no fixed
small byte-string, key, list, map, or node arrays in the codec.
The map key length changed from u16 to u32 with this allocator-backed format.
The earlier encoding was only used by transient smoke code; OOFS had no
persistent serialized values to migrate.

Decode recursion defaults to 64 levels and cannot exceed 128. Callers may set
a lower maximum depth and a maximum node count through `SerializationLimits`.
The input length and allocator capacity also bound container size.

## Allocation and ownership

`Value` is a non-owning view. Its byte, list, and map pointers must remain
valid while it is serialized. `SerializeValue` allocates the complete encoded
buffer through the supplied allocator. Its output struct must be empty before
the call. Release it with
`ReleaseSerializedValue` and the same allocator.

`DeserializeValue` validates the complete input before allocating one owned
document. It deep-copies byte strings and map keys and stores all decoded nodes
in that allocation, so the input buffer may be reused after the call. Pointers
inside `ValueDocument::root` remain valid until `ReleaseValueDocument` is
called with the same allocator. Treat `ValueDocument` as move-only; copying
the struct does not duplicate ownership. The destination document must be
empty before decode; release an existing document before reusing it.

The allocator callback receives the requested byte size and alignment. Its
release callback receives the same pointer, size, and alignment. Failed
allocations return `kOutOfMemory`; malformed wire data, caller value errors,
and caller-selected limit violations have separate statuses.

## Use by OOFS

OOFS can serialize general typed fields with this codec. Large byte fields can
be stored in OOFS extents and read into allocator-owned values as needed. The
codec defines value encoding only; OOFS still owns record policy, object and
directory indexes, extents, journaling, and recovery.
