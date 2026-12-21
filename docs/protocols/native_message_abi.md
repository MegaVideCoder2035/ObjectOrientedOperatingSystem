# Native Message ABI (prototype)

Status: prototype. This document records the current kernel behavior in
`kernel/include/ooos/message.h`, `kernel/include/ooos/syscall.h`, and
`kernel/kernel.cpp`. It is not a frozen ABI. Milestone 4 of `.agents/PLAN.md`
still requires capability handles, endpoint rights, a waiter queue, explicit
receive capacity, and a stable error table.

## Syscall entry

The user process enters the kernel with the `syscall` instruction. The current
stub in `kernel/boot.S` saves registers and passes them to `SyscallDispatch`.
The syscall number is in `rax`, arguments are in `rdi`, `rsi`, and `rdx`, and
the result is written back in `rax`.

| Value | Operation | Arguments |
|---|---|---|
| 1 | `Yield` | none |
| 2 | `Send` | `rdi` = endpoint, `rsi` = user buffer address, `rdx` = length |
| 3 | `Receive` | `rdi` = endpoint, `rsi` = user `Message` address |
| 4 | `Poll` | `rdi` = endpoint |
| 5 | `Wait` | `rdi` = endpoint |
| 6 | `Close` | `rdi` = endpoint |
| 7 | `Exit` | none |

Unknown syscall numbers return the value of `MessageStatus::kInvalidMessage`.

## Endpoints and messages

Endpoints are currently identified by a raw index from 0 to 15. This is a
prototype limitation: the index is not a process-scoped capability handle.
`EndpointTable::Create()` assigns an unused slot and records its owner.
`Close()` rejects a non-owner with `kPermissionDenied`. `CloseOwned()` closes
all endpoints of an exiting process.

Each endpoint has a queue of 4 messages. One message holds:

- `sender`: `ObjectId` (32-bit unsigned) of the sending process.
- `length`: 32-bit unsigned byte count.
- `bytes`: up to 64 bytes.

`Send` copies the user bytes into the queue. It rejects a null buffer or a
length over 64 with `kInvalidMessage`, and rejects a full queue with
`kQueueFull`. `Send` does not block. The kernel checks that the user buffer is
mapped with user permission; otherwise it returns `kPermissionDenied`.

`Receive` copies the oldest message from the queue into the user `Message`
buffer. The kernel currently checks only that the `Message` structure fits in a
user-mapped range. It rejects a non-owner with `kPermissionDenied` and an empty
queue with `kQueueEmpty`. The current implementation copies the in-kernel C++
`Message` structure layout. A stable ABI must replace this with an explicit
wire layout.

`Receive` returns message length and sender identity through the `Message`
structure. A stable ABI must make both explicit fields returned through
validated user buffers.

## Poll and Wait

`Poll` is non-blocking. On success it writes `1` to `rax` when the endpoint has
a queued message and `0` when the endpoint is empty. On error it returns the
message error value.

`Wait` checks for a queued message. If one exists, it returns `1`. If the queue
is empty, it records the caller as the endpoint waiter and blocks the caller
through the scheduler. A later successful `Send` to that endpoint wakes the
waiter and clears the waiter slot.

Current prototype limits:

- One waiter per endpoint. A second waiter replaces the stored waiter.
- The waiter does not re-check the queue after wakeup in the same call path.
- `Wait` does not distinguish a timeout or cancellation.
- `Wait` and `Poll` share the same non-blocking check before blocking.
- There is no explicit receive capacity argument; the caller must provide a
  full `Message` structure.

## Errors

The result value is the numeric `MessageStatus` value:

| Value | Name | Meaning |
|---|---|---|
| 0 | `kOk` | operation succeeded |
| 1 | `kInvalidEndpoint` | endpoint is unused or out of range |
| 2 | `kInvalidMessage` | bad buffer, bad length, or unknown syscall |
| 3 | `kQueueFull` | endpoint queue is full or no endpoint slot is free |
| 4 | `kQueueEmpty` | receive found no message |
| 5 | `kBufferTooSmall` | reserved; not used by the current message ABI |
| 6 | `kPermissionDenied` | caller does not own the endpoint or buffer is not user-mapped |

`Poll`, `Wait`, and `Receive` use the return value directly; `Send` and
`Close` return status values. `Yield` switches process context without setting
a result. A stable ABI must define which values are returned in `rax` and
whether any error is also delivered as an event.

## Lifetime and teardown

`Exit` closes every endpoint owned by the exiting process, removes the process
from the scheduler, switches to the next process, and destroys the old address
space. Closing an endpoint clears its queue and waiter. A stable ABI must also
define behavior for messages queued to a closed endpoint and for waiters whose
endpoint or process disappears.

## Open decisions

The following decisions are still open and belong in a future version of this
document:

- Endpoint handles scoped to a process instead of raw endpoint indexes.
- Rights for send, receive, close, and wait.
- Maximum queue capacity, maximum message size, and back-pressure.
- Multiple waiters or a stable error for multiple waiters.
- Explicit receive capacity and length arguments.
- Cancellation, timeout, and close-while-blocked behavior.
- Version and request ID fields for service payloads.
- A stable wire layout for the receive result.
