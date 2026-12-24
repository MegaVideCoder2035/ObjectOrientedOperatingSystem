# Object Oriented Operating System

This repository contains the starting point for a 64-bit x86 kernel loaded by
GRUB. The kernel is compiled with the Clang/LLD toolchain built from the
`third_party/llvm-project` submodule and is tested in QEMU.

## Prerequisites

- A checked-out LLVM submodule
- CMake and Ninja (for building the toolchain)
- A host C++20 compiler, such as `clang++`, to build the host EROFS image tool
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

`make` creates `build/kernel/kernel.iso`. The build creates an EROFS boot image
with `tools/mkerois.cpp` from files under `boot/` and embeds it in the kernel.
`make test` builds and runs host unit tests for shared code. `make check`
validates the Multiboot image and boots it briefly in QEMU, checking the COM1
messages emitted by the kernel. `make kernel` needs a host C++20 compiler to
build the EROFS tool. `make run` starts QEMU and displays a boot
message in the VGA text buffer. The bootstrap currently establishes identity-mapped 2 MiB
pages and enters long mode before calling `kmain`; this is deliberately a
small foundation for adding interrupts, memory management, and drivers.
