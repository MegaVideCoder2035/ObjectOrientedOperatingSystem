# Userspace runtime

The native userspace library is a freestanding C/C++ runtime built as
`build/userspace/libooos_userspace.a`. It supplies process startup and
environment vectors, `malloc`/`calloc`/`realloc`/`free`, common memory and
string functions, integer conversion, sorting and searching, and bounded
`printf` formatting.

File descriptors and stdio use VFS messages. The library includes `open`,
`close`, `read`, `write`, positional I/O, seeking, directory iteration,
`stat`/`fstat`, and path removal. `FILE` streams provide buffering and the
usual file operations. Standard output and error use the virtual terminal;
standard input receives canonical lines from the keyboard service.

The object-transaction helpers begin, commit, abort, and query saves. Query
results include the VFS-computed request fingerprint and durable outcome.
`CreateProcess` reads an ELF through VFS and asks the kernel to start it as a
ring-3 child. `SleepForMilliseconds` uses the kernel timer service.

Build the library and smoke applications with:

```sh
make -C userspace all
make -C userspace libc_smoke
make -C userspace console_demo
```

The root [README](../README.md) documents QEMU demos and checks. Public
interfaces are under `userspace/include/`; implementations are under
`userspace/libc/`.
