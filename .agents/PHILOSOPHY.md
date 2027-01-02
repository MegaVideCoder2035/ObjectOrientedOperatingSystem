# Project Philosophy

These principles guide implementation and design choices. Protocol documents
define exact wire formats; `.agents/ARCHITECTURE.md` describes current
ownership boundaries.

## Objects and messages

- Processes, files, devices, and services have identity and fields. Persisted
  files and folders are passive records: they do not create a process,
  thread, endpoint, or mailbox. Shared service code performs operations for
  each record kind.
- Messages are byte sequences. Higher-level protocols encode typed values on
  top of bytes with explicit version, length, byte order, and bounds.
- Services own listening endpoints. Clients find them through the discovery
  service and use message protocols for service-specific behavior.
- Keep the syscall set small. Message send, receive, poll, and wait form the
  communication base; process, memory, timer, close, yield, and exit
  primitives support it. Prefer a message operation over a new syscall for
  each device or service function.
- Sender identity comes from kernel metadata, not a message field. Public
  endpoint numbers and discovery names do not grant authority.

## Kernel and services

- Write the kernel and native userspace in freestanding C++20. Use the
  repository's C++ style and automate tests wherever behavior can be tested.
  COM1 is the standard early diagnostic path.
- The kernel provides protection, scheduling, memory, message transport,
  process lifecycle, and bounded hardware access. Services and device drivers
  run in ring 3 and request privileged work through per-device capabilities.
- Ordinary users cannot launch ring-0 processes. No ring-0 driver exception
  is planned.
- Move ring-3 service implementation source from `kernel/` to `module/`.
  Shared serialization, wire helpers, and general object policy belong in
  `core/`; reusable ELF and EROFS parsing belongs there too. Kernel-specific
  boot, memory, and syscall adapters remain in `kernel/`.
- Each service type is one process serving many requests. Each filesystem
  type has one driver process serving multiple mounts. VFS is one ring-3
  process that owns mount state and the global folder tree. Never create a
  process, endpoint, or registration for each file or folder.
- The kernel retains only the EROFS read access needed to load boot modules.
  EROFS is the first mounted filesystem and contains essential modules and
  boot configuration.
- Modules use the executable and startup ABI documented in the architecture
  and protocol docs. Applications obtain ELF bytes through VFS; the kernel
  validates and maps them without doing filesystem lookup for ordinary
  process creation.

## Filesystems and data

- OOFS is the default native filesystem: a durable object/dictionary format
  with a small redo journal. VFS routes all application filesystem requests;
  filesystem-local IDs remain private to the driver.
- OOFS is not the only filesystem. Design object metadata and permission
  policy so FAT32, ext2, or another adapter can represent them where possible.
  Foreign file contents can be exposed as a byte-string field.
- Generic object values are JSON-like typed data: integers, byte strings,
  lists, and string-keyed maps, with allocator-managed size. Do not constrain
  an object to a tiny fixed buffer.
- User and permission configuration lives publicly under `/configuration`.
  EROFS supplies bootstrap data and writable OOFS stores the live copy.
  Account records may be public, but password values are stored only as
  hashes.
- Each file-like object, including directories and other object kinds, stores
  permission metadata with that object. `oo.owner` is immutable and
  `oo.permissions` is managed. The owner **or** a process whose user and
  process token sets satisfy the configured strongest token may update grants
  using the dedicated operation.
- Objects have one parent except for the root object. Fields may be changed
  by authorized processes unless the field is immutable. Containment and
  revision checks are storage invariants, not authority by themselves.

## Identity and authority

- User identity and process token sets are trusted kernel state. Children
  inherit the launching user's identity and cannot gain token authority beyond
  their parent. Services receive private, kernel-issued credential snapshots
  for authorization.
- Permission tokens form a partial order. A requested operation succeeds
  only when both the process token set and user token set satisfy its grant.
- Missing object grant metadata uses the configured weakest token. An empty
  grant denies access. Malformed permission metadata fails closed.
- Directory EXECUTE is required for traversal. READ is required for listing
  and content access. Mutations require the relevant WRITE grant and EXECUTE
  on traversed directories.
- Persistent filesystem IDs are local implementation details, never
  application authority. VFS issues opaque identities and sender-bound open
  tokens tied to mount and service lifetime.

## Hardware, display, and input

- Hardware operations go through bounded kernel capabilities. The kernel
  validates device identity, memory ranges, and DMA ownership; ring-3 drivers
  own queue policy and device protocols.
- Use the message system for display and terminal work. The VGA text service
  performs bounded display operations; the virtual terminal owns text layout
  and canonical input.
- Concrete keyboard drivers report physical transitions to the logical
  keyboard service. That service loads layouts through VFS and publishes
  translated events. The basic QWERTY layout is in EROFS; additional layouts
  are filesystem data.
- Route interrupts and hardware access in the kernel, but keep scan-code
  interpretation, key layouts, and device policy in ring-3 services.

## User-facing direction

- ELF64 is the primary executable format; PE is a secondary compatibility
  target. Static binaries are the initial runtime shape.
- Provide C and C++ APIs over native services. Moderate POSIX compatibility
  and Windows compatibility are equally valued and should share the native
  identity and file object model.
- A future message-based tiling window system can host graphical windows and
  terminal emulators. A terminal window starts a shell in that session.
- OOSH uses one dynamically typed language for interactive commands, scripts
  and extensions. Keep the interpreter small. Write commands, including
  Unix SH and DOS/Windows CMD conveniences, as OOSH functions or macros.
  Load the system library by default. Only the superuser can change it.
  Each user can define options, functions and macros in one personal file.
  Preserve typed values through pipelines and lexical bindings through macro
  expansion. Keep scripts independent of personal settings unless requested.
- Keep resource limits explicit and enforce only what the system accounts
  for. Add limits to heap, process creation, storage, and CPU as their policy
  and accounting become available.

## Engineering practice

- Prefer explicit constants with names and rationale over unexplained magic
  numbers. Centralize protocol bounds and ABI values.
- Keep state bounded, report full or unsupported conditions, and avoid silent
  truncation or identifier reuse while references may still be live.
- Test pure logic on the host and real process/service/device paths in QEMU.
  Test normal, boundary, malformed, denied, and failure behavior.
- Keep current architecture, active plan, and confirmed bug findings in their
  respective `.agents/` documents. Avoid duplicating commit-by-commit history
  in design docs.
- NX is a long-term goal. Prioritize basic correctness and bounded authority
  in current work.
