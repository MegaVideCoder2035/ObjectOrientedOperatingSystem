#include "ooos/permissions.h"

namespace ooos {
namespace {

bool ContainsToken(const PermissionTokenId* tokens, uint32_t count,
                   PermissionTokenId token) {
  for (uint32_t index = 0; index < count; ++index) {
    if (tokens[index] == token) return true;
  }
  return false;
}

bool ContainsDominance(const TokenDominance* dominance, uint32_t count,
                       PermissionTokenId stronger,
                       PermissionTokenId weaker) {
  for (uint32_t index = 0; index < count; ++index) {
    if (dominance[index].stronger == stronger &&
        dominance[index].weaker == weaker) {
      return true;
    }
  }
  return false;
}

}  // namespace

bool PermissionTokenOrder::Initialize(
    const PermissionTokenId* tokens, uint32_t token_count,
    const TokenDominance* dominance, uint32_t dominance_count,
    PermissionTokenId weakest, PermissionTokenId strongest) {
  tokens_ = nullptr;
  token_count_ = 0;
  dominance_ = nullptr;
  dominance_count_ = 0;
  weakest_ = 0;
  strongest_ = 0;
  if (tokens == nullptr || token_count == 0 || dominance == nullptr ||
      dominance_count == 0 || weakest == 0 || strongest == 0) {
    return false;
  }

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

  for (uint32_t index = 0; index < dominance_count; ++index) {
    const TokenDominance& relation = dominance[index];
    if (!ContainsToken(tokens, token_count, relation.stronger) ||
        !ContainsToken(tokens, token_count, relation.weaker)) {
      return false;
    }
    for (uint32_t prior = 0; prior < index; ++prior) {
      if (dominance[prior].stronger == relation.stronger &&
          dominance[prior].weaker == relation.weaker) {
        return false;
      }
    }
  }

  for (uint32_t index = 0; index < token_count; ++index) {
    const PermissionTokenId token = tokens[index];
    if (!ContainsDominance(dominance, dominance_count, token, token) ||
        !ContainsDominance(dominance, dominance_count, strongest, token) ||
        !ContainsDominance(dominance, dominance_count, token, weakest)) {
      return false;
    }
  }

  for (uint32_t left = 0; left < token_count; ++left) {
    for (uint32_t right = left + 1; right < token_count; ++right) {
      const PermissionTokenId a = tokens[left];
      const PermissionTokenId b = tokens[right];
      if (ContainsDominance(dominance, dominance_count, a, b) &&
          ContainsDominance(dominance, dominance_count, b, a)) {
        return false;
      }
    }
  }

  for (uint32_t first = 0; first < token_count; ++first) {
    for (uint32_t second = 0; second < token_count; ++second) {
      const PermissionTokenId stronger = tokens[first];
      const PermissionTokenId middle = tokens[second];
      if (!ContainsDominance(dominance, dominance_count, stronger, middle))
        continue;
      for (uint32_t third = 0; third < token_count; ++third) {
        const PermissionTokenId weaker = tokens[third];
        if (ContainsDominance(dominance, dominance_count, middle, weaker) &&
            !ContainsDominance(dominance, dominance_count, stronger, weaker)) {
          return false;
        }
      }
    }
  }

  tokens_ = tokens;
  token_count_ = token_count;
  dominance_ = dominance;
  dominance_count_ = dominance_count;
  weakest_ = weakest;
  strongest_ = strongest;
  return true;
}

bool PermissionTokenOrder::Contains(PermissionTokenId token) const {
  return tokens_ != nullptr && ContainsToken(tokens_, token_count_, token);
}

bool PermissionTokenOrder::IsAtLeastAsStrong(
    PermissionTokenId stronger, PermissionTokenId weaker) const {
  return Contains(stronger) && Contains(weaker) &&
         ContainsDominance(dominance_, dominance_count_, stronger, weaker);
}

bool HasPermission(const PermissionTokenOrder& order,
                   const PermissionTokenId* held_tokens, uint32_t held_count,
                   const PermissionTokenId* granting_tokens,
                   uint32_t granting_count) {
  if (held_tokens == nullptr || granting_tokens == nullptr || held_count == 0 ||
      granting_count == 0) {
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

bool NormalizePermissionTokens(const PermissionTokenOrder& order,
                               PermissionTokenId* tokens, uint32_t count,
                               uint32_t* normalized_count) {
  if (tokens == nullptr || count == 0 || normalized_count == nullptr) {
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

}  // namespace ooos
