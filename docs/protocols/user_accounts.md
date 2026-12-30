# Public user account database (version 1)

Status: the public file and record shape are implemented. Kernel validates the
EROFS bootstrap seed; VFS seeds missing files into a writable OOFS
`/configuration` mount and validates the persistent account list there.
Account creation, durable edits, non-root session assignment, and password
verification are not implemented.

## Source and root record

The database is one serialized core `Value` at
`/configuration/users.oov`, separate from `/configuration/permissions.oov`.
The kernel validates the EROFS copy during boot. VFS reads both EROFS seed
files through the filesystem protocol, then copies each file that is missing
from the writable OOFS mount at global `/configuration`. Existing files are
preserved across restart and become the live VFS configuration. VFS keeps file
and object requests closed if either persistent file fails validation. The
real VFS mount and restart path remains to be exercised.

The root map has exactly three fields:

| Key | Type | Meaning |
|---|---|---|
| `format_version` | integer | Must be `1`. |
| `next_user_id` | 8-byte little-endian byte string | Next ID available for allocation; greater than every stored ID. |
| `users` | list | 1–1024 account maps in strictly increasing ID order. |

User IDs are u64 and therefore use exactly eight little-endian bytes in this
format. This preserves the full identifier range despite core `Value` integer
values being signed. IDs are positive, monotonic, never reused, and may not
wrap. `next_user_id` must remain greater than every existing ID.

The first record is always the precreated root account. It has exactly
`id`, `parent_id`, and `tokens`; its ID is 1, parent ID is 0, and its only
stored token is the configured strongest token. It has no name, home, shell,
or password hash, following the superuser exception in `PHILOSOPHY.md`.

## Non-root account record

Every non-root record has exactly these fields:

| Key | Type | Validation |
|---|---|---|
| `id` | 8-byte little-endian byte string | Greater than 1 and greater than the preceding account ID. |
| `parent_id` | 8-byte little-endian byte string | Names an earlier record; each user has one immutable parent. |
| `name` | string | 1–63 bytes, unique, with no control bytes, slash, or backslash. |
| `tokens` | list of integers | 1–128 known permission-token IDs, already normalized. |
| `home` | string | Nonempty absolute path, at most 255 bytes, with no control bytes. |
| `shell` | string | Nonempty absolute path, at most 255 bytes, with no control bytes. |
| `password_hash` | byte string | 1–128 opaque bytes. Plaintext passwords are never accepted as strings or persisted. |

Each token held by a child must be dominated by at least one token held by its
parent according to `/configuration/permissions.oov`. Unknown tokens, empty
sets, redundant dominated tokens, duplicate account names, missing parents,
and invalid parent delegation are rejected. Parent IDs must precede child IDs
in the file, so the hierarchy is validated in one forward pass over parent
links.

The hash byte string is treated as an opaque hash representation. This version
does not choose a hash algorithm, salt format, or password verification
protocol. Authentication must remain unavailable until those are specified;
the file format must never be used to store plaintext credentials.

## Default image and implementation

The generated bootstrap database contains only root ID 1 and sets
`next_user_id` to 2. `tools/mkusers.cpp` emits it into EROFS. VFS copies it
into OOFS only when `/configuration/users.oov` is absent. `core/user_database.cpp`
validates the public shape, hierarchy, token normalization, and delegation.
The generic value document must stay alive while a consumer borrows any value
storage. The current validator borrows no fields after returning, but VFS
retains the decoded document for the future account/session work.

- Kernel boot validation: `kernel/kernel.cpp`.
- VFS seed, persistent loading, and validation: `module/services/vfs.cpp`.
- Host coverage: `tests/unit/object/user_database_test.cpp`.
- Next: account creation and updates through VFS/OOFS, persistent ID
  allocation, boot-time volume selection, and a trusted session-binding flow.
  Password hashing and verification remain a separately specified step.
