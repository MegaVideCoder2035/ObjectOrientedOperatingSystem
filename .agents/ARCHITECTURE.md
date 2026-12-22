# OOOS Architecture

## Purpose and status

OOOS is a 64-bit x86 operating system built around objects that communicate by
messages. The kernel provides protection, scheduling, memory management, and a
small message-oriented native API. Most operating-system policy belongs in
processes, including device drivers, filesystems, the VFS, and window manager.

This document describes the intended architecture. The current repository is
only a bootable foundation: GRUB loads a Multiboot kernel, `boot.S` enters
64-bit mode with identity-mapped pages covering the first GiB, and `kernel.c`
prints to COM1 and VGA. The existing kernel is C; new kernel and userspace
components are intended to move to freestanding C++20. The current boot path
does not yet provide processes, privilege separation, interrupts, or messages.

## Architectural boundaries

### Hardware and boot

The initial target is x86-64 under GRUB and QEMU. The boot assembly establishes
the CPU state required by the kernel entry point and passes boot information to
the kernel. Kernel initialization validates that information, initializes
serial diagnostics, memory management, interrupt handling, and the scheduler,
then creates the root kernel process and initial system processes.

Hardware-specific code is isolated behind kernel interfaces. Every device
driver is a separately built kernel module under `module/`, delivered as an
ELF or PE executable and loaded as a kernel-level process. Drivers own a device
or coherent device class and exchange messages with the kernel and clients.
Driver code is not integrated into the kernel implementation. Early boot may
use only minimum hardware setup and must hand off to module drivers.

Boot initializes minimum kernel mechanisms, locates and mounts EROFS, then
loads essential modules and starts other services. EROFS (Essential Read-Only
Filesystem) is a read-only filesystem subsystem included with the kernel and
the first filesystem mounted in the VFS. It carries essential boot modules and
their dependencies. Only after EROFS is mounted may other filesystems be
initialized and mounted. Optional modules may be loaded from any later mounted
filesystem.

### Shared core logic

Pure logic shared by the kernel and userspace lives in `core/`. Core code does
not depend on kernel headers, privileged instructions, hardware, or syscalls.
It contains the freestanding runtime helpers (`memcpy`, `memmove`, `memset`,
`memcmp`, `memchr`, and the common `str*` functions) and the abstract memory
allocator. The kernel and future userspace cstdlib compile the same sources and
supply only the runtime adapters.

The abstract allocator manages one contiguous arena supplied through a
`MemoryProvider` callback, so it does not know how pages are requested. It
tracks 1 KiB and 1 MiB chunks with bitsets. Requests up to 800 bytes use a small
portion ledger without rounding request sizes to chunk size. Requests above 800
bytes and below 900 KiB round up to whole KiB chunks and use linear search over
the KiB bitset. Requests at or above 900 KiB round up to whole MiB chunks and
use linear search over the MiB bitset. Ledger memory comes from the large
allocator in 4 KiB slabs. The ledger defragments by merging adjacent free
portions when its portion count grows to at least twice the count after the
previous defragmentation, or when no suitable portion exists. If defragmentation
fails, the ledger adds another large slab. The bitsets themselves are reserved
from the start of the arena. Currently the kernel adapter
(`kernel/kernel_allocator.cpp`) uses a fixed 8 MiB BSS arena; a later increment
can reserve the arena from Multiboot-managed physical memory.

### Kernel

The kernel is a small mechanism layer. Its responsibilities are:

- CPU setup, interrupt and exception dispatch, and context switching.
- Physical and virtual memory allocation and address-space isolation.
- Process creation, process identity, parent relationships, and privilege
  enforcement.
- Message endpoint ownership, buffered message transport, event notification,
  polling, waiting, and message delivery.
- Object metadata and field access checks, including immutable fields.
- Basic synchronization objects needed to coordinate processes.
- A minimal boot-time system process launcher and fatal-error reporting.

The kernel should not parse ordinary filesystem formats, implement window
policy, or expose a growing collection of operation-specific system calls.
Those belong in separately loaded service modules and are reached through
messages. EROFS is the bootstrapping exception: its minimal read-only
implementation is part of the kernel so the loader can read essential modules
before other filesystem drivers exist. Keep its parser isolated behind a
narrow interface from kernel mechanisms.

### Processes and objects

Every process, file, device, synchronization primitive, and other addressable
entity is represented as an object. An object has an identity, a parent (except
the root kernel thread), fields, and message endpoints as appropriate. A
process is an object with executable state, an address space, scheduling state,
and a privilege level.

Fields have JSON-like values: integers, byte strings, lists, or maps whose keys
are strings and whose values are objects/values. Public fields can be read by
all processes. Private fields are readable by the object itself and by
kernel-level processes. An object process may update its own mutable fields;
its parent may update its fields as well. Immutable fields reject later
updates. The kernel enforces these rules at the field access boundary rather
than relying on service cooperation.

This object model does not require every object to be a process. A file or
device may be represented by metadata in the kernel while a process owns its
behavior. The kernel must define object identity and lifetime independently
from any particular in-memory C++ class layout.

## Native message API

The native process interface has four message operations: send, receive, poll,
and wait. Yield, close, and exit are also native syscalls. Sending and
receiving are the only operations that transfer message bytes. Poll reports
whether events are available without sleeping. Wait blocks the caller until a
relevant event is available. Message receipt and successful message delivery
each produce an event. The kernel schedules a waiting process when its event
becomes available. Add new message protocols instead of new syscalls; add a
syscall only to send or manage messages.

Messages are byte sequences. The kernel transports and bounds them; it does not
interpret application payloads. Protocols define their own encoding and
versioning. Higher-level system services use a compact binary encoding of the
JSON-like values described above. Raw byte messages remain available for
streaming data and compatibility interfaces.

Handles are process-scoped integers like Unix file descriptors. Each process
has a handle table that grows dynamically, and handle numbers are never reused.
Each handle holds an endpoint reference and a rights set: send, receive, close,
and wait. Handles cannot be sent to another process. An endpoint has one
receiver, which owns the receive handle and can close the endpoint. Other
processes create send handles only when the endpoint is public to userspace or
the process is kernel-level.

Each endpoint is a group of Go-like channels: every sender connects to the
single reader by its own channel, and space is reserved per sender. Buffers
grow dynamically up to 64 MiB. When a channel is full, Send blocks until the
receiver receives a message or an error occurs. Many writers can wait; only one
reader can wait. Wakeup order is round-robin. If the buffer is too small for
the next message, Receive blocks. The exact syscall register layout, status
values, and wire rules are in `docs/protocols/native_message_abi.md`.

All syscalls return one status value in `rax`: zero for success, or a stable
error code. Auxiliary output goes to validated user buffers. System services
define request identifiers and payload schemas. Low-level message payloads use
a length-prefixed byte layout; higher-level payloads use the bounded
serialization format. Sender identity is not part of the wire layout.

The kernel now implements handle-based endpoints and syscalls 1-9, including
`CreateEndpoint` and `OpenSendHandle`, per-sender 64 KiB channels, dynamic
message storage, endpoint teardown, blocking `Send` with a sender waitlist,
and blocking `Receive` with copy into the receiver address space. The process
context now saves all user general registers and the iretq fields so a blocked
syscall resumes with its result in `rax`. Syscall argument checks and handle
dispatch live in `kernel/syscall_handler.cpp`, with host tests. The
kernel-only process launch contract is decided and implemented: the launcher
installs initial handles in the child table, writes a startup info block, and
starts the child with only `rdi` set to that block address. Version 1 has no
user launch syscall.

## Privilege and object hierarchy

There are user-level and kernel-level processes. Drivers are kernel-level
processes. A kernel-level process cannot have a user-level parent; this
invariant is checked at process creation. The root kernel thread is the root of
the object tree. Children inherit a parent identity, but do not automatically
inherit mutable access to unrelated objects.

Handles are capabilities scoped by the kernel. Possessing a handle grants only
the operations and visibility represented by that handle; object field rules
and privilege checks are still enforced. The implementation must avoid
exposing kernel pointers or treating object IDs as authorization by themselves.

## System services

### VFS and filesystems

The VFS is a tree of folder and mount objects. A mount request is sent to the
folder object where the mount is requested. The VFS routes filesystem work to
the process implementing that filesystem. Filesystem drivers parse their own
formats and answer VFS messages; the kernel does not contain per-format logic.
Path lookup, mount traversal, permissions, and error propagation are VFS
responsibilities and must have defined message protocols.

The native filesystem stores files as JSON-like binary dictionaries, allowing
metadata and content to coexist as fields. Compatibility filesystems represent
their file contents as one byte-string field and may expose synthesized
metadata. File size and contents are mutable fields subject to permissions.
Permissions are stored as fields on file objects and interpreted by the
filesystem/VFS service, with the kernel enforcing the access-control boundary
where required.

EROFS is mounted first and supplies executable bytes to the module loader.
After it is available, the VFS can start filesystem modules and mount their
volumes. Native, FAT, and EXT filesystem implementations are modules and own
format parsing; EROFS is the only in-kernel filesystem subsystem.

### Modules and source layout

`module/` contains separately built kernel-level services and device drivers.
Each module has an explicit entry point and message protocol, is linked as an
ELF executable initially (PE may be supported by the loader later), and is
loaded from EROFS when essential or another filesystem when optional.
`userspace/` contains user-level applications and libraries. The loader
validates executable images and grants modules only capabilities needed for
their device or service role.

### Drivers and devices

Each driver module process owns one device or a coherent device class. It receives
requests from kernel services and, where appropriate, user processes. Driver
protocols describe initialization, capabilities, request/reply formats,
timeouts, and device failure reporting. The VGA driver is an early display
target; COM1 remains the standard debug log path and must be usable before the
general logging service is available.

### Window system

The window system is a set of message-driven services. A window manager accepts
application requests and coordinates display and input drivers. Layout is
tiling-based rather than desktop-based. Window management policy belongs in
the window manager; device programming belongs in drivers. Window creation,
focus, resize, input, and close are events/messages with documented payloads.
The window manager is a userspace service module supporting terminal-emulator
and graphical windows. Creating a terminal-emulator window starts a shell
process attached to that window's terminal streams. Graphical windows expose
drawing and input events through a documented protocol; applications do not
program VGA hardware directly.

### Executables and compatibility

ELF is the primary executable format. PE is a secondary format handled by a
loader service or a clearly isolated loader component. Executable loading
validates headers, segments, address ranges, and entry points before a process
can run.

POSIX compatibility is provided by C/C++ wrappers over the native message API.
WinAPI compatibility is a longer-term goal. Compatibility layers must not
become alternate kernel APIs; they translate established compatibility
semantics into native objects and messages.

## Build and runtime structure

The current build uses the in-repository LLVM/LLD toolchain, Make, GRUB, and
QEMU. Keep boot assembly and kernel mechanisms under `kernel/`, pure shared
logic under `core/`, module sources under `module/`, and userspace application
sources under `userspace/`. Build
modules as independent ELF or PE executables and package essential modules in
EROFS. The kernel image and debug
symbols should be emitted as separate build artifacts. COM1 output is the
early diagnostic channel; later logging may route messages to a log service
while retaining a low-level panic path.

## Decisions to settle during implementation

The philosophy establishes the model but not every ABI detail. The version 1
native message ABI is decided and recorded in
`docs/protocols/native_message_abi.md`: handle model, rights, per-sender
channels, blocking and close behavior, status values, and message wire rules.
The initial boot-service discovery contract still remains to be specified.
Record later choices in protocol documentation and cover them with tests.
