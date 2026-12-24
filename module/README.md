# Kernel modules

Module source lives under this directory and follows
[`docs/protocols/module_abi.md`](../docs/protocols/module_abi.md). The current
build target is a minimal freestanding ELF64 ABI smoke image:

```sh
make -C module
```

The output is `build/module/abi_smoke.elf`. Kernel builds package it in the
embedded EROFS image. Boot maps it into a user address space, then starts it as
a short-lived ring-3 process to exercise startup info and the process exit
syscall. The smoke module registers its public endpoint through discovery;
process exit removes the registration automatically.
