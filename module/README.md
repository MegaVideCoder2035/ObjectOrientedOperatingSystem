# Kernel modules

Module source lives under this directory and follows
[`docs/protocols/module_abi.md`](../docs/protocols/module_abi.md). The current
build target is a minimal freestanding ELF64 ABI smoke image:

```sh
make -C module
```

The output is `build/module/abi_smoke.elf`. Kernel builds package it in the
embedded EROFS image and boot validates and maps it into a temporary address
space. The module is not started as a process yet. Loaded modules currently
have no service registration syscall.
