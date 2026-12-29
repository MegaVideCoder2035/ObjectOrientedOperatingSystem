#include "ooos/object.h"

namespace ooos {

bool CanReadField(const ObjectRecord& object, ObjectId requester,
                 Privilege requester_privilege, const FieldPolicy& field) {
  return field.visibility == FieldVisibility::kPublic ||
         requester == object.id || requester_privilege == Privilege::kKernel;
}

bool CanWriteField(const ObjectRecord& object, ObjectId requester,
                  bool requester_is_parent, const FieldPolicy& field) {
  if (field.immutable) return false;
  return requester == object.id || requester_is_parent;
}

bool ValidateGrant(const PermissionTokenOrder& order,
                   const PermissionTokenSet& grant) {
  if (grant.count > PermissionTokenOrder::kMaximumTokens) return false;
  for (uint32_t index = 0; index < grant.count; ++index) {
    if (!order.Contains(grant.tokens[index])) return false;
  }
  return true;
}

bool ValidateObjectPermissionPolicy(const PermissionTokenOrder& order,
                                    const ObjectPermissionPolicy& policy) {
  return ValidateGrant(order, policy.read) &&
         ValidateGrant(order, policy.write) &&
         ValidateGrant(order, policy.execute);
}

bool CanAccessObject(const PermissionTokenOrder& order,
                     const ObjectRecord& object,
                     const PermissionTokenId* user_tokens,
                     uint32_t user_token_count,
                     const PermissionTokenId* process_tokens,
                     uint32_t process_token_count, PermissionKind operation) {
  const PermissionTokenSet* grant = nullptr;
  switch (operation) {
    case PermissionKind::kRead:
      grant = &object.permissions.read;
      break;
    case PermissionKind::kWrite:
      grant = &object.permissions.write;
      break;
    case PermissionKind::kExecute:
      grant = &object.permissions.execute;
      break;
    default:
      return false;
  }
  return HasEffectivePermission(order, user_tokens, user_token_count,
                                process_tokens, process_token_count,
                                grant->tokens, grant->count);
}

}  // namespace ooos
