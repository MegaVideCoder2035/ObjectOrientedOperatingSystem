# Ring-3 device service boundary

Device drivers and device-facing services are ring-3 processes. The kernel
hands a driver only the capability handles and private endpoints needed for its
assigned device. Driver initialization and client APIs use message protocols;
device-specific privileged operations are requests to the kernel through the
existing `Send` syscall. This document describes the common ownership rules.

## Service ownership

1. The kernel creates a private request endpoint and opens a send handle to it
   in the assigned driver process before launch. The endpoint is not registered
   in discovery and ordinary processes cannot open it.
2. The driver creates its public client endpoint and registers it through the
   discovery service. Discovery verifies that the registering sender owns that
   endpoint. Clients use `OpenSendHandleWithOwner` when they need to bind a
   service name to an expected process identity.
3. Startup information carries trusted peer process IDs where a service pair
   has a fixed relationship. IDs in request payloads are never used as sender
   credentials.
4. Services receive with sender metadata and validate it before dispatch.
   Replies name a client-created endpoint; the service opens a send handle with
   owner metadata and requires that owner to match the actual request sender.
5. The kernel validates the actual driver sender, message bounds, request
   fields, and reply-endpoint ownership before performing privileged work. It
   replies as the kernel process. Drivers validate the reply sender and request
   ID.

## Request behavior

Protocols specify version, exact frame lengths, request IDs, operation bounds,
status values, and the sender expected at each hop. Services reject malformed
or unknown operations. Request IDs correlate replies; they do not establish
identity or authority. Per-device and service-specific capabilities are
documented with the protocol that uses them.

Use a message protocol for device requests instead of adding a syscall for each
device operation. Existing syscalls remain the transport and capability
mechanism. A driver that cannot complete a request reports a bounded failure
status when its protocol permits; clients must treat a missing or failed
service as unavailable. Lifecycle notification, retries, and timeout policy
must be specified at the owning service boundary.

## Initial text display

The first implementation has two services:

- `vterm` is the application-facing service. It owns the text buffer and basic
  character, cursor, and scroll behavior.
- `vga-text` accepts requests only from the kernel-bound VTerm process. It
  sends bounded cell and cursor requests through its private kernel endpoint.

See [VGA text protocol](vga_text.md) and
[virtual terminal protocol](virtual_terminal.md) for frame layouts.

## Keyboard input

Keyboard device drivers remain ring-3 modules. The first concrete driver is
PS/2; it owns controller initialization and scan-byte filtering. A logical
keyboard service owns layout selection and key-event publication. The kernel
may route IRQ notifications and mediate bounded controller port access, but
must not decode scan codes or apply layouts. The layout format and current
implementation status are documented in [keyboard input](keyboard.md).
