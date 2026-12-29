# Keyboard input and layout protocol

## Service split

Keyboard input is split into three ring-3 components:

- A concrete device driver such as `ps2-keyboard` owns controller and scan
  protocol behavior. Its hardware access is bounded by a kernel-issued device
  capability. The kernel owns interrupt-controller routing and capability
  enforcement, not key translation or layout policy.
- The `keyboard` service receives physical key transitions from device drivers,
  loads the selected layout through VFS, translates transitions to Unicode
  codepoints and key identities, and publishes bounded key events to clients.
- VTerm and later window services consume translated events. Terminal line
  editing and canonical `stdin` behavior belong above the keyboard device
  protocol.

Discovery names are `keyboard` for the logical service and `ps2-keyboard` for
the initial device driver. Multiple device drivers may feed the same logical
service. The kernel subscribes the PS/2 process's private receive endpoint to
device-interrupt events for its assigned capability. The driver receives IRQ1
notifications, then reads controller status and data through bounded legacy
port-I/O capability calls.

## Layout file v1

Layout files are UTF-8-independent ASCII metadata and explicit Unicode scalar
values. The first lines are:

```text
OOOS-KBD 1
name us-qwerty
```

Each following line defines one unextended PS/2 Set 1 scancode:

```text
key <scancode> <normal-codepoint> <shifted-codepoint> <letter>
```

Numbers are decimal. `scancode` is 0–127, codepoints are Unicode scalar
values, and `letter` is 0 or 1. A letter uses Shift XOR Caps Lock; other keys
use Shift alone. Unlisted scan codes produce physical events with codepoint
zero. Duplicate scan codes, malformed lines, invalid scalars, overlong input,
and unknown syntax are rejected. Names use ASCII letters, digits, `-`, and
`_`. The current maximum file size is 4096 bytes.

The default `us-qwerty` file is embedded at
`/etc/input/layouts/us-qwerty.kbd` in EROFS. It is the fallback when no
selection is persisted or a requested layout cannot be loaded. Additional
layouts will be ordinary files on mounted writable storage and are loaded via
VFS into keyboard-service-owned memory. No layout parser or key map belongs in
the kernel.

## PS/2 Set 1 input

The current pure decoder consumes one byte at a time. `E0` prefixes the next
byte as an extended physical key. `E1` starts and consumes the six-byte Pause
sequence without publishing its embedded modifier-like bytes. Bit 7 indicates
release; the low seven bits are the scan code. Modifier state is tracked across transitions. Key events
carry scan code, extended flag, pressed/released state, and a codepoint only
for key-down events. Unknown and extended keys remain observable even when
they have no layout codepoint. The driver must filter controller responses,
timeouts, and parity errors before forwarding scan bytes.

## Keyboard service protocol v1

The public `keyboard` endpoint accepts a 12-byte request header: version u8,
operation u8, request ID u32, reply endpoint u32, payload length u16, then the
payload. `SubmitSet1Byte` (operation 1) carries exactly one raw scan byte and
is accepted only from the kernel-bound PS/2 driver process. `ReadEvent`
(operation 2) carries no payload and returns one queued event or `NoEvent`.
Replies have a 9-byte header: version u8, status u8, request ID u32, payload
length u16, reserved zero u8. An event payload is seven bytes: scan code u8,
flags u8 (bit 0 extended, bit 1 pressed), and codepoint u32. The service
checks the reply endpoint owner against the actual request sender.

The first PS/2 module waits for kernel-routed IRQ1 notifications through a
private endpoint. It configures controller translation to Set 1, filters
mouse, parity, and timeout bytes, drains available bytes, and submits them to
the logical service. The kernel acknowledges the interrupt and publishes a
typed event; it does not read or interpret scan bytes. The logical service
loads `us-qwerty.kbd` through VFS into its own memory before registering
`keyboard`. Its event queue holds 64 entries; when full it drops the newest
event and continues acknowledging device input. Driver or service exit makes
the endpoint unavailable and does not stop the kernel.

VTerm consumes events through `ReadEvent` and applies basic canonical line
editing: printable ASCII is echoed, backspace removes one byte, and Enter
completes the line. libc `read(0, ...)` and `stdin` receive completed bytes
through VTerm. Key-up and nonprinting events do not enter canonical input.
Interactive input injection tests, general IRQ routing for additional devices,
and additional layouts remain future work.
