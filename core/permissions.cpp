#include "ooos/permissions.h"

#include "ooos/serialization.h"

namespace ooos {
namespace {

bool ContainsToken(const PermissionTokenId* tokens, uint32_t count,
                   PermissionTokenId token) {
  for (uint32_t index = 0; index < count; ++index) {
    if (tokens[index] == token) return true;
  }
  return false;
}

uint32_t FindTokenIndex(const PermissionTokenId* tokens, uint32_t count,
                        PermissionTokenId token) {
  for (uint32_t index = 0; index < count; ++index) {
    if (tokens[index] == token) return index;
  }
  return UINT32_MAX;
}

bool KeyEquals(const ValueMapEntry& entry, const char* key,
               uint32_t key_length) {
  if (entry.key == nullptr || entry.key_length != key_length) return false;
  for (uint32_t index = 0; index < key_length; ++index) {
    if (entry.key[index] != static_cast<uint8_t>(key[index])) return false;
  }
  return true;
}

bool FindField(const Value& map, const char* key, uint32_t key_length,
               const Value** value) {
  for (uint32_t index = 0; index < map.entry_count; ++index) {
    if (!KeyEquals(map.entries[index], key, key_length)) continue;
    if (map.entries[index].value == nullptr) return false;
    *value = map.entries[index].value;
    return true;
  }
  return false;
}

bool PositiveU32(const Value& value, uint32_t* result) {
  if (value.type != ValueType::kInteger || value.integer <= 0 ||
      static_cast<uint64_t>(value.integer) > UINT32_MAX) {
    return false;
  }
  *result = static_cast<uint32_t>(value.integer);
  return true;
}

bool FindShare(const ResourceShareEntry* entries, uint32_t count,
               PermissionTokenId token, uint64_t* share) {
  for (uint32_t index = 0; index < count; ++index) {
    if (entries[index].token == token) {
      *share = entries[index].share;
      return true;
    }
  }
  return false;
}

bool SubjectShare(const PermissionTokenOrder& order,
                  const PermissionTokenId* tokens, uint32_t token_count,
                  const ResourceShareEntry* entries, uint32_t entry_count,
                  uint64_t* share) {
  if (tokens == nullptr || token_count == 0 ||
      token_count > PermissionTokenOrder::kMaximumTokens || share == nullptr ||
      !ValidateResourceShareTable(order, entries, entry_count)) {
    return false;
  }
  uint64_t maximum = 0;
  for (uint32_t index = 0; index < token_count; ++index) {
    uint64_t token_share = 0;
    if (!order.Contains(tokens[index]) ||
        !FindShare(entries, entry_count, tokens[index], &token_share)) {
      return false;
    }
    if (index == 0 || token_share > maximum) maximum = token_share;
  }
  *share = maximum;
  return true;
}

}  // namespace

bool PermissionTokenOrder::Initialize(
    const PermissionTokenId* tokens, uint32_t token_count,
    const uint8_t* dominance_matrix, uint64_t dominance_matrix_bytes,
    PermissionTokenId weakest, PermissionTokenId strongest) {
  for (uint32_t index = 0; index < kMaximumTokens; ++index) tokens_[index] = 0;
  token_count_ = 0;
  dominance_matrix_ = nullptr;
  weakest_ = 0;
  strongest_ = 0;
  if (tokens == nullptr || token_count == 0 ||
      token_count > kMaximumTokens || dominance_matrix == nullptr ||
      weakest == 0 || strongest == 0) {
    return false;
  }
  const uint64_t matrix_bytes =
      static_cast<uint64_t>(token_count) * token_count;
  if (dominance_matrix_bytes != matrix_bytes) return false;

  for (uint32_t index = 0; index < token_count; ++index) {
    if (tokens[index] == 0) return false;
    for (uint32_t prior = 0; prior < index; ++prior) {
      if (tokens[prior] == tokens[index]) return false;
    }
  }
  if (!ContainsToken(tokens, token_count, weakest) ||
      !ContainsToken(tokens, token_count, strongest)) {
    return false;
  }
  const uint32_t weakest_index = FindTokenIndex(tokens, token_count, weakest);
  const uint32_t strongest_index =
      FindTokenIndex(tokens, token_count, strongest);

  for (uint32_t index = 0; index < token_count; ++index) {
    const uint64_t row = static_cast<uint64_t>(index) * token_count;
    if (dominance_matrix[row + index] != 1 ||
        dominance_matrix[static_cast<uint64_t>(strongest_index) * token_count +
                         index] != 1 ||
        dominance_matrix[row + weakest_index] != 1) return false;
    for (uint32_t other = 0; other < token_count; ++other) {
      if (dominance_matrix[row + other] > 1) return false;
    }
  }

  for (uint32_t left = 0; left < token_count; ++left) {
    for (uint32_t right = left + 1; right < token_count; ++right) {
      if (dominance_matrix[static_cast<uint64_t>(left) * token_count + right] &&
          dominance_matrix[static_cast<uint64_t>(right) * token_count + left]) {
        return false;
      }
    }
  }

  for (uint32_t first = 0; first < token_count; ++first) {
    const uint64_t first_row = static_cast<uint64_t>(first) * token_count;
    for (uint32_t second = 0; second < token_count; ++second) {
      const uint64_t second_row = static_cast<uint64_t>(second) * token_count;
      if (!dominance_matrix[first_row + second]) continue;
      for (uint32_t third = 0; third < token_count; ++third) {
        if (dominance_matrix[second_row + third] &&
            !dominance_matrix[first_row + third]) {
          return false;
        }
      }
    }
  }

  for (uint32_t index = 0; index < token_count; ++index)
    tokens_[index] = tokens[index];
  token_count_ = token_count;
  dominance_matrix_ = dominance_matrix;
  weakest_ = weakest;
  strongest_ = strongest;
  return true;
}

bool PermissionTokenOrder::Contains(PermissionTokenId token) const {
  return ContainsToken(tokens_, token_count_, token);
}

bool PermissionTokenOrder::IsAtLeastAsStrong(
    PermissionTokenId stronger, PermissionTokenId weaker) const {
  const uint32_t stronger_index =
      FindTokenIndex(tokens_, token_count_, stronger);
  const uint32_t weaker_index = FindTokenIndex(tokens_, token_count_, weaker);
  return dominance_matrix_ != nullptr && stronger_index != UINT32_MAX &&
         weaker_index != UINT32_MAX &&
         dominance_matrix_[static_cast<uint64_t>(stronger_index) *
                               token_count_ +
                           weaker_index] == 1;
}

bool HasPermission(const PermissionTokenOrder& order,
                   const PermissionTokenId* held_tokens, uint32_t held_count,
                   const PermissionTokenId* granting_tokens,
                   uint32_t granting_count) {
  if (held_tokens == nullptr || granting_tokens == nullptr || held_count == 0 ||
      granting_count == 0 ||
      held_count > PermissionTokenOrder::kMaximumTokens ||
      granting_count > PermissionTokenOrder::kMaximumTokens) {
    return false;
  }
  for (uint32_t held = 0; held < held_count; ++held) {
    if (!order.Contains(held_tokens[held])) return false;
  }
  for (uint32_t grant = 0; grant < granting_count; ++grant) {
    if (!order.Contains(granting_tokens[grant])) return false;
  }
  for (uint32_t held = 0; held < held_count; ++held) {
    for (uint32_t grant = 0; grant < granting_count; ++grant) {
      if (order.IsAtLeastAsStrong(held_tokens[held], granting_tokens[grant]))
        return true;
    }
  }
  return false;
}

bool HasEffectivePermission(
    const PermissionTokenOrder& order,
    const PermissionTokenId* user_tokens, uint32_t user_token_count,
    const PermissionTokenId* process_tokens, uint32_t process_token_count,
    const PermissionTokenId* granting_tokens, uint32_t granting_count) {
  return HasPermission(order, user_tokens, user_token_count, granting_tokens,
                       granting_count) &&
         HasPermission(order, process_tokens, process_token_count,
                       granting_tokens, granting_count);
}

bool NormalizePermissionTokens(const PermissionTokenOrder& order,
                               PermissionTokenId* tokens, uint32_t count,
                               uint32_t* normalized_count) {
  if (tokens == nullptr || count == 0 ||
      count > PermissionTokenOrder::kMaximumTokens ||
      normalized_count == nullptr) {
    return false;
  }
  for (uint32_t index = 0; index < count; ++index) {
    if (!order.Contains(tokens[index])) return false;
  }
  uint32_t index = 0;
  while (index < count) {
    bool removed_current = false;
    uint32_t other = index + 1;
    while (other < count) {
      if (order.IsAtLeastAsStrong(tokens[index], tokens[other])) {
        for (uint32_t move = other; move + 1 < count; ++move)
          tokens[move] = tokens[move + 1];
        --count;
      } else if (order.IsAtLeastAsStrong(tokens[other], tokens[index])) {
        for (uint32_t move = index; move + 1 < count; ++move)
          tokens[move] = tokens[move + 1];
        --count;
        removed_current = true;
        break;
      } else {
        ++other;
      }
    }
    if (!removed_current) ++index;
  }
  *normalized_count = count;
  return true;
}

bool ValidateResourceShareTable(const PermissionTokenOrder& order,
                                const ResourceShareEntry* entries,
                                uint32_t count) {
  if (entries == nullptr || count != order.TokenCount() || count == 0)
    return false;
  for (uint32_t index = 0; index < count; ++index) {
    if (!order.Contains(entries[index].token)) return false;
    for (uint32_t prior = 0; prior < index; ++prior) {
      if (entries[prior].token == entries[index].token) return false;
    }
  }
  for (uint32_t stronger = 0; stronger < count; ++stronger) {
    for (uint32_t weaker = 0; weaker < count; ++weaker) {
      if (!order.IsAtLeastAsStrong(entries[stronger].token,
                                   entries[weaker].token)) {
        continue;
      }
      if (entries[stronger].share < entries[weaker].share) return false;
    }
  }
  return true;
}

bool EffectiveResourceShare(
    const PermissionTokenOrder& order,
    const PermissionTokenId* user_tokens, uint32_t user_token_count,
    const ResourceShareEntry* user_shares, uint32_t user_share_count,
    const PermissionTokenId* process_tokens, uint32_t process_token_count,
    const ResourceShareEntry* process_shares, uint32_t process_share_count,
    uint64_t* effective_share) {
  if (effective_share == nullptr) return false;
  uint64_t user_share = 0;
  uint64_t process_share = 0;
  if (!SubjectShare(order, user_tokens, user_token_count, user_shares,
                    user_share_count, &user_share) ||
      !SubjectShare(order, process_tokens, process_token_count, process_shares,
                    process_share_count, &process_share)) {
    return false;
  }
  *effective_share = user_share < process_share ? user_share : process_share;
  return true;
}

bool DecodePermissionPolicy(const Value& root, PermissionPolicy* policy) {
  if (policy == nullptr || root.type != ValueType::kMap ||
      root.entries == nullptr || root.entry_count != 5) {
    return false;
  }
  const Value* version = nullptr;
  const Value* token_values = nullptr;
  const Value* matrix = nullptr;
  const Value* weakest = nullptr;
  const Value* strongest = nullptr;
  if (!FindField(root, "format_version", 14, &version) ||
      !FindField(root, "tokens", 6, &token_values) ||
      !FindField(root, "dominance", 9, &matrix) ||
      !FindField(root, "weakest", 7, &weakest) ||
      !FindField(root, "strongest", 9, &strongest) ||
      version->type != ValueType::kInteger || version->integer != 1 ||
      token_values->type != ValueType::kList ||
      token_values->elements == nullptr || token_values->element_count == 0 ||
      token_values->element_count > PermissionTokenOrder::kMaximumTokens ||
      matrix->type != ValueType::kBytes || matrix->bytes == nullptr) {
    return false;
  }

  PermissionTokenId tokens[PermissionTokenOrder::kMaximumTokens]{};
  const uint32_t token_count = token_values->element_count;
  for (uint32_t index = 0; index < token_count; ++index) {
    if (!PositiveU32(token_values->elements[index], &tokens[index]))
      return false;
  }
  uint32_t weakest_id = 0;
  uint32_t strongest_id = 0;
  if (!PositiveU32(*weakest, &weakest_id) ||
      !PositiveU32(*strongest, &strongest_id)) {
    return false;
  }

  PermissionPolicy decoded{};
  if (!decoded.order.Initialize(tokens, token_count, matrix->bytes,
                                matrix->length, weakest_id, strongest_id)) {
    return false;
  }
  decoded.superuser_token = strongest_id;
  *policy = decoded;
  return true;
}

}  // namespace ooos
