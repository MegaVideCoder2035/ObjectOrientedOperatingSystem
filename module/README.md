# Kernel modules

Module source lives under this directory and follows
[`docs/protocols/module_abi.md`](../docs/protocols/module_abi.md). The current
build target is a minimal freestanding ELF64 ABI smoke image:

```sh
make -C module
```

The output is `build/module/abi_smoke.elf`. Kernel builds package it in the
embedded EROFS image. Boot maps it into a user address space, then starts it as
a ring-3 process. The smoke module registers its public endpoint through
discovery, echoes one bounded request, and exits. Process exit removes the
registration automatically.
