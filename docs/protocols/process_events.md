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
| 12 | variable | Event payload, at most 32 bytes |

Unknown versions, kinds, lengths, or zero sequence numbers are invalid. The
shared codec is `core/include/ooos/kernel_event_protocol.h`.

## Event kinds

| Kind | Payload |
|---|---|
| `1` ProcessExited | Exited process ID, u32 and nonzero |
| `2` FilesystemBindingAvailable | Endpoint ID u32, owner process ID u32, filesystem protocol version u16, reserved u16 zero, binding ID u64 and nonzero |

Process-exit notifications let subscribed services release state owned by an
exited client. The filesystem-binding event carries kernel-verified routing
metadata; it does not make the endpoint directly callable by applications.
VFS still validates that an incoming binding event is from the kernel sender.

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
Filesystem binding events are defined but not yet emitted by the mount-binding
path. The next integration step is to publish trusted bindings from the kernel
and consume them in VFS.
