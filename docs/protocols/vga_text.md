# VGA text protocol v1

The ring-3 `vga-text` service exposes a public service endpoint to its trusted
VTerm peer and receives privileged hardware requests through a private
kernel-owned endpoint. Both request hops use the same frame and existing native
message syscalls. The kernel accepts private requests only from the VGA process
assigned at boot. VGA accepts client requests only from the VTerm process
assigned at boot.

All integers are little-endian. Requests are exactly 14 bytes for cursor and
mode operations or `14 + 2 * count` bytes for cell writes. The header is version
`u8` (1), request ID `u32`, operation `u8`, and reply endpoint `u32`. The
command fields are row `u8`, column `u8`, count/visible `u8`, and reserved `u8`
(zero). The display is 80 columns by 25 rows. Writes contain 1–80 character
cells, each an x86 text-mode character/attribute `u16`, and may not cross a row.
Cursor requests require an in-range row and column and visible value 0 or 1.
Mode requests use operation 3, zero row and column, mode value 3 for 80×25
color text, and a zero reserved byte. The VGA service sends this request at
startup before clearing the display. The kernel rejects other mode values.

Replies are exactly 6 bytes: version `u8`, request ID `u32`, and status `u8`.
Statuses are success, invalid request, permission denied, and device
unavailable. The receiver checks the actual sender and verifies that the reply
endpoint belongs to that sender before replying. The kernel also checks the
reply endpoint owner against the VGA process before changing hardware.

The kernel owns VGA mode initialization, memory access, and cursor port I/O.
Ring-3 services do not map the VGA aperture or perform port I/O. This service
is text-only; it does not define graphics, keyboard input, or terminal stream
semantics.
