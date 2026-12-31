# Native Message ABI (version 1)

Status: version 1 is implemented for endpoint creation, send handles, send,
receive, receive-with-sender, poll, wait, close, blocking send, blocking
receive, process teardown, ring-3 child creation, process sleep, and device
capability syscalls. QEMU PCI config reads, bounded virtio MMIO, queue DMA validation,
and gated bus-master requests are connected to the ring-3 ABI smoke process.

## Syscall entry

A user process enters the kernel with software interrupt `int 0x80`. The
assembly stub in `kernel/boot.S` saves registers and passes them to
`SyscallDispatch`.

- `rax` selects the syscall.
- Arguments are in `rdi`, `rsi`, `rdx`, `r10`, `r8`, `r9`, in that order.
- `rax` holds the result when the kernel returns.

Every syscall uses one return format: `rax` holds a status value. `0` (`kOk`)
means success. A non-zero value is an error from the table below. Auxiliary
results, such as a ready flag or received length, go to caller-provided user
memory. The kernel validates every user pointer and length before it writes.

| Value | Operation | Arguments |
|---|---|---|
| 1 | `Yield` | none |
| 2 | `Send` | `rdi` = handle, `rsi` = buffer address, `rdx` = length |
| 3 | `Receive` | `rdi` = handle, `rsi` = buffer address, `rdx` = capacity, `r10` = output length address (u32) |
| 4 | `Poll` | `rdi` = handle, `rsi` = output ready flag address (u32) |
| 5 | `Wait` | `rdi` = handle |
| 6 | `Close` | `rdi` = handle |
| 7 | `Exit` | `rdi` = process exit status (u32; upper bits ignored) |
| 8 | `CreateEndpoint` | `rdi` = public flag (nonzero means public to userspace), `rsi` = output handle address (u32), `rdx` = output endpoint ID address (u32) |
| 9 | `OpenSendHandle` | `rdi` = endpoint ID, `rsi` = output handle address (u32) |
| 10 | `ReceiveWithSender` | Same arguments as `Receive`, plus `r8` = output sender process ID address (u32) |
| 11 | `OpenSendHandleWithOwner` | Same arguments as `OpenSendHandle`, plus `rdx` = output endpoint owner process ID address (u32) |
| 12 | `DeviceDmaAllocate` | `rdi` = device handle, `rsi` = page-aligned user virtual address, `rdx` = output IOVA address (u64) |
| 13 | `DeviceDmaFree` | `rdi` = device handle, `rsi` = user virtual address used for allocation |
| 14 | `DevicePciConfigRead` | `rdi` = device handle, `rsi` = byte offset, `rdx` = width (1, 2, or 4), `r10` = output value address (u32) |
| 15 | `DeviceMmioRead` | `rdi` = device handle, `rsi` = virtio region type (1-4), `rdx` = region-relative offset, `r10` = width (1, 2, or 4), `r8` = output value address (u32) |
| 16 | `DeviceMmioWrite` | `rdi` = device handle, `rsi` = virtio region type (1-4), `rdx` = region-relative offset, `r10` = width (1, 2, or 4), `r8` = value (u32) |
| 17 | `DevicePciSetBusMaster` | `rdi` = device handle, `rsi` = enabled (0 or 1) |
| 18 | `HeapExpand` | `rdi` = requested byte count, `rsi` = output base address (u64) |
| 19 | `RegisterFilesystemService` | `rdi` = filesystem service endpoint ID; protocol version comes from kernel launch authorization |
| 20 | `RegisterBlockService` | `rdi` = block service endpoint ID, `rsi` = kernel-issued device handle received at launch |
| 21 | `ProcessCreate` | `rdi` = 40-byte versioned request address, `rsi` = output child process ID address (u64) |
| 22 | `SleepMilliseconds` | `rdi` = duration in milliseconds (u64; 0–86,400,000) |
| 23 | `DevicePortRead` | `rdi` = device handle, `rsi` = port (u16), `rdx` = width, `r10` = writable output value address (u32) |
| 24 | `DevicePortWrite` | `rdi` = device handle, `rsi` = port (u16), `rdx` = width, `r10` = value (u32) |

An unknown syscall number returns `kInvalidSyscallNumber`.

`Yield` saves the caller's user context, makes the process runnable, and
switches to another scheduled process. When the caller resumes, `rax` is
`kOk`, like other successful syscalls; it does not retain syscall number 1.

`CreateEndpoint` creates an endpoint owned by the caller. It writes the
receive handle and the endpoint ID to the two user output addresses. The
handle has the `receive`, `wait`, and `close` rights. The endpoint ID is what
the caller puts in the reply endpoint field of service requests.
`OpenSendHandle` creates a send handle for an open endpoint. It succeeds only
when the endpoint is public to userspace or the caller has kernel privilege.
The handle has the `send`, `wait`, and `close` rights. `OpenSendHandleWithOwner`
has the same checks and additionally writes the endpoint owner's process ID to
the validated address in `rdx`. Keeping the owner result in a separate syscall
preserves syscall 9 behavior for callers that leave unused registers set.

`ReceiveWithSender` has the same blocking and fitting-message behavior as
`Receive`. On success it writes the sending process ID as a u32 to the
validated address in `r8`, in addition to the message length in `r10`. For a
blocked receive, both values are written before the receiver is woken. Sender
identity remains kernel metadata and is not added to message bytes. Processes
that do not need sender identity can continue using syscall 3.

`DeviceDmaAllocate` asks the kernel to allocate one page, map it into the
caller's address space at the requested aligned address, and map it into the
assigned device's IOMMU domain. On success the kernel writes the IOVA to the
validated output address. `DeviceDmaFree` removes the user and device mappings
and releases the kernel-owned page. Physical addresses are never returned.
`DevicePciConfigRead` reads only the assigned function's 256-byte configuration
space. Width must be 1, 2, or 4 bytes, naturally aligned, and contained in
that space. Configuration writes are not exposed by this operation.
`DeviceMmioRead` and `DeviceMmioWrite` accept only the common, notify, ISR, or
device region type parsed for the assigned virtio function. Their offset and
width must be naturally aligned and fit within the validated region and BAR.
The read output address must point to writable user memory. The kernel maps
device register pages with write-through and cache-disable flags. The smoke
process reads and writes the common feature selector; queue policy remains in
the driver.
`DevicePciSetBusMaster` changes only bit 2 of the assigned function's PCI
command register. Enabling requires a queue previously accepted by the kernel's
common-config queue-enable check for the same process and capability. Disabling
requires the driver to disable that queue first; DMA pages cannot be freed
while bus mastering remains enabled.

`DevicePortRead` and `DevicePortWrite` require a process-scoped device handle.
The kernel validates the port and width through that capability's adapter;
possession of a handle does not grant arbitrary x86 port access. The initial
PS/2 capability allows only byte accesses to controller ports `0x60` and
`0x64`. Wider accesses and every other port are denied. A read writes its
result to a validated writable user address. These operations are intended
for a ring-3 hardware module and do not enable the caller's I/O privilege
bitmap.

`HeapExpand` adds page-rounded, writable user pages at the end of the caller's
heap range and writes the first virtual address to `rsi`. The range is set by
the kernel at ELF process launch after the highest loaded segment and ends
before the reserved device-DMA window and user stack. ELF-launched modules get
an eight-page user stack; the seven-page device-DMA window is separated from
the stack by one unmapped guard page. A single request is limited to 64 MiB. It is
available only to launched user processes with an initialized heap; kernel
processes and hand-built smoke processes without a heap receive an error. The
kernel maps pages only into the caller's address space and advances the heap
break after the full extent is mapped.

`ProcessCreate` accepts a fixed 40-byte little-endian request: version u16,
reserved u16, image byte count u32, image address u64, argument count u32,
environment count u32, argument pointer-array address u64, and environment
pointer-array address u64. Version is 1; reserved must be zero. The image is a
static ELF64 executable no larger than 4 MiB. Each vector has at most 32
entries, and combined copied strings have the startup ABI's 2048-byte limit.
The kernel validates every range, copies the image and strings, creates a
ring-3 child parented to the caller, and returns its full-width process ID.
The child inherits the caller's kernel-recorded discovery endpoint, but no
other handles or capabilities. Ring-3 callers cannot request ring-0 privilege.
Applications obtain image bytes through VFS; the kernel does not read OOFS or
other filesystems for this operation. There is no wait or join API yet.

`SleepMilliseconds` blocks the calling process until the monotonic kernel timer
has advanced by at least the requested duration. The PIT timer has 10 ms
resolution, so the actual delay rounds up to the next timer tick. Zero returns
immediately; durations over one day return `kInvalidMessage`. A sleeping
process resumes with `kOk` in `rax`.

`RegisterFilesystemService` is available only to a module that the kernel
launched with trusted filesystem protocol metadata. The module supplies one
public endpoint it owns. The kernel verifies endpoint ownership, derives the
protocol version from the launch record, and sends a private
`FilesystemBindingAvailable` event to VFS. Repeating registration for the
same endpoint is idempotent; registering another endpoint from that process is
denied. The module cannot choose the version or publish a binding for another
process's endpoint.

`RegisterBlockService` accepts only a public endpoint owned by the caller and
a device handle in that caller's handle table. The kernel derives the device
identity from the handle; the service cannot choose an identity or register
another process's endpoint. Registration is idempotent for the same endpoint
and capability. The kernel publishes a private block-service binding event to
VFS with endpoint, verified owner, block protocol version, device identity,
and binding ID. VFS requires this live binding before admitting an OOFS v2
mount whose parameters name that block endpoint.

`Yield`, `Close`, and `Exit` stay as syscalls. Device operations use syscalls
because they require kernel mediation and are scoped by a device capability.
`HeapExpand` is also a syscall because it changes the caller's page mappings;
allocation policy remains in the userspace runtime.

Userspace C++ callers can use `ooos::userspace::NativeCall` from
`userspace/include/ooos/user_syscall.h`. It places up to six arguments in the
native ABI registers and returns the syscall status from `RAX`. Service
protocol codecs remain separate from this register-level helper.

## Handles

A handle is a process-scoped unsigned 32-bit integer, like a Unix file
descriptor. Handles have these rules:

- A handle number is local to one process. Another process cannot use it.
- Handles cannot be sent in messages. They are not object IDs.
- The kernel stores each handle's endpoint or device capability and rights in
  a per-process table.
- The table grows dynamically with kernel allocation. The process sets no
  fixed maximum at compile time.
- Handle numbers are never reused. After a close, the old number stays closed
  for the life of the process.
- A new process starts with no handles unless the process launcher gives it
  initial handles. See "Process launch contract".

Each handle carries a rights set:

| Right | Meaning |
|---|---|
| `send` | The holder can send messages to the endpoint. |
| `receive` | The holder can receive messages from the endpoint. |
| `close` | The holder can close this handle. |
| `wait` | The holder can use `Poll` and `Wait` on this handle. |

Each syscall checks only the right it needs: `Send` checks `send`, `Receive`
checks `receive`, `Close` checks `close`, and `Poll` and `Wait` check `wait`.
`Receive` also requires a receive handle.

A handle error has a separate value:

- `kInvalidHandle`: the number was never allocated by this process.
- `kClosedHandle`: the number was allocated and then closed.
- `kPermissionDenied`: the handle lacks the required right.

## Endpoints, ownership, and rights

An endpoint is a message queue object with one receiver. The endpoint owner is
the process that created it. An endpoint identifier encodes a table slot and a
slot generation, so a closed endpoint identifier stays stale after the slot is
reused.
The current kernel table supports 32 live endpoints. `CreateEndpoint` returns
`kQueueFull` when the table is full; endpoints are dynamically backed message
queues, but the endpoint registry itself is bounded.

- Only the endpoint owner creates the receive handle. It has the `receive`,
  `wait`, and `close` rights.
- A process creates its own send handle for an endpoint only if the endpoint is
  public to userspace, or the process has kernel privilege. A send handle has
  the `send`, `wait`, and `close` rights.
- Closing a receive handle closes the endpoint. Closing a send handle closes
  only that process's handle. It does not close the endpoint.
- A process can revoke its own access by closing its handle, like a Unix file
  descriptor.
- On process exit, the kernel frees every handle and endpoint the process owns.

## Channels and blocking

Each endpoint is a group of Go-like channels. Every sender connects to the
single reader by its own channel. Queue space is reserved per sender, so one
sender cannot fill another sender's space.

- Each sender channel holds at most 64 KiB of queued messages. Queue usage
  charges the per-message node header (16 bytes) plus the payload, so zero-
  length messages also use space. The maximum payload is
  `kMaximumMessageSize` = 64 KiB - 16 bytes, which leaves room for one header
  in an empty channel.
- Message storage can grow dynamically. One endpoint buffer is at most 64 MiB.
  The limit is a maximum, not a fixed allocation size.
- If a sender's channel is full, `Send` copies the payload into a pending
  send record and blocks the caller. The sender resumes with `kOk` when its
  message is queued, or with `kEndpointClosed` when the endpoint closes.
- Many writers can wait on one endpoint. Each waiting sender has one pending
  send. Only one reader can wait. The endpoint has one receiving process.
- Wakeup order is round-robin, as in the scheduler: waiting senders are
  promoted in arrival order. After the reader receives a message, each waiting
  sender whose pending message fits in its channel is queued and woken.
- `Poll` never blocks. `Wait` returns `kOk` when an event is ready, or blocks
  until an event or error happens.
- `Wait` does not have a timeout in version 1. A sender implements a timeout
  with a non-blocking send and a sleep, or with a higher-level message
  protocol.
- When the reader closes the endpoint, each waiting writer gets the
  `kEndpointClosed` error. Queued messages are freed.
- `Receive` blocks when no queued message fits in the caller's buffer. When a
  fitting message arrives, the kernel copies the payload into the saved buffer
  in the receiver address space, writes the length, and wakes the receiver
  with `kOk`. The receiver also wakes with `kEndpointClosed` when the endpoint
  closes. If another queued message fits, `Receive` receives the first fitting
  message in round-robin order. The lower message layer still returns
  `kBufferTooSmall` without consuming the message when only the immediate
  round-robin next message is too large.

## Message wire layout

Messages are byte sequences. The kernel transports bytes. It does not depend on
C++ structure layout, padding, or native endianness.

- Low-level requests use a simple layout: a little-endian u32 length, then the
  payload bytes.
- Higher-level requests use the bounded serialization format from
  `core/include/ooos/serialization.h` and
  `core/serialization.cpp` for the allocator-backed JSON-like value model.
  See `value_serialization.md` for its wire encoding, runtime allocator
  callbacks, and document ownership rules.
- Sender identity is not in the wire layout. The endpoint separates senders
  into distinct channels. `ReceiveWithSender` returns the sender process ID as
  kernel metadata without changing the message bytes.
- Protocol documents define payload fields, version bytes, and request IDs on
  top of this layout.

`Receive` copies the message payload into the caller buffer, checks the
capacity, and writes the byte count to the output length address. It never
writes beyond the caller buffer.

## Errors

The result value is a stable numeric status value:

| Value | Name | Meaning |
|---|---|---|
| 0 | `kOk` | Operation succeeded. |
| 1 | `kInvalidEndpoint` | Endpoint is unused or out of range (kernel-internal prototype value). |
| 2 | `kInvalidMessage` | Bad argument, bad rights, or bad buffer. |
| 3 | `kQueueFull` | Non-blocking lower-layer full-queue result. The syscall `Send` blocks instead. |
| 4 | `kQueueEmpty` | Non-blocking lower-layer empty-queue result. The syscall `Receive` blocks instead. |
| 5 | `kBufferTooSmall` | Non-blocking lower-layer small-buffer result. The syscall `Receive` blocks instead. |
| 6 | `kPermissionDenied` | Missing right, non-owner, or non-public endpoint. |
| 7 | `kInvalidHandle` | Handle number was never allocated by this process. |
| 8 | `kClosedHandle` | Handle number was allocated and then closed. |
| 9 | `kEndpointClosed` | The receiver closed the endpoint. |
| 10 | `kInvalidSyscallNumber` | Syscall number is unknown. |
| 11 | `kOutOfMemory` | Kernel allocation failed. |

## Lifetime and teardown

- A process closes a handle with `Close`. A closed handle number is never
  reused.
- Closing the receive handle closes the endpoint. All send handles to that
  endpoint become closed, and blocked senders wake with `kEndpointClosed`.
- `Exit` frees every handle and endpoint of the exiting process, removes the
  process from the scheduler, switches to the next process, and destroys the
  old address space.
- A process can hold a handle only to an endpoint that is still open. Opening
  a send handle to a closed endpoint fails.

## Process launch contract

Kernel boot code launches trusted services and applications from EROFS. In
addition, syscall 21 lets a ring-3 process create a ring-3 child from copied
ELF bytes. Both paths use the kernel process launcher and startup-info ABI.
Only kernel code can create ring-0 processes. The kernel launcher follows this
contract:

1. The launcher creates the process record and maps the child image, stack,
   and data pages in the child address space.
2. The launcher may create initial handles in the child handle table. These
   can be endpoint handles or kernel-assigned device capability handles. The
   launcher owns the endpoints, or creates send handles for the child. Handle
   numbers start at 0 in creation order. Every initial handle must still be
   open at launch.
3. The launcher calls the process launcher with the child process, entry point,
   stack top, startup info address, and discovery endpoint ID. The launcher
   writes the startup info block through a memory writer. The kernel writer
   switches to the child address space.
4. The launch routine sets the first user context and enqueues the process.
   The first run starts at the entry point with the stack top.

Startup info version 2 is little-endian:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Version (2). |
| 4 | 4 | Initial handle count. |
| 8 | 4 | Discovery service public endpoint ID (0 means none). |
| 12 | 4 * count | Initial handle numbers, in handle order (0, 1, 2, ...). |

The block size is `12 + 4 * handle_count` bytes. Version 3 has the same prefix
and appends an 8-byte trusted peer process ID after the initial handles. The
kernel emits version 3 only when it binds the child to a live peer process;
version 2 remains the default for services without that binding. Version 4 is
used for C applications and keeps the same prefix, then always includes an
8-byte trusted-peer field (zero when none was assigned) and this 24-byte
extension:

| Extension offset | Size | Field |
|---|---:|---|
| 0 | 4 | `argc` |
| 4 | 4 | environment entry count |
| 8 | 4 | `argv` vector offset from startup block |
| 12 | 4 | environment vector offset from startup block |
| 16 | 4 | string-table offset from startup block |
| 20 | 4 | string-table byte count |

Each vector contains `count + 1` little-endian u64 child virtual addresses and
ends in a null pointer. The string table stores the argument and environment
strings as NUL-terminated byte strings; vector pointers refer to those strings
inside the startup block. Counts are each limited to 32, combined string bytes
to 2,048, and the complete block to 4,096 bytes. The kernel rejects null
string entries and unterminated strings. A v4 block is emitted only when the
launcher is given application arguments; ordinary service launches retain
versions 2 and 3.

The whole block must be in writable user memory of the child. A user process
reads the discovery endpoint ID and calls
`OpenSendHandle` to get a send handle to the discovery service.
The discovery service handoff is documented in
`docs/protocols/service_discovery.md`. Device handles cannot be used with
endpoint operations and are resolved only by device syscalls. The boot image
reader capability is documented in
`docs/protocols/boot_image_capability.md`.

The trusted peer process ID is written only by the kernel launcher and cannot
be supplied by a client. A service that receives version 3 can compare it
against the sender ID returned by `ReceiveWithSender` to restrict requests to
the configured peer. OOFS and EROFS use this for their VFS-only request
boundaries; virtio-blk uses it to accept requests only from OOFS.

The VFS receives one private receive handle in its initial handle list for
kernel process-exit events. The endpoint ID is not published to clients. Its
event loop polls the private handle alongside its public request endpoint.

`Exit` accepts a u32 process status in `rdi`; upper bits are ignored. The
kernel records the status and includes it in the private `ProcessExited` event
payload after the u64 process ID. Subscribed services can observe the status.
A general parent-facing process wait/reap API is not implemented yet.

First-run register state:

- All 15 general registers start at zero, except `rdi`.
- `rdi` holds the startup info block address.
- `rip` holds the entry point and `rsp` holds the stack top.
- `cs` is `0x23`, `ss` is `0x2B`, and `rflags` is `0x202` (interrupts enabled).

Launch errors:

- `kInvalidProcess`: unknown process, zero entry point, or zero stack top.
- `kInvalidStartupInfo`: zero startup info address, missing writer, or a failed
  write to child memory.
- `kInvalidState`: the process is not new and runnable, it was already
  launched, or an initial handle was closed before launch.

A failed launch leaves the process without a valid context and not enqueued.
The launcher must close the child handles and destroy the process record.

## Implementation status

Implemented:

- Handle table with dynamic growth, never-reused handle numbers, per-handle
  rights, separate bad-handle errors, and host tests
  (`tests/unit/kernel/handle_test.cpp`).
- Separate per-process handle tables indexed by process ID
  (`ProcessHandleTables` in `kernel/include/ooos/handle.h`).
- Endpoint table with public flag, slot generations, per-sender channels,
  64 KiB per-sender space, 64 MiB endpoint limit, and dynamic message storage
  (`kernel/message.cpp`, `tests/unit/kernel/message_test.cpp`).
- `NativeMessages` connects handles to endpoints: `CreateEndpoint`,
  `OpenSendHandle`, `Send`, `Receive`, `Poll`, `Wait`, `CloseHandle`, and
  `DestroyProcess` (`kernel/native_messages.cpp`,
  `tests/unit/kernel/native_messages_test.cpp`).
- Syscalls 1-24 in `kernel/kernel.cpp` and `kernel/syscall_handler.cpp`, including handle-based
  messaging, bounded device operations, heap growth, trusted service binding,
  ring-3 `ProcessCreate`, and timer-based process sleep, with uniform status returns and
  `kInvalidSyscallNumber`.
- Blocking `Send` with a sender waitlist, round-robin promotion, and
  `kEndpointClosed` delivery to waiting senders.
- Blocking `Receive` with kernel copy into the receiver address space.
- Full saved user register context per process, so a blocked syscall resumes
  with the correct general registers and `rax` result.
- Host tests for blocked send promotion, close waking waiting senders, blocked
  receive delivery, and sender exit while blocked.
- A QEMU user-mode smoke exchange that includes a blocking `Receive`
  completed by a sender in another process.
- Kernel-only process launch contract with the startup info block, first-run
  register state, and initial handle handoff
  (`kernel/include/ooos/process_launch.h`,
  `tests/unit/kernel/process_launch_test.cpp`).
- Extracted syscall handler with host tests for malformed buffers, stale
  handles, unknown syscall numbers, and normal and blocking flow
  (`kernel/include/ooos/syscall_handler.h`,
  `tests/unit/kernel/syscall_handler_test.cpp`).
- QEMU user-mode smoke checks for malformed length, malformed buffer,
  never-allocated handle, closed handle, and unknown syscall number. The user
  program checks each `rax` result and stops on a mismatch. The boot check
  searches for the serial rejection markers.
- `CreateEndpoint` writes both the receive handle and the endpoint ID; a
  QEMU user process uses the ID as its reply endpoint.
- Startup info block version 2 carries the discovery service endpoint ID, so a
  user process can ask the discovery service for other services.
- This specification.

Not yet implemented:

- None for the version 1 native message ABI.
