#include "ooos/user_database.h"

#include "ooos/serialization.h"

namespace ooos {
namespace {

bool KeyEquals(const ValueMapEntry& entry, const char* key,
               uint32_t key_length) {
  if (entry.key == nullptr || entry.key_length != key_length) return false;
  for (uint32_t i = 0; i < key_length; ++i) {
    if (entry.key[i] != static_cast<uint8_t>(key[i])) return false;
  }
  return true;
}

const Value* FindField(const Value& map, const char* key,
                       uint32_t key_length) {
  if (map.type != ValueType::kMap || map.entries == nullptr) return nullptr;
  for (uint32_t i = 0; i < map.entry_count; ++i) {
    if (KeyEquals(map.entries[i], key, key_length))
      return map.entries[i].value;
  }
  return nullptr;
}

bool ReadU64(const Value* value, uint64_t* output) {
  if (value == nullptr || output == nullptr ||
      value->type != ValueType::kBytes || value->bytes == nullptr ||
      value->length != sizeof(uint64_t))
    return false;
  uint64_t decoded = 0;
  for (uint32_t i = 0; i < sizeof(uint64_t); ++i)
    decoded |= static_cast<uint64_t>(value->bytes[i]) << (i * 8);
  *output = decoded;
  return true;
}

bool RecordId(const Value& record, uint64_t* id) {
  return ReadU64(FindField(record, "id", 2), id);
}

bool FindEarlierAccount(const Value& users, uint32_t before_index,
                        uint64_t id, uint32_t* found_index) {
  uint32_t low = 0;
  uint32_t high = before_index;
  while (low < high) {
    const uint32_t middle = low + (high - low) / 2;
    uint64_t candidate_id = 0;
    if (!RecordId(users.elements[middle], &candidate_id)) return false;
    if (candidate_id < id) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  uint64_t candidate_id = 0;
  if (low >= before_index ||
      !RecordId(users.elements[low], &candidate_id) || candidate_id != id)
    return false;
  *found_index = low;
  return true;
}

bool TextField(const Value* value, uint32_t maximum_bytes,
               bool require_absolute_path) {
  if (value == nullptr || value->type != ValueType::kString ||
      value->bytes == nullptr || value->length == 0 ||
      value->length > maximum_bytes ||
      (require_absolute_path && value->bytes[0] != '/'))
    return false;
  for (uint32_t i = 0; i < value->length; ++i) {
    const uint8_t byte = value->bytes[i];
    if (byte == 0 || byte < 0x20 || byte == 0x7f) return false;
  }
  return true;
}

bool ReadTokens(const Value* value, const PermissionTokenOrder& order,
                PermissionTokenId* tokens, uint32_t* count) {
  if (value == nullptr || value->type != ValueType::kList ||
      value->elements == nullptr || value->element_count == 0 ||
      value->element_count > PermissionTokenOrder::kMaximumTokens ||
      tokens == nullptr || count == nullptr)
    return false;
  for (uint32_t i = 0; i < value->element_count; ++i) {
    const Value& token = value->elements[i];
    if (token.type != ValueType::kInteger || token.integer <= 0 ||
        static_cast<uint64_t>(token.integer) > UINT32_MAX)
      return false;
    tokens[i] = static_cast<PermissionTokenId>(token.integer);
  }
  uint32_t normalized_count = 0;
  if (!NormalizePermissionTokens(order, tokens, value->element_count,
                                 &normalized_count) ||
      normalized_count != value->element_count)
    return false;
  *count = value->element_count;
  return true;
}

bool ValidAccountName(const Value* value) {
  if (!TextField(value, kUserDatabaseMaximumNameBytes, false)) return false;
  for (uint32_t i = 0; i < value->length; ++i) {
    if (value->bytes[i] == '/' || value->bytes[i] == '\\') return false;
  }
  return true;
}

bool HashField(const Value* value) {
  return value != nullptr && value->type == ValueType::kBytes &&
         value->bytes != nullptr && value->length != 0 &&
         value->length <= kUserDatabaseMaximumPasswordHashBytes;
}

struct AccountView {
  uint64_t id;
  uint64_t parent_id;
  const Value* record;
  PermissionTokenId tokens[PermissionTokenOrder::kMaximumTokens];
  uint32_t token_count;
};

bool ReadAccount(const Value& record, bool root,
                 const PermissionTokenOrder& order, AccountView* account) {
  const uint32_t expected_fields = root ? 3 : 7;
  if (account == nullptr || record.type != ValueType::kMap ||
      record.entries == nullptr || record.entry_count != expected_fields)
    return false;
  const Value* id_value = FindField(record, "id", 2);
  const Value* parent_value = FindField(record, "parent_id", 9);
  const Value* tokens_value = FindField(record, "tokens", 6);
  uint64_t id = 0;
  uint64_t parent_id = 0;
  if (!ReadU64(id_value, &id) || !ReadU64(parent_value, &parent_id) ||
      !ReadTokens(tokens_value, order, account->tokens,
                  &account->token_count))
    return false;
  if (root) {
    if (id != kRootUserId || parent_id != 0 || account->token_count != 1 ||
        account->tokens[0] != order.Strongest())
      return false;
  } else {
    const Value* name = FindField(record, "name", 4);
    const Value* home = FindField(record, "home", 4);
    const Value* shell = FindField(record, "shell", 5);
    const Value* password_hash = FindField(record, "password_hash", 13);
    if (id <= kRootUserId || parent_id == 0 || parent_id >= id ||
        !ValidAccountName(name) ||
        !TextField(home, kUserDatabaseMaximumPathBytes, true) ||
        !TextField(shell, kUserDatabaseMaximumPathBytes, true) ||
        !HashField(password_hash))
      return false;
  }
  account->id = id;
  account->parent_id = parent_id;
  account->record = &record;
  return true;
}

bool ParentHasDelegation(const AccountView& child,
                         const AccountView& parent,
                         const PermissionTokenOrder& order) {
  for (uint32_t i = 0; i < child.token_count; ++i) {
    bool authorized = false;
    for (uint32_t j = 0; j < parent.token_count; ++j) {
      if (order.IsAtLeastAsStrong(parent.tokens[j], child.tokens[i])) {
        authorized = true;
        break;
      }
    }
    if (!authorized) return false;
  }
  return true;
}

}  // namespace

bool ValidateUserDatabase(const Value& root,
                          const PermissionTokenOrder& token_order,
                          UserDatabaseSummary* summary) {
  if (summary == nullptr || root.type != ValueType::kMap ||
      root.entries == nullptr || root.entry_count != 3)
    return false;
  const Value* version = FindField(root, "format_version", 14);
  const Value* next_id_value = FindField(root, "next_user_id", 12);
  const Value* users = FindField(root, "users", 5);
  uint64_t next_user_id = 0;
  if (version == nullptr || version->type != ValueType::kInteger ||
      version->integer != 1 || !ReadU64(next_id_value, &next_user_id) ||
      next_user_id <= kRootUserId ||
      users == nullptr || users->type != ValueType::kList ||
      users->elements == nullptr || users->element_count == 0 ||
      users->element_count > kUserDatabaseMaximumAccounts)
    return false;

  uint64_t previous_id = 0;
  for (uint32_t i = 0; i < users->element_count; ++i) {
    AccountView account{};
    if (!ReadAccount(users->elements[i], i == 0, token_order, &account))
      return false;
    if (i > 0 && account.id <= previous_id) return false;
    if (i > 0) {
      AccountView parent{};
      uint32_t parent_index = 0;
      if (!FindEarlierAccount(*users, i, account.parent_id, &parent_index) ||
          !ReadAccount(users->elements[parent_index], parent_index == 0,
                       token_order, &parent) ||
          !ParentHasDelegation(account, parent, token_order))
        return false;
      for (uint32_t prior = 1; prior < i; ++prior) {
        const Value* prior_name =
            FindField(users->elements[prior], "name", 4);
        const Value* name = FindField(users->elements[i], "name", 4);
        if (prior_name->length != name->length) continue;
        bool same = true;
        for (uint32_t byte = 0; byte < name->length; ++byte) {
          if (prior_name->bytes[byte] != name->bytes[byte]) {
            same = false;
            break;
          }
        }
        if (same) return false;
      }
    }
    previous_id = account.id;
  }
  if (next_user_id <= previous_id) return false;
  *summary = UserDatabaseSummary{next_user_id, users->element_count};
  return true;
}

}  // namespace ooos
