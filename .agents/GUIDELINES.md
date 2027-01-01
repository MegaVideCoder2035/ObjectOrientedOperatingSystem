# OOOS Development Guidelines

## Working autonomously

Treat a request to implement, debug, or continue project work as authorization
to carry the stated goal through its planned increments. Do not stop to ask
whether to continue after an increment. Follow `.agents/PLAN.md` in sequence
and keep working until the requested goal is complete or a decision that only
the user can make blocks the next dependent step.

Use this loop:

1. Read the relevant project documents, inspect the current code and Git state,
   and identify the next incomplete item in `.agents/PLAN.md`.
2. Implement a coherent, reviewable increment. Complete the necessary code,
   documentation, and integration work for that increment before moving on.
3. Build and run the relevant tests. Inspect failures, search the changed area
   for bugs, fix issues found, and review readability and ownership.
4. Update `.agents/PLAN.md` and the relevant protocol or architecture documents
   to match the implementation and test evidence.
5. Commit a coherent medium-sized batch with a short, meaningful message.
   Avoid a commit for every tiny edit and avoid combining unrelated milestones.
6. Continue at step 1 while work remains within the user's goal.

The final response follows completion of the requested goal. It reports the
implemented work, tests and checks, commits, and any known remaining limits.
An increment boundary by itself is never a reason to pause.

## Decisions and questions

- Use decisions the user has already made as standing project direction. Do
  not ask again about an approved choice.
- Decide routine implementation details using the existing architecture,
  philosophy, protocols, code style, and plan.
- Ask the user before making a new material architecture, design, or
  development-process decision. Explain the specific choice and its effect.
  Do not make dependent changes until the answer arrives. After an approved
  architecture or design choice, update `.agents/ARCHITECTURE.md` and
  `.agents/PHILOSOPHY.md`. After an approved process choice, update this file.
- Continue independent work while a question is pending. Do not ask a question
  when the existing documents or conversation already provide the answer.
- Ask when requirements conflict, a required interface or policy is genuinely
  unspecified, or multiple materially different choices would change the
  system's contract. Make the question concise and actionable.
- For an environmental or tool failure, try a safe available alternative and
  continue unaffected work. If no permitted route can complete the requested
  work, explain the specific blocker and ask for the permission or decision
  needed to proceed.

When a user asks for an increment-by-increment sequence, complete each
increment and proceed directly to the next planned one. If an increment
uncovers a bug, fix and verify it before proceeding. If it uncovers a material
decision, ask only for that decision and keep working on independent tasks.

## Increment size and review cadence

Keep increments large enough to deliver a coherent behavior and its coverage,
documentation, and integration. Group tightly related edits. Keep separate
milestones in separate commits when that makes review easier.

After three to five implementation increments, perform a bug-search increment:

1. Review nearby code and cross-component assumptions for correctness,
   malformed-input handling, resource cleanup, stale state, and failure paths.
2. Record concrete findings in `.agents/BUGS.md`, including severity or status,
   evidence, and the relevant tests.
3. Fix actionable findings and verify the fixes before returning to planned
   feature work. Leave unresolved findings explicit in `.agents/PLAN.md`.

Make code-quality and readability improvements as part of implementation and
review. Maintain `.agents/CODE_QUALITY.md` with concrete recurring risks and
standards that future work should preserve. Keep these documents concise and
remove stale or duplicated notes when they grow.

## Language and style

- Write kernel and userspace components in freestanding C++20. Keep boot code
  and unavoidable ABI glue in assembly or C with narrow interfaces to C++.
- Follow the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html)
  unless a freestanding-kernel constraint requires a documented exception.
- Use explicit-width integer types for hardware registers, wire formats, and
  ABI values. Never depend on native structure layout for messages.
- Keep ownership and lifetime visible. Prefer value types and explicit
  interfaces. Avoid exceptions, RTTI, hidden global state, and standard
  library facilities unless the freestanding runtime deliberately supports
  them.
- Keep hardware access and privileged instructions in small named functions.
  Document register assumptions, side effects, and required privilege level.
- Name protocol fields and constants. Serialize fields explicitly.
- Avoid magic numbers for semantic lengths, capacities, indexes, and protocol
  values. Derive string lengths with `sizeof(name) - 1`; name other constants
  and document the protocol or hardware reason nearby. Keep numeric literals
  when they are intrinsic to a clearly named encoding or operation, and test
  important fixed values directly.
- Make error cases explicit. Never silently truncate, drop, or reinterpret
  message data.
- Keep functions focused and bounded. Prefer shared helpers for repeated
  validation and encoding rules; keep policy at the service boundary that
  owns it.

## Architecture boundaries

- Keep the kernel focused on protection, scheduling, memory, events, and
  message transport. Put filesystem, window, and device policy in services.
- Put every device driver and separately loaded kernel service source under
  `module/`. Build each as an independent ELF executable initially; PE is also
  allowed when the loader supports it. Do not compile module implementations
  into the kernel. Essential boot modules are packaged in EROFS; optional
  modules may be loaded from another mounted filesystem.
- Put userspace application and library source under `userspace/`. Keep kernel
  mechanism implementation under `kernel/` and EROFS as the explicit in-kernel
  read-only boot filesystem subsystem.
- Boot must mount EROFS as the first VFS filesystem before loading essential
  modules or mounting other filesystems. Other filesystem format parsers
  belong in modules.
- Services, modules, and drivers run at ring 3. Hardware operations go through
  kernel-assigned capabilities. Ordinary users cannot launch ring-0 processes;
  no ring-0 driver exceptions are planned.
- Treat every message as untrusted bytes. Validate lengths, identifiers,
  versions, ownership, revisions, and value types before use.
- Check object visibility, mutability, parent authority, permissions, and
  privilege at the boundary where fields or operations are accessed.
- Give each protocol a concise specification covering participants, request
  and response schemas, limits, errors, and versioning.
- Put pure logic shared by the kernel and userspace in `core/`. Core code must
  not depend on kernel headers, privileged instructions, hardware access, or
  syscall numbers. Keep reusable core headers under `core/include/`.
- Implement common runtime primitives (`memcpy`, `memmove`, `memset`, `memcmp`,
  `memchr`, and common `str*` helpers) in `core/runtime.cpp` with no environment
  assumptions. Reuse them from kernel and userspace cstdlib.
- Keep allocator policy in `core/allocator.cpp`. The abstract allocator gets
  memory only through a `MemoryProvider` callback and does not know how pages
  are requested. Kernel and userspace runtimes provide adapters.
- Keep COM1 logging available throughout boot and use it for kernel and driver
  diagnostics. Identify the component and report actionable failure context.
  Never log secrets or unbounded data.

## Testing and bug review

Tests are part of implementation. Add coverage for new behavior at the
available boundary and run relevant existing checks. Test success, invalid
input, boundary sizes, ownership, and failure behavior when those cases can be
exercised. Prefer deterministic tests with clear component and input details.

- Unit-test pure logic such as serialization, object field rules, path
  traversal, ELF parsing, queue state transitions, runtime helpers, and the
  abstract allocator without requiring QEMU.
- Test message transport and process/event behavior with kernel tests or a
  deterministic harness, including full queues, empty queues, polling,
  waiting, wakeups, and invalid handles.
- Use QEMU integration checks for real kernel behavior and observable COM1
  output. Keep serial output stable enough for automated checks.
- Test boot-image formats and linker output as part of build checks.
- Run the narrowest relevant checks after each change and broader checks after
  integration. Do not claim a behavior is tested unless an automated check
  exercises it.
- Inspect serial output first when a QEMU boot or kernel service fails. Trace
  the failing boundary, reproduce the problem, and fix the cause before
  continuing with dependent features.

Use repository build entry points and the repository toolchain. Avoid host
headers or host ABI in freestanding targets. Keep warnings enabled and resolve
new warnings rather than suppressing them broadly. Preserve debug symbols in
development builds. Validate all data crossing process, device, filesystem,
and executable boundaries at runtime.

## Documentation and commits

- Keep `.agents/PLAN.md` ordered and current. Mark completed, partial, blocked,
  and deferred work accurately, with concrete next steps and evidence.
- Keep `.agents/ARCHITECTURE.md` aligned with implemented boundaries and label
  planned behavior clearly. Keep `PHILOSOPHY.md` aligned when an approved
  architectural decision changes the project's principles.
- Document stable syscall and message protocol decisions before relying on
  them across independent services.
- Update build instructions when prerequisites or targets change.
- Update relevant bug and code-quality notes during review; compact documents
  when repeated history obscures current constraints.
- Commit completed coherent batches. A commit message should be short and
  describe the user-visible behavior or technical boundary changed.
- Finish authorized local implementation, tests, documentation, and commits
  without seeking a new approval for routine reversible repository work.
