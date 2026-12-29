# Userspace applications and runtime

User applications and libraries belong under this directory. The first
`stdlib` exports `malloc`, `calloc`, `realloc`, `free`, `getenv`, integer
conversion and numeric helpers, `exit`, `_Exit`, `abort`, `qsort`, and
`bsearch`. `errno` is
process-local and currently single-threaded. The startup decoder accepts
legacy service blocks and application startup-info v4; `crt_entry.cpp` calls
`main(argc, argv)` and exports `environ`. The userspace target also compiles
`core/runtime.cpp` and `core/allocator.cpp`; `include/string.h` exposes the
shared memory and string helpers. `make -C userspace` packages
these objects as `build/userspace/libooos_userspace.a`. The reusable
`ooos/user_syscall.h` wrapper uses the native six-argument register ABI and is
used by the heap adapter. Each process gets its own contiguous user heap range,
which grows through syscall 18 (`HeapExpand`). Heap extents are mapped only
into that process. The runtime places a `core::Allocator` over each extent and
links the allocator pools in the process heap; C allocation metadata stays in
userspace. Host tests exercise allocation and sort/search APIs with a
test-only heap-growth provider, plus buffered stdio reads and position
handling through an in-memory file backend; the production library still
calls syscall 18.

The allocator requests new extents only when existing pools cannot satisfy an
allocation. Each pool includes one metadata page followed by an arena whose
size is a whole MiB. There is no userspace heap shrink yet. `malloc(0)` and
zero-sized `calloc` return null. `free(nullptr)` is a no-op. `realloc` keeps
the old block when growth fails; a zero-size request frees it and returns
null. Allocation failure returns null. `make -C userspace libc_smoke` builds a
small static ELF against the archive; the kernel packages it in EROFS and
launches it through the normal ELF/process path. Its QEMU smoke checks startup
arguments, environment, allocation, reallocation, string comparison, sorting,
and successful exit. The runtime also implements `open`, `close`, `read`,
`write`, `pread`, `pwrite`, and `lseek` through discovery and VFS object
protocol v4. `opendir`, `readdir`, `rewinddir`, and `closedir` use paged VFS
directory listings and release unfinished cursors. `stat` and `fstat` provide
a small fixed-width metadata view for
regular files: size, VFS file identity, mount instance, kind, link count, and
OOOS revision. Timestamp and ownership fields are deferred. The identity and
mount fields can map to POSIX `st_ino`/`st_dev` or Windows file-index/volume
metadata; this is source-level compatibility, not a Windows CRT binary ABI.
The descriptor table grows through the userspace allocator. `open` currently
accepts absolute paths rooted at the global VFS root. Directory APIs currently
use absolute paths as well. `O_RDONLY`, `O_WRONLY`,
`O_RDWR`, `O_APPEND`, `O_CREAT`, `O_EXCL`, and `O_TRUNC` are implemented over
VFS v4. Reads and writes return at most the VFS 12 KiB range limit per call.
EROFS writes return `EROFS`. User ELFs also have bounded
`snprintf`/`vsnprintf` for strings, characters, signed and
unsigned integers, octal/hexadecimal output, pointers, width, precision, and
alignment. Floating-point and `%n` conversions are unsupported. File streams
provide dynamic buffering, `fopen`/`fclose`, `fflush`, `fread`/`fwrite`,
`fseek`/`ftell`, `fgetpos`/`fsetpos`, EOF/error indicators, and `fprintf`.
Modes `r`, `r+`, `w`,
`w+`, `a`, and `a+` are supported, including `b` markers. `fgetc`, `getc`,
`getchar`, `ungetc`, and `fgets` read regular file streams. Startup initializes
`stdin`, `stdout`, and `stderr`; `stdout` is line-buffered, `stderr` is
unbuffered, and `printf`, `vprintf`, `putchar`, `fputs`, and `puts` write
through the discovered `vterm` service. `write(1, ...)` and `write(2, ...)` use
the same message path. The terminal client verifies discovery and reply sender
ownership. `stdin` and descriptor 0 use canonical line input from VTerm,
backed by the logical keyboard service. Enter completes a line, backspace
edits it, and VTerm echoes ASCII input. User ELFs currently use
`-mcmodel=large` because their link address lies far outside the small model's
RIP-relative range. Integer
conversions set `EINVAL` for invalid bases and saturate with `ERANGE` on
overflow. `atoi`, `abs`, and `labs` also saturate and set `ERANGE` when their
result type cannot represent the mathematical result. Exit status is passed
to syscall 7
and included in private process-exit events, though no parent-facing wait API
exists yet. A QEMU monitor-driven test exercises canonical keyboard input by
loading a small `fgets` program from OOFS. Other kernel startup smoke processes
still use hand-written machine code; migrating those is separate from the libc
smoke application.

The application runtime exposes `ooos::userspace::CreateProcess`, backed by
native syscall 21. The caller first reads an ELF through VFS, then passes the
image and bounded argument/environment vectors. The kernel copies those inputs,
validates and maps a static ELF64 image, and starts a ring-3 child parented to
the caller. The child inherits the kernel-recorded discovery endpoint and no
additional capabilities. The syscall cannot create ring-0 processes. The
root `make demo` target seeds `console_demo.elf` onto OOFS and the boot-time
libc smoke application launches it from `/storage/console.elf`.
