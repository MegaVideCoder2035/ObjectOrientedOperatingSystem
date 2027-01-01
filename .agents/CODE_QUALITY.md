# Code Quality Guide

Keep implementation small, explicit, testable, and consistent with the
project's service boundaries. Put decisions that change ownership or trust in
`.agents/ARCHITECTURE.md` and the relevant protocol document.

## C++ and core code

- Use freestanding C++20 and the repository's formatting conventions. Prefer
  named types and helpers over unexplained constants or duplicated logic.
- Keep `core/` independent of kernel headers, privileged instructions, and
  syscalls. Pass an allocator or memory provider into code that owns dynamic
  data; document who releases every returned allocation.
- Check integer overflow before size, offset, address, and count arithmetic.
  Validate lengths before reading, allocating, or writing. Avoid implicit
  narrowing and unbounded recursion over input data.
- Decode and encode wire formats explicitly. Never rely on C++ layout,
  alignment, padding, host endianness, or a terminator unless the protocol says
  so.
- Keep object records passive. Persisted values must not contain code
  addresses, process pointers, or executable behavior.

## Process and message boundaries

- Services and drivers run in ring 3. Hardware work uses kernel-issued,
  per-device capabilities and bounded requests.
- Derive sender identity from kernel metadata, never from message payloads.
  Bind handles and tokens to the verified sender, service owner, mount
  incarnation, and request lifetime as required by the protocol.
- Validate reply ownership and request IDs before accepting a completion.
  Ignore malformed client requests without taking down the service.
- Bound every message, queue, table, path, pending operation, and decoded
  structure. Define behavior when each bound is reached.
- Close or invalidate endpoints and tokens on exit, unmount, service restart,
  and device loss. Do not recycle identifiers while a live reference can
  still name them.

## VFS, permissions, and storage

- VFS owns the global namespace. A filesystem service owns its local records;
  a record does not create a process or endpoint.
- Check each directory's EXECUTE grant during traversal. Apply operation
  grants to the target and relevant parent objects. Both user and process
  token sets must satisfy policy. Missing default grants follow the configured
  weakest-token rule; malformed managed metadata fails closed.
- Keep `oo.owner` immutable and `oo.permissions` managed. Update permissions
  through the dedicated operation with the documented owner-or-strongest-token
  rule and expected revision.
- Do not publish VFS namespace changes before durable storage confirms them.
  Reserve resources first, commit related records together, and reconcile an
  ambiguous outcome rather than blindly retrying it.
- OOFS must account for every changed metadata page, including B+ tree splits,
  bitmap pages, and receipts, before journal publication. Reject an oversized
  mutation intact. Keep the on-disk format explicit and validate cross-index
  invariants when mounting and checking images.
- Preserve allocator and I/O buffer lifetimes across asynchronous requests.
  Never free a buffer while a driver may still use it.

## Tests and review

- Cover normal, malformed, empty, full, boundary, permission-denied, and
  partial-failure cases for each implemented contract.
- Test shared pure logic in `tests/unit/`; use QEMU for actual process,
  service, device, and restart paths. Keep test output deterministic.
- QEMU checks should wait for an explicit success marker, enforce a deadline,
  and stop the emulator before removing any disk image it is using.
- Run bug searches every three to five implementation increments. Add a
  focused regression test for each confirmed defect and update
  `.agents/BUGS.md` with concise findings.
- Do not add a test solely to satisfy a checklist; tests should demonstrate
  behavior or prevent a known regression.

## Known implementation bounds

OOFS uses a 14-image redo journal. A mutation can create at most one new
bitmap group, and one file's extent records must fit in one extent leaf.
Writable mounts require successful flush support. Track broader device
durability and VFS conflict/restart coverage in `.agents/PLAN.md` rather than
duplicating a milestone history here.
