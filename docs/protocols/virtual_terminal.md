# Virtual terminal protocol v1

The public `vterm` service accepts requests from applications. It owns a
single 80×25 character buffer and translates text bytes into VGA text cell and
cursor requests using [VGA text protocol v1](vga_text.md). It offers write,
clear, and canonical line input. It is not a PTY or a general terminal
emulator.

The userspace libc resolves `vterm` through discovery on first output and
keeps one send handle and one reply endpoint per process. It retries a
`NotFound` lookup for up to 16 scheduler yields to tolerate service startup
ordering, then reports the service unavailable. It routes `stdout`,
`stderr`, `printf`, `puts`, and writes to descriptors 1 and 2 through this
protocol. `stdout` is line-buffered and `stderr` is unbuffered. Reads from
descriptor 0 and `stdin` use VTerm's canonical line input backed by the
logical keyboard service. A read returns available bytes from one completed
line and keeps any remainder for the next read. Input is echoed by VTerm;
Enter completes a line and backspace edits it. The line buffer holds at most
256 bytes. VTerm checks one keyboard event per request and returns `NoInput`
when it has no completed line, allowing libc to sleep and retry without
blocking other terminal requests.

All integers are little-endian. The request header is version `u8` (1), request
ID `u32`, operation `u8`, reply endpoint `u32`, and payload length `u16`,
followed by exactly that many payload bytes. Write (operation 1) accepts
1–1024 bytes. Clear (operation 2) requires an empty payload. ReadLine
(operation 3) has a 2-byte little-endian requested count in the payload, from
1 to 256. Replies contain version `u8`, request ID `u32`, status `u8`, then
optional bytes. Write and clear replies remain exactly 6 bytes. ReadLine
success carries 0–256 bytes; `NoInput` carries no bytes. Other statuses are
invalid request, permission denied, display unavailable, and I/O error.

VTerm receives with sender metadata. Before replying, it checks that the
provided reply endpoint is owned by that sender. Basic output handling supports
carriage return, line feed, backspace, tabs at 8-column stops, printable ASCII,
replacement of other bytes with `?`, wrapping, and scrolling. The initial
attribute is `0x07`. Each write or clear snapshots the logical screen and cursor
before applying the request. If the VGA service reports a display failure,
VTerm restores that state and marks the full screen dirty so the next request
repaints a coherent view. The failed operation can then be retried without
duplicating its text in VTerm's logical buffer.
