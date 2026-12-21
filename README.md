# Object Oriented Operating System

This repository contains the starting point for a 64-bit x86 kernel loaded by
GRUB. The kernel is compiled with the Clang/LLD toolchain built from the
`third_party/llvm-project` submodule and is tested in QEMU.

## Prerequisites

- A checked-out LLVM submodule
- CMake and Ninja (for building the toolchain)
- GRUB utilities, QEMU, and an ISO creator such as `xorriso` or `genisoimage`

Build the toolchain if `toolchain/install/bin/clang` is not present:

```sh
./scripts/build-toolchain.sh
```

Then build and validate the kernel:

```sh
make
make test
make check
make run
```

`make` creates `build/kernel/kernel.iso`. `make test` builds and runs host unit
tests for the shared `core/` runtime and allocator. `make check` validates the
Multiboot image and boots it briefly in QEMU, checking the COM1 message emitted
by the C++20 kernel entry point. `make run` starts QEMU and displays a boot
message in the VGA text buffer. The bootstrap currently establishes identity-mapped 2 MiB
pages and enters long mode before calling `kmain`; this is deliberately a
small foundation for adding interrupts, memory management, and drivers.
