# Object Oriented Operating System

This repository contains the starting point for a 64-bit x86 kernel loaded by
GRUB. The kernel is compiled with the Clang/LLD toolchain built from the
`third_party/llvm-project` submodule and is tested in QEMU.

## Prerequisites

- A checked-out LLVM submodule
- CMake and Ninja (for building the toolchain)
- A host C++20 compiler, such as `clang++`, to build the host EROFS and OOFS tools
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
message in the VGA text buffer. `make demo` builds a small static console ELF,
formats a dedicated OOFS disk image, stores the ELF as `/storage/console.elf`,
and boots QEMU with the virtual terminal shown in a curses display. The EROFS
libc smoke application reads that file through VFS and starts it with the
ring-3 `ProcessCreate` syscall; the child writes through VTerm to VGA text
mode, then sleeps for three seconds so the output stays visible. Run
`make demo-check` for a headless boot that verifies the child exits
successfully after the VTerm write and delay. `make keyboard-input-check`
boots a second disk image containing a `fgets` smoke application, injects
Shift+K, an extra character and Backspace, then `eys` and Enter through the
QEMU monitor. It checks that the disk-loaded process receives the exact line
`Keys\n` through VTerm and libc `stdin`. The interactive
demo has a QEMU monitor on the terminal; enter `quit` and press Enter to stop
it. The demo disk and logs are under `build/kernel/`. The bootstrap currently establishes identity-mapped
2 MiB pages and enters long mode before calling `kmain`; this is deliberately a
small foundation for adding interrupts, memory management, and drivers.

Build the OOFS host formatter and bootstrap checker with `make tools`. It can
create an empty-root image using an explicit 32-hex-digit volume UUID:

```sh
build/tools/oofs format build/example.oofs 4096 00112233445566778899aabbccddeeff
build/tools/oofs check build/example.oofs
```

The checker validates object, directory, and extent B+ tree graphs, physical
extent bounds and overlap, and structurally committed journal overlays. The
demo formatter creates an empty-root image and seeds its ELF using the host
OOFS integration tool before boot.
