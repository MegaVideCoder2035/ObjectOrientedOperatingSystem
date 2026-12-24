# Kernel modules

Module source lives under this directory and follows
[`docs/protocols/module_abi.md`](../docs/protocols/module_abi.md). The current
build targets are freestanding ELF64 images:

```sh
make -C module
```

The output includes `build/module/abi_smoke.elf` and
`build/module/discovery.elf`. The ABI smoke image is packaged in EROFS and
started as a ring-3 process. The discovery service image is built and checked
for a writable BSS segment; boot packaging and launch are the next increment.
Both use the module ABI entry point and kernel syscalls only.
