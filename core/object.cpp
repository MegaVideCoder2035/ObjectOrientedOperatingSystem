#include "ooos/object.h"

#include "ooos/serialization.h"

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

namespace {

bool MapKeyEquals(const ValueMapEntry& entry, const char* key,
                  uint32_t key_length) {
  if (entry.key == nullptr || entry.key_length != key_length) return false;
  for (uint32_t index = 0; index < key_length; ++index) {
    if (entry.key[index] != static_cast<uint8_t>(key[index])) return false;
  }
  return true;
}

const Value* FindMapValue(const Value& map, const char* key,
                          uint32_t key_length) {
  const Value* found = nullptr;
  for (uint32_t index = 0; index < map.entry_count; ++index) {
    if (!MapKeyEquals(map.entries[index], key, key_length)) continue;
    if (found != nullptr) return nullptr;
    found = map.entries[index].value;
  }
  return found;
}

bool DecodeGrant(const PermissionTokenOrder& order, const Value* value,
                 PermissionTokenSet* grant) {
  if (value == nullptr || grant == nullptr || value->type != ValueType::kList ||
      value->element_count > PermissionTokenOrder::kMaximumTokens ||
      (value->element_count != 0 && value->elements == nullptr)) {
    return false;
  }
  grant->count = value->element_count;
  for (uint32_t index = 0; index < value->element_count; ++index) {
    const Value& token = value->elements[index];
    if (token.type != ValueType::kInteger || token.integer <= 0 ||
        static_cast<uint64_t>(token.integer) > UINT32_MAX) {
      return false;
    }
    grant->tokens[index] = static_cast<PermissionTokenId>(token.integer);
  }
  return ValidateGrant(order, *grant);
}

}  // namespace

bool DecodeObjectPermissionPolicy(const PermissionTokenOrder& order,
                                  const Value* value,
                                  ObjectPermissionPolicy* policy) {
  if (policy == nullptr || order.TokenCount() == 0) return false;
  ObjectPermissionPolicy decoded{};
  if (value == nullptr) {
    decoded.read.tokens[0] = order.Weakest();
    decoded.read.count = 1;
    decoded.write.tokens[0] = order.Weakest();
    decoded.write.count = 1;
    decoded.execute.tokens[0] = order.Weakest();
    decoded.execute.count = 1;
    *policy = decoded;
    return true;
  }
  if (value->type != ValueType::kMap || value->entries == nullptr ||
      value->entry_count != 3) {
    return false;
  }
  const Value* read = FindMapValue(*value, "read", 4);
  const Value* write = FindMapValue(*value, "write", 5);
  const Value* execute = FindMapValue(*value, "execute", 7);
  if (read == nullptr || write == nullptr || execute == nullptr ||
      !DecodeGrant(order, read, &decoded.read) ||
      !DecodeGrant(order, write, &decoded.write) ||
      !DecodeGrant(order, execute, &decoded.execute)) {
    return false;
  }
  *policy = decoded;
  return true;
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

bool CanManageObjectPermissions(uint64_t requester_user_id,
                                uint64_t owner_user_id,
                                bool has_strongest_token) {
  return requester_user_id != 0 && owner_user_id != 0 &&
         (requester_user_id == owner_user_id || has_strongest_token);
}

}  // namespace ooos
