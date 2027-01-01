# Ring-3 modules

Services and drivers live under `module/` and build as independent freestanding
ELF64 programs. They use the native message ABI and request privileged device
operations through kernel-assigned capabilities.

The boot image includes discovery, VFS, EROFS, OOFS, virtio-blk, VGA text,
virtual terminal, keyboard, and PS/2 keyboard modules. The VFS owns the global
filesystem namespace; one driver process serves each filesystem type. OOFS
uses the block service for persistent reads, writes, and flushes.

Build all modules with:

```sh
make -C module all
```

The ELF64 entry and startup contract is documented in
[`docs/protocols/module_abi.md`](../docs/protocols/module_abi.md). Service
message formats are described in the corresponding files under
[`docs/protocols/`](../docs/protocols/).
