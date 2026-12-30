# OOOS Development Guidelines

## Language and style

- Write kernel and userspace components in freestanding C++20. Keep boot code
  and unavoidable ABI glue in assembly or C where needed, with narrow
  interfaces to C++.
- Follow the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html)
  unless a freestanding-kernel constraint requires a documented exception.
- Use explicit-width integer types for hardware registers, wire formats, and
  ABI values. Avoid assumptions about native structure layout in messages.
- Keep ownership and lifetime visible. Prefer value types and explicit
  interfaces; avoid hidden global state, exceptions, RTTI, dynamic allocation,
  and standard-library facilities unless the freestanding runtime supports
  them deliberately.
- Keep hardware access and privileged instructions in small, named functions.
  Document register assumptions, side effects, and required privilege level.
- Name protocol fields and constants. Serialize fields explicitly; do not send
  raw C++ structs whose padding or layout can vary.
- Avoid magic numbers for semantic lengths, capacities, indexes, and protocol
  values. Derive string lengths with `sizeof(name) - 1`, and give other
  values named `constexpr` constants with the protocol or hardware reason
  documented nearby. Keep numeric literals only when they are intrinsic to a
  clearly named encoding or operation; test important fixed values directly.
- Make error cases explicit. Never silently truncate, drop, or reinterpret
  message data.

## Architecture boundaries

- Keep the kernel focused on protection, scheduling, memory, events, and
  message transport. Put filesystem, window, and device policy in services.
- Put every device driver and separately loaded kernel service source under
  `module/`. Build each as an independent ELF executable initially; PE is also
  an allowed module format when the loader supports it. Do not compile module
  implementations into the kernel. Essential boot modules are packaged in
  EROFS; optional modules may be loaded from another mounted filesystem.
- Put userspace application and library source under `userspace/`. Keep the
  kernel mechanism implementation under `kernel/` and EROFS as the explicit
  in-kernel read-only boot filesystem subsystem.
- Boot must mount EROFS as the first VFS filesystem before loading essential
  modules or mounting other filesystems. Other filesystem format parsers
  belong in modules.
- Treat every message as untrusted bytes. Validate lengths, identifiers,
  versions, and value types before use.
- Check object visibility, mutability, parent authority, and privilege at the
  boundary where fields or operations are accessed.
- Give each message protocol a concise specification: participants, request
  and response schemas, limits, errors, and versioning behavior.
- Prefer small interfaces that can be tested independently of hardware.
- Put pure logic shared by the kernel and userspace in `core/`. Core code must
  not depend on kernel headers, privileged instructions, hardware access, or
  syscall numbers. Keep core headers under `core/include/core/`.
- Implement common runtime primitives (`memcpy`, `memmove`, `memset`,
  `memcmp`, `memchr`, and the common `str*` helpers) in `core/runtime.cpp`
  with no environment assumptions. Use them from both kernel and future
  userspace cstdlib instead of duplicating implementations.
- Keep allocator policy in `core/allocator.cpp`. The abstract allocator gets
  memory only through a `MemoryProvider` callback and must not know how pages
  are requested. Kernel code and future userspace cstdlib provide the adapter;
  the kernel adapter is `kernel/kernel_allocator.cpp`.
- Keep COM1 logging available throughout boot and use it for kernel and driver
  diagnostics. Logs should identify the component and report actionable
  failure context; avoid logging secrets or dumping unbounded data.

## Testing

Comprehensive test coverage is an essential long-term project goal. Prioritize
integration tests that exercise real kernel behavior and observable outcomes,
especially through QEMU. Unit-test pure logic independently whenever practical;
these tests complement integration coverage and provide faster, more focused
feedback. Build test infrastructure incrementally so it does not displace the
current primary goal of establishing the kernel skeleton. At minimum, new
behavior should receive tests for success, invalid input, boundary sizes, and
failure behavior when those cases can be exercised at its current stage.

- Unit-test pure logic such as serialization, object field rules, path
  traversal, ELF parsing, queue state transitions, core runtime helpers, and
  the abstract allocator without requiring QEMU.
- Test message transport and process/event behavior with kernel-level tests or
  a deterministic test harness, including full queues, empty queues, polling,
  waiting, wakeups, and invalid handles.
- Use integration tests to boot the ISO in QEMU and verify observable behavior
  through COM1 output. Keep serial output stable enough for automated checks.
- Test the boot image format and linker output as part of the build checks.
- Keep tests deterministic and report the failing component and input.

The repository currently provides `make`, `make test`, `make check`, and
`make run`. `make test` builds and runs host unit tests for pure `core/` logic
under `tests/unit/` using the host C++ compiler. `make check` verifies the
Multiboot image and performs boot-time smoke checks; it is not yet a
comprehensive test suite. Add and expand tests as kernel components and
testable boundaries appear, while keeping skeleton development the near-term
priority. Document exact prerequisites and gradually improve coverage of
implemented behavior.

## Build and debugging

- Use the repository toolchain and documented build entry points. Avoid
  depending on host headers or host ABI in freestanding targets.
- Keep compiler warnings enabled and resolve new warnings rather than
  suppressing them broadly.
- Preserve debug symbols in development builds and inspect serial output first
  when a QEMU boot or kernel service fails.
- Use assertions for internal invariants during development, but validate all
  data crossing process, device, or executable boundaries at runtime.
- Make panic and early boot failure paths emit a concise COM1 message before
  halting whenever serial hardware is initialized.

## Changes and documentation

- Keep `ARCHITECTURE.md` aligned with implemented boundaries and mark planned
  behavior clearly.
- Document stable syscall and message protocol decisions before relying on
  them across independent services.
- Update build instructions when prerequisites or targets change.
- Keep changes focused and include tests with behavior changes. Do not claim a
  behavior is tested unless an automated check exercises it.
