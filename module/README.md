# Kernel modules

Module source lives under this directory and follows
[`docs/protocols/module_abi.md`](../docs/protocols/module_abi.md). The current
build target is a minimal freestanding ELF64 ABI smoke image:

```sh
make -C module
```

The output is `build/module/abi_smoke.elf`. Kernel builds package it in the
embedded EROFS image. Boot maps it into a temporary address space, then starts
it as a short-lived kernel process to exercise the entry ABI. Loaded modules
currently have no service registration syscall.
