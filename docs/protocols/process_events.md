# Kernel event framework

The kernel emits typed events to services that the kernel has explicitly
subscribed. A subscription is bound to an endpoint and its verified owner; it
is not a public broadcast and cannot be created by an ordinary process. The
kernel event dispatcher uses normal message queues and does not block a
publisher when a recipient is slow.

## Wire envelope

All fields are little-endian. The fixed 12-byte header is followed by the
declared payload:

| Offset | Size | Field |
|---|---:|---|
| 0 | 1 | Version, currently `1` |
| 1 | 1 | Event kind |
| 2 | 2 | Payload length |
| 4 | 8 | Nonzero sequence number |
| 12 | variable | Event payload, at most 1,044 bytes |

Unknown versions, kinds, lengths, or zero sequence numbers are invalid. The
shared codec is `core/include/ooos/kernel_event_protocol.h`. The larger event
bound supports one complete credential snapshot with up to 128 user tokens
and 128 process tokens; other event kinds retain their existing exact payload
sizes.

## Event kinds

| Kind | Payload |
|---|---|
| `1` ProcessExited | Exited process ID, u64 and nonzero; exit status, u32 |
| `2` FilesystemBindingAvailable | Endpoint ID u32, owner process ID u64, filesystem protocol version u16, reserved u16 zero, binding ID u64 and nonzero |
| `3` BlockServiceBindingAvailable | Endpoint ID u32, owner process ID u64, block protocol version u16, reserved u16 zero, kernel-issued device identity u64, binding ID u64; all identity fields are nonzero |
| `4` DeviceInterrupt | Kernel-issued device identity u32, IRQ line u8 from 0 to 15, three reserved zero bytes |
| `5` ProcessCredentialsAvailable | Process ID u64, user ID u64, user-token count u16, process-token count u16, then each token set as u32 token IDs |

Process-exit notifications let subscribed services release state owned by an
exited client and observe its u32 exit status. The status is supplied to
syscall 7 in `rdi`; upper bits are ignored. A parent-facing wait/reap API is
not implemented yet. The filesystem-binding event carries kernel-verified routing
metadata; it does not make the endpoint directly callable by applications.
VFS still validates that an incoming binding event is from the kernel sender.
The block-service event is emitted only after the kernel verifies that the
service owns the public endpoint and that its supplied handle names a
kernel-issued device capability. The device identity is the kernel capability
identity, not a client-supplied device number.
The device-interrupt event is sent only to a kernel-subscribed device service
endpoint. IRQ handlers publish into the bounded deferred queue; the normal
timer/syscall event pump delivers messages after interrupt acknowledgement.
The PS/2 module receives IRQ1 notifications, then reads controller status and
data through its scoped port capability. The kernel does not read scan bytes.
The process-credential event is sent only to VFS. It contains the process's
kernel-owned user ID, launch-time user-token snapshot, and delegated
process-token snapshot. The event is published after a child launch and when
VFS subscribes, which seeds VFS with all currently live user processes. VFS
accepts only the kernel sender, stores the snapshot by process ID, rejects a
conflicting duplicate, and removes it on the corresponding process-exit
event. Process IDs are not reused during a kernel lifetime.

## Delivery and backpressure

Subscriptions and pending deliveries have fixed kernel bounds. Publishing
copies each matching event into a bounded deferred-delivery queue. The kernel
pumps nonblocking delivery before processing user syscalls. A full recipient
queue leaves that delivery pending, so other subscribers can continue. Closed
endpoints remove their subscription and pending deliveries.
If the kernel pending queue is full, publish fails and the kernel reports the
condition; publishers must not wait while holding process-exit or device
configuration state. A later protocol revision should add an explicit
resynchronization mechanism before service subscriptions can be managed by
untrusted userspace.

Sequences identify the order emitted by the kernel. They are global, so a
subscriber must not interpret gaps as lost events: other event kinds or
subscribers may account for intervening sequence numbers. The current
bootstrap uses stable subscriptions, so restart reconciliation remains the
service manager's responsibility.

## Current integration

The general envelope and kernel dispatcher are implemented. VFS, discovery,
and the legacy bootstrap services receive process-exit events through
kernel-registered subscriptions. The boot manager retains its old direct-send
fallback when no event sink is configured, for standalone manager use.
Filesystem drivers receive an authorized protocol version from kernel launch
metadata. Syscall 19 registers one public filesystem endpoint owned by that
process; the kernel derives the protocol version and publishes a private
binding event. Syscall 20 registers a block endpoint against a device handle.
The kernel verifies handle type and endpoint ownership, then publishes
endpoint, owner, block protocol version, device identity, and binding ID to
VFS. VFS checks the kernel sender and live endpoint owner, caches the binding,
and requires a trusted v1 block binding for each v2 OOFS mount's block
endpoint. If the block service exits, VFS marks mounts using that endpoint
unavailable.
The PS/2 device service is subscribed to device-interrupt events for the
kernel-assigned PS/2 capability identity. IRQ1 is acknowledged in the kernel;
the ring-3 driver drains bytes and submits them to the logical keyboard service.
