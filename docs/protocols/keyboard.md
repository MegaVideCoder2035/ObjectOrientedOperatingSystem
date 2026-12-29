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
service. A device driver's private binding and interrupt-delivery protocol
remain dependent on general IRQ delivery and bounded legacy port-I/O
capabilities; these are not implemented yet.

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

The actual PS/2 service path still needs kernel IRQ1 dispatch, a bounded
capability for controller status/data/command ports, driver startup binding,
and a driver-to-keyboard message protocol. Until then the decoder and default
layout are host-testable foundations, not live terminal input.
