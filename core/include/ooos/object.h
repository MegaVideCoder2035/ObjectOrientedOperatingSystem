#ifndef OOOS_KERNEL_OBJECT_H_
#define OOOS_KERNEL_OBJECT_H_

#include <stdint.h>

#include "ooos/permissions.h"

namespace ooos {

struct Value;

using ObjectId = uint64_t;

enum class Privilege { kUser, kKernel };
enum class FieldVisibility { kPublic, kPrivate };

struct FieldPolicy {
  FieldVisibility visibility;
  bool immutable;
};

// Grants are token lists for the three basic operations. An empty list denies
// that operation. The evaluator requires both the user and process to match.
struct ObjectPermissionPolicy {
  PermissionTokenSet read;
  PermissionTokenSet write;
  PermissionTokenSet execute;
};

struct ObjectRecord {
  ObjectId id;
  ObjectId parent_id;
  Privilege owner_privilege;
  ObjectPermissionPolicy permissions{};
};

bool CanReadField(const ObjectRecord& object, ObjectId requester,
                 Privilege requester_privilege, const FieldPolicy& field);
bool CanWriteField(const ObjectRecord& object, ObjectId requester,
                  bool requester_is_parent, const FieldPolicy& field);
bool ValidateObjectPermissionPolicy(const PermissionTokenOrder& order,
                                    const ObjectPermissionPolicy& policy);
// Decodes the managed `oo.permissions` value. A null value selects the
// configured weakest token for all operations; a present value must be a map
// with exactly `read`, `write`, and `execute` lists of known token IDs.
bool DecodeObjectPermissionPolicy(const PermissionTokenOrder& order,
                                  const Value* value,
                                  ObjectPermissionPolicy* policy);
bool CanAccessObject(const PermissionTokenOrder& order,
                     const ObjectRecord& object,
                     const PermissionTokenId* user_tokens,
                     uint32_t user_token_count,
                     const PermissionTokenId* process_tokens,
                     uint32_t process_token_count, PermissionKind operation);
bool CanManageObjectPermissions(uint64_t requester_user_id,
                                uint64_t owner_user_id,
                                bool has_strongest_token);

}  // namespace ooos

#endif  // OOOS_KERNEL_OBJECT_H_
