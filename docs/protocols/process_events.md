# Process lifecycle events

Version 1 defines the kernel-to-service notification used when a process exits.
The kernel sends the event to each live bootstrap service endpoint. Events use
the normal message queue, and the kernel process is the sender.

The eight-byte little-endian message is:

| Offset | Size | Field | Value |
|---|---:|---|---|
| 0 | 1 | version | `1` |
| 1 | 1 | event kind | `1` (`process exited`) |
| 2 | 2 | reserved | `0` |
| 4 | 4 | process ID | Exited process, nonzero |

The event is a system message, not a discovery registration request. A service
can identify it by the exact size, version, kind, and reserved bytes. The
process ID is kernel metadata encoded as a u32. The shared codec is
`module/include/ooos/process_event_protocol.h`.

The boot manager sends events to the folder, file, and ring-3 discovery
endpoints when a user process exits. The kernel also sends the event to the
ring-3 VFS through a private endpoint capability installed at VFS launch. VFS
uses it to release sender-owned open tokens and listing cursors. The private
endpoint is not published through discovery. VFS also marks mounts unavailable
when an event identifies the owner of a cached filesystem endpoint. Endpoint
queue limits apply; the current process table and event rate keep these
messages within the bounded queues. Future process creation by userspace will
need backpressure or an acknowledged event queue if service delivery can lag
indefinitely.
