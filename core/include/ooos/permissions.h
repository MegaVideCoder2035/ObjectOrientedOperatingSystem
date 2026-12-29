#ifndef OOOS_CORE_PERMISSIONS_H_
#define OOOS_CORE_PERMISSIONS_H_

#include <stdint.h>

namespace ooos {

using PermissionTokenId = uint32_t;

enum class PermissionKind : uint8_t { kRead, kWrite, kExecute };

struct TokenDominance {
  PermissionTokenId stronger;
  PermissionTokenId weaker;
};

// The configuration supplies the complete reflexive dominance relation. A
// stronger token automatically includes every weaker token in the relation.
class PermissionTokenOrder {
 public:
  bool Initialize(const PermissionTokenId* tokens, uint32_t token_count,
                  const TokenDominance* dominance,
                  uint32_t dominance_count, PermissionTokenId weakest,
                  PermissionTokenId strongest);

  bool IsAtLeastAsStrong(PermissionTokenId stronger,
                         PermissionTokenId weaker) const;
  bool Contains(PermissionTokenId token) const;
  PermissionTokenId Weakest() const { return weakest_; }
  PermissionTokenId Strongest() const { return strongest_; }

 private:
  const PermissionTokenId* tokens_ = nullptr;
  uint32_t token_count_ = 0;
  const TokenDominance* dominance_ = nullptr;
  uint32_t dominance_count_ = 0;
  PermissionTokenId weakest_ = 0;
  PermissionTokenId strongest_ = 0;
};

// A subject has a listed permission when one held token is at least as strong
// as one token that grants the permission. Token lists must be non-empty.
bool HasPermission(const PermissionTokenOrder& order,
                   const PermissionTokenId* held_tokens,
                   uint32_t held_count,
                   const PermissionTokenId* granting_tokens,
                   uint32_t granting_count);

// Removes weaker tokens from a valid non-empty held-token list in place.
// Returns false for an empty list, unknown token, or invalid argument.
bool NormalizePermissionTokens(const PermissionTokenOrder& order,
                               PermissionTokenId* tokens, uint32_t count,
                               uint32_t* normalized_count);

}  // namespace ooos

#endif  // OOOS_CORE_PERMISSIONS_H_
