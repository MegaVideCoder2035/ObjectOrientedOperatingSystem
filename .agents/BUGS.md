# Bug Review Notes

Use this file for confirmed defects and concrete test gaps found during bug
searches. Keep closed findings short; Git history contains implementation
details. A coverage gap is not a confirmed bug.

## Current review state

No confirmed open correctness defect is recorded in the latest review. The
following areas still need focused end-to-end coverage:

- Object permission allow/deny cases for each operation, including proof that
  a denied mutation leaves persistent state unchanged.
- VFS transaction conflicts, failures around commit, route loss, and restart
  reconciliation across multiple clients and mounts.
- Device timeout and interrupted-write behavior on a block adapter with
  documented flush guarantees.

These are tracked as implementation and verification work in
`.agents/PLAN.md`; they should not be reported as resolved bugs.

## Recent fixes

- OOFS metadata and directory B+ tree splits now propagate separators through
  internal and root pages. Tests cover split propagation and journal admission.
- OOFS removal scans across leaves, updates separators and predecessor links,
  unlinks empty leaves, keeps sparse pages, and collapses unary roots. Changes
  commit with object, directory, extent, and bitmap updates.
- OOFS save receipts are journaled with the committed outcome. The newest 128
  SaveIDs retain the request fingerprint and result across remount; VFS/libc
  expose `QuerySave` for reconciliation.
- Filesystem-v2 Get/Set uses caller-scoped tokens, request IDs, trusted driver
  ownership, and expected revisions. A lost or mismatched reply is rejected;
  decoded values are released on success and error paths.
- OOFS mount bindings identify the verified service owner, protocol version,
  and assigned device. Block requests are restricted to the trusted OOFS peer.
- Earlier review findings covering queue overflow, malformed client messages,
  startup rollback, process cleanup, sender ownership, and device capability
  validation were fixed and have targeted host or QEMU coverage.

## Review practice

For each bug-search increment, inspect changed and adjacent code, then trace
ownership, integer bounds, failure paths, stale handles, and cleanup. Add a
reproducible test for each confirmed defect. Fix findings before relying on
the affected path and record only unresolved findings here. Prefer focused
tests at the protocol or storage boundary, then run the relevant host and QEMU
checks.
