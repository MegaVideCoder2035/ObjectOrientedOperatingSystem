# Boot Permission Policy (version 1)

Status: implemented for the bootstrap token order. The build generates this
file into embedded EROFS for kernel bootstrap. VFS copies it to a writable OOFS
mount at `/configuration` when the persistent file is missing, then validates
and retains the OOFS value as live policy. The file uses the shared `core/`
serialized-value format. It is boot policy data, not a service message.

## Location and lifetime

The bootstrap EROFS-relative path is `configuration/permissions.oov`, visible
through the current VFS mount as `/erofs/configuration/permissions.oov`. The
kernel reads and validates this small seed during boot, before it creates the
first ring-3 process. VFS reads both seed files through the EROFS protocol,
copies each one only if it is missing from the writable OOFS mount at global
`/configuration`, and then reads and validates the persistent OOFS copy. The
decoded live document is retained for the VFS service lifetime.
The decoded value document remains alive while either consumer uses its
borrowed dominance-matrix bytes. A malformed or unsupported policy stops boot;
VFS also refuses file and v4 object requests if its load fails. Credentialed
namespace setup remains available before the initial EROFS mount so VFS can
establish the route needed to read the policy.

The kernel's narrow read is part of boot policy initialization. It does not
give the kernel VFS namespace or general filesystem responsibilities. EROFS
provides the trusted bootstrap seed; VFS uses filesystem protocols for both
the seed read and persistent OOFS configuration.

All user and permission configuration belongs under the public `/configuration`
directory. Account metadata, token orders, grants, and resource-share policy
must be readable as configuration data. Passwords must never be stored in
plaintext; account records may contain password hashes only. Hash algorithms,
salting, and account-file format remain to be specified before authentication
records are implemented.

Account records live in the separate public file
`/configuration/users.oov`, whose version 1 record shape and validation rules
are documented in `docs/protocols/user_accounts.md`. User data is not folded
into this permission-policy file. Password hash algorithm and verification
remain unspecified, so authentication is not implemented.

## Value shape

The file is exactly one serialized `Value` whose root is a map with these five
fields. Unknown or missing fields are rejected in version 1.

| Key | Value type | Meaning |
|---|---|---|
| `format_version` | integer | Must be `1`. |
| `tokens` | list of integers | Ordered token IDs. IDs are positive u32 values, unique, and the list contains 1–128 entries. This order defines matrix row and column positions. |
| `dominance` | byte string | Exactly `N * N` bytes. Byte `(i * N + j)` is 1 when token `tokens[i]` is at least as strong as `tokens[j]`, otherwise 0. |
| `weakest` | integer | ID of the unique weakest token. |
| `strongest` | integer | ID of the unique strongest token. |

The matrix is the complete relation, including reflexive entries. Validation
requires every byte to be 0 or 1, every token to dominate itself, every token
to dominate `weakest`, and `strongest` to dominate every token. Distinct
tokens may not dominate each other, and the relation must be transitive.
Together these checks establish the finite partial order and unique extrema.

The bootstrap superuser has `UserId` 1 and holds only `strongest`; the
strongest token implies every weaker token. Version 1 does not encode other
accounts, passwords, or resource-share tables. Per-object grants live in each
object's `oo.permissions` metadata field as specified in
`docs/protocols/oofs.md`. No quota is enforced from this file yet.

OOFS objects also carry the immutable `oo.owner` field, an eight-byte
little-endian user ID assigned by VFS from the creator's trusted kernel
credential snapshot. The owner or a caller whose user and process token sets
both satisfy the strongest configured token may update `oo.permissions` using
the dedicated revision-checked SetPermissions operation. Older objects
without an owner field belong to bootstrap user ID 1. Ordinary field Set
cannot change managed ownership or permission metadata.

## Decode and ownership rules

The generic serialized-value decoder applies its normal depth and allocation
limits. `DecodePermissionPolicy` then checks the exact map shape, integer
ranges, token count and IDs, matrix length/content, extrema, and partial-order
invariants. It copies token IDs into `PermissionTokenOrder` and borrows the
matrix bytes from the decoded `ValueDocument`; the document must stay alive and
unchanged for the policy lifetime. Core permission checks use this validated
order and reject empty or unknown token sets. VFS uses the validated policy
order to evaluate live kernel-issued user and process credential snapshots.
Missing per-object grant metadata means an implicit grant from the configured
weakest token. A present `oo.permissions` map must contain exactly `read`,
`write`, and `execute` lists of configured token IDs; an empty list denies
that operation. Malformed maps and unknown token IDs fail closed. VFS checks
concrete grants on OOFS v2 objects and verifies the owner or strongest-token
authority for permission changes. EROFS and v1 continue to use the weakest
token default because those protocols do not expose object metadata. Storage
is a per-filesystem adapter concern; the logical grant metadata remains
attached to the VFS object.

## Implementation

- Shared policy helpers and map validation: `core/permissions.cpp`.
- Per-object grant map decoding: `core/object.cpp`.
- Generic value encoding: `core/serialization.cpp`.
- Default policy generator: `tools/mkpermissions.cpp`.
- Kernel startup integration and EROFS packaging: `kernel/kernel.cpp` and
  `kernel/Makefile`.
- Host coverage: `tests/unit/object/permissions_test.cpp`.

VFS policy loading uses bounded v1 filesystem reads (at most 45 bytes per
request) and caps the encoded file at 64 KiB. It decodes with a heap-backed
`ValueAllocator` and retains the document because the policy order borrows the
dominance matrix from it. VFS uses the loaded policy for operation
authorization and concrete OOFS v2 object grants.

`ProcessTable` retains the validated order and initializes the kernel root
with the configured strongest token. Each `ProcessInfo` stores a bounded,
normalized process-token set. The corresponding private process-table slot
stores a kernel-owned snapshot of the attached user's token set, keeping the
larger user credentials out of routine `ProcessInfo` copies. Ordinary
`ProcessCreate` inherits both snapshots and user identity; the wire request
does not accept credentials. User ID 1 is the precreated root. New IDs are
monotonic persistent u64 values and never reused;
each user has one immutable parent, and a child's tokens must be dominated by
its parent's tokens. Persisted account records and non-root session assignment
are not yet implemented. The kernel-only `CreateWithTokens` path rejects
empty, unknown, or unauthorized sets and
allows a requested token only when a parent-held token dominates it. The
kernel initializes the bootstrap user's token snapshot and `CanAccessObject`
evaluates object grants against both trusted sets. Persisted account records,
non-root session assignment, VFS call-site enforcement, and resource quotas
are not yet wired.
The kernel sends VFS a private `ProcessCredentialsAvailable` event after each
launch and seeds the VFS subscription with snapshots of all already-live user
processes. VFS binds each snapshot to its process ID and clears it on the
matching `ProcessExited` event. Applications cannot publish or query these
snapshots. Legacy and v4 VFS requests are rejected unless the sender has a
live trusted snapshot. VFS rejects filesystem requests without a live trusted
snapshot. `HasEffectivePermission` supplies the shared rule for checking a
resource grant against both a user's and a process's token sets; VFS obtains
both sets from the kernel-issued snapshot and applies the operation mapping
before dispatching filesystem work.

The current VFS mapping is:

| Operation | Required rights |
|---|---|
| Lookup, open, and directory traversal | EXECUTE |
| Directory listing | EXECUTE and READ |
| File description, field reads, and byte-range reads | READ |
| Create, mutate, move, remove, mount, and transaction operations | WRITE and EXECUTE |
| Close and close-list | No resource grant; the sender must still own the token |

VFS applies implicit grants at the request boundary and loads exact
per-object and per-parent grants from OOFS v2. It checks the concrete target
and each directory ancestor, preserving traversal semantics and rejecting
direct driver calls that bypass VFS.

## In-memory object grants

`ObjectRecord` carries three bounded `PermissionTokenSet` grants: `read`,
`write`, and `execute`. The lists are alternatives; satisfying any listed
token through dominance grants that operation to a subject. Access requires
both the acting user and process to satisfy the same operation's list. An
empty list denies access. `ValidateObjectPermissionPolicy` rejects unknown
tokens and counts above 128, and `CanAccessObject` fails closed for invalid
operations or credentials.

Core decodes the managed `oo.permissions` field; OOFS persists it in the
object metadata map. Missing permission metadata grants the weakest token,
while malformed maps fail closed. EROFS and v1 continue to use the weakest
token default because their current protocols do not expose object metadata.
