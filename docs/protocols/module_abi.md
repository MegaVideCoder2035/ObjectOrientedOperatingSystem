# ELF64 Module ABI (version 1)

Status: initial ABI and bounded image loader. Boot reads the ABI smoke module
from embedded EROFS, transactionally maps its ELF segments, and starts it as a
short-lived ring-3 process with user privilege. The smoke entry exits through
the process exit syscall. General module service lifecycle and service
registration are follow-up work.

## Executable format

Modules are little-endian x86-64 ELF64 `ET_EXEC` images. ELF interpreters,
dynamic linking, relocations, and writable executable segments are unsupported.
The image may be at most 4 MiB and has at most 16 program headers. `PT_LOAD`
segments must be readable, have nonzero memory size, have file size no greater
than memory size, and fit completely in the image and in the low module address
window `[0x0000008000000000, 0x0000008040000000)`. PML4 entry 0 is reserved
for the kernel's shared identity mapping, so module images use entry 1.
Module C++ sources use the large x86-64 code model because this link window is
above the signed 2 GiB range. The linker places `.lbss` and other large-model
sections in their corresponding writable or executable `PT_LOAD` segments.
Segments cannot overlap. Alignment must be
one or a power of two and the file and virtual addresses must be congruent.
The entry point must lie in an executable load segment.

The loader rejects ELF segments that request both write and execute access.
The current page-table implementation has no NX support, so this check does
not make mapped pages non-executable. Enabling EFER.NXE and enforcing ELF
execute permissions in page tables is a long-term memory-protection goal.

## Loader results

`LoadElf64Module` returns `kMalformed` for invalid tables, segment sizes,
alignment, overlap, or an entry outside executable memory. It returns
`kUnsupported` for a non-ELF64/little-endian image, a non-x86-64 executable,
unsupported segment flags, or writable-executable segments. It returns
`kOutOfRange` when a load segment falls outside the module address window, and
`kTargetFailure` when the address-space target cannot complete its transaction.

The loader validates every load segment before beginning target mutation. The
target provides begin, load-segment, commit, and rollback callbacks. A target
must zero the memory from the end of file data to the end of each segment's
memory size. If a segment load or commit fails, the loader calls rollback.
Segments may not share a virtual page, even when their byte ranges do not
overlap. Total segment memory is limited to 16 MiB. Successful loading returns
the ELF entry point and segment count.

## Entry and startup information

The module entry point has this C ABI and runs at ring 3:

```cpp
void ooos_module_main(const uint8_t* startup_info);
```

The process starts with the startup-info address in `RDI`. The pointed-to
little-endian block uses startup-info version 2, or version 3 when the kernel
provides a trusted peer process binding. C applications with arguments use
version 4, which includes bounded `argv` and environment vectors. These
versions are specified in `docs/protocols/native_message_abi.md`: version,
initial handle count, discovery endpoint ID, initial handle numbers, trusted
peer ID where present, and v4 application arguments/environment.
The entry is a process
entry point and must terminate through the process exit syscall; returning
from it is unsupported. Kernel services and hardware operations are accessed
through kernel syscalls or message protocols; module images do not link
against kernel symbols or receive kernel function pointers.

This version defines the entry signature and image contract. The boot smoke
launcher supplies a user stack and startup-info block, then tears down the
process after the exit syscall. The kernel now passes device and boot-image
capability handles to selected services and supplies trusted peer process IDs
for fixed service pairs. Generic capability policy and restart supervision
remain future work. The smoke module exercises service registration through
the discovery message protocol. Owner exit automatically removes
registrations.

## Smoke echo protocol

The `module-smoke` service handles one request and then exits. The request is
`u32 reply_endpoint`, `u32 payload_length`, then `payload_length` bytes. The
reply is `u32 payload_length` followed by the same bytes. Both lengths are
little-endian. The message limit is 64 bytes, so the request payload is at most
56 bytes and the reply payload is at most 60 bytes. The kernel smoke client
sends `hello` and checks the returned bytes before exiting. Shared header-only
codec helpers encode and validate these messages; host tests cover malformed
lengths, invalid reply endpoints, and output capacity bounds.
