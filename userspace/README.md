# Userspace applications and runtime

User applications and libraries belong under this directory. The first
`stdlib` subset exports `malloc`, `calloc`, `realloc`, and `free` from
`libc/stdlib.cpp`, plus in-place `qsort` and `bsearch`. The userspace target
also compiles `core/runtime.cpp` and `core/allocator.cpp`; `include/string.h`
exposes the shared memory and string helpers. `make -C userspace` packages
these objects as `build/userspace/libooos_userspace.a`. The reusable
`ooos/user_syscall.h` wrapper uses the native six-argument register ABI and is
used by the heap adapter. Each process gets its own contiguous user heap range,
which grows through syscall 18 (`HeapExpand`). Heap extents are mapped only
into that process. The runtime places a `core::Allocator` over each extent and
links the allocator pools in the process heap; C allocation metadata stays in
userspace.

The allocator requests new extents only when existing pools cannot satisfy an
allocation. Each pool includes one metadata page followed by an arena whose
size is a whole MiB. There is no userspace heap shrink yet. `malloc(0)` and
zero-sized `calloc` return null. `free(nullptr)` is a no-op. `realloc` keeps
the old block when growth fails; a zero-size request frees it and returns
null. Allocation failure returns null. The application build and broader
runtime ABI are still being established. Kernel
startup still has hand-written machine-code smoke processes; replacing them
with repository-built ELF applications remains planned work.
