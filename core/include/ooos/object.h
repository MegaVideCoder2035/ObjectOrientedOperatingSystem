#ifndef OOOS_KERNEL_OBJECT_H_
#define OOOS_KERNEL_OBJECT_H_

#include <stdint.h>

#include "ooos/permissions.h"

namespace ooos {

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
bool CanAccessObject(const PermissionTokenOrder& order,
                     const ObjectRecord& object,
                     const PermissionTokenId* user_tokens,
                     uint32_t user_token_count,
                     const PermissionTokenId* process_tokens,
                     uint32_t process_token_count, PermissionKind operation);

}  // namespace ooos

#endif  // OOOS_KERNEL_OBJECT_H_
