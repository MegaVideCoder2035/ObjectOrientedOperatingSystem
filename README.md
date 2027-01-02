# Object Oriented Operating System

OOOS is a small, message-oriented operating system for x86-64. Its central
idea is that processes, files, devices, and services have identities and
exchange bounded messages. The kernel supplies protection, memory, scheduling,
and transport; most policy runs in ordinary ring-3 service processes.

The project is written in freestanding C++20 and boots through GRUB. It builds
with the repository's Clang/LLD toolchain and uses QEMU for integration checks.
The code is organized around a few clear boundaries:

- `kernel/` provides address spaces, process startup, handles, syscalls,
  message delivery, device capabilities, and the boot path.
- `core/` contains reusable runtime, allocator, serialization, object-policy,
  and EROFS image code shared by the kernel and ring-3 programs.
- `module/` builds services and drivers as separate ELF64 programs. Current
  services include discovery, VFS, EROFS, OOFS, virtio-blk, VGA text, virtual
  terminal, and keyboard input.
- `userspace/` contains the native C library, startup code, and small example
  programs.
- `docs/protocols/` describes the message formats and service boundaries.

## What runs today

At boot, the kernel reads an embedded EROFS image and starts ring-3 services.
Applications send filesystem requests to one VFS process. VFS routes them to
the selected filesystem service; OOFS can persist files through the ring-3
virtio-blk service. OOFS uses a redo journal and retains transaction outcomes
so callers can reconcile saves after a restart. The kernel gives device
drivers bounded capabilities for hardware access and approved DMA pages.

The userspace runtime provides process-scoped allocation, file descriptors,
buffered streams, directory listing, file metadata, terminal I/O, and
`ProcessCreate` for launching ring-3 ELF programs. A small console program is
stored on an OOFS disk, loaded through VFS, and displayed through the virtual
terminal and VGA text service. The keyboard path connects a PS/2 driver,
keyboard-layout service, virtual terminal, and libc line input.

## Build and try it

The host needs a C++20 compiler, CMake, Ninja, GRUB utilities, QEMU, and an ISO
creator such as `xorriso` or `genisoimage`. The LLVM submodule is checked out
under `third_party/llvm-project`.

If the repository toolchain is not installed yet, build it with:

```sh
./scripts/build-toolchain.sh
```

Build the boot image, run host tests, and boot-check it in QEMU:

```sh
make
make test
make check
```

Run the interactive disk-loaded console demo, or its headless check:

```sh
make demo
make demo-check
```

The headless check boots three times from the same disk image. It verifies
committed and aborted receipts and file contents across restart, checks stable
fingerprints and duplicate SaveID rejection, then adds enough saves to evict
the oldest receipt and confirms the retained and evicted results after another
restart. The first boot also sends a stale revision write through VFS and
verifies it is rejected without overwriting newer data.

The interactive demo uses a QEMU monitor in the terminal; type `quit` and
press Enter to close it. To check keyboard input and line editing in a
disk-loaded application, run:

```sh
make keyboard-input-check
```

The image and serial logs are written under `build/kernel/`.

## OOFS image tools

Build the formatter and checker with `make tools`. Format a 4 KiB-block image
with an explicit 32-digit volume UUID, then inspect it:

```sh
build/tools/oofs format build/example.oofs 4096 00112233445566778899aabbccddeeff
build/tools/oofs check build/example.oofs
```

The checker validates the object, directory, extent, bitmap, and receipt-tree
structure, along with allocation and journal invariants.

## Read next

- [Architecture and design principles](.agents/ARCHITECTURE.md)
- [Development plan](.agents/PLAN.md)
- [Native message ABI](docs/protocols/native_message_abi.md)
- [VFS and filesystem protocols](docs/protocols/vfs.md)
- [OOFS format and journal](docs/protocols/oofs.md)
- [Userspace runtime](userspace/README.md)
- [OOSH shell and scripting language design](docs/oosh.md)
