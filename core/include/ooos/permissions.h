#ifndef OOOS_CORE_PERMISSIONS_H_
#define OOOS_CORE_PERMISSIONS_H_

#include <stdint.h>

namespace ooos {

struct Value;

using PermissionTokenId = uint32_t;

enum class PermissionKind : uint8_t { kRead, kWrite, kExecute };

struct ResourceShareEntry {
  PermissionTokenId token;
  uint64_t share;
};

// The configuration supplies a row-major byte matrix. Row i dominates column
// j when that byte is one. A stronger token automatically includes every
// weaker token in the relation. At most 128 configured tokens are supported.
// The token IDs are copied; the matrix must stay alive and unchanged after
// Initialize.
class PermissionTokenOrder {
 public:
  static constexpr uint32_t kMaximumTokens = 128;

  bool Initialize(const PermissionTokenId* tokens, uint32_t token_count,
                  const uint8_t* dominance_matrix,
                  uint64_t dominance_matrix_bytes, PermissionTokenId weakest,
                  PermissionTokenId strongest);

  bool IsAtLeastAsStrong(PermissionTokenId stronger,
                         PermissionTokenId weaker) const;
  bool Contains(PermissionTokenId token) const;
  uint32_t TokenCount() const { return token_count_; }
  PermissionTokenId Weakest() const { return weakest_; }
  PermissionTokenId Strongest() const { return strongest_; }

 private:
  PermissionTokenId tokens_[kMaximumTokens]{};
  uint32_t token_count_ = 0;
  const uint8_t* dominance_matrix_ = nullptr;
  PermissionTokenId weakest_ = 0;
  PermissionTokenId strongest_ = 0;
};

struct PermissionPolicy {
  PermissionTokenOrder order;
  PermissionTokenId superuser_token = 0;
};

struct PermissionTokenSet {
  PermissionTokenId tokens[PermissionTokenOrder::kMaximumTokens]{};
  uint32_t count = 0;
};

// Reads a versioned core Value map with fields `format_version`, `tokens`,
// `dominance`, `weakest`, and `strongest`. Matrix storage must remain alive
// and unchanged while the policy is in use. The superuser holds the configured
// strongest token.
bool DecodePermissionPolicy(const Value& root, PermissionPolicy* policy);

// A subject has a listed permission when one held token is at least as strong
// as one token that grants the permission. Lists are non-empty and bounded by
// the configured token count.
bool HasPermission(const PermissionTokenOrder& order,
                   const PermissionTokenId* held_tokens,
                   uint32_t held_count,
                   const PermissionTokenId* granting_tokens,
                   uint32_t granting_count);

// Both the user's token set and the process's token set must independently
// satisfy at least one grant. This is the authorization rule for a resource
// accessed by a process acting as a user.
bool HasEffectivePermission(
    const PermissionTokenOrder& order,
    const PermissionTokenId* user_tokens, uint32_t user_token_count,
    const PermissionTokenId* process_tokens, uint32_t process_token_count,
    const PermissionTokenId* granting_tokens, uint32_t granting_count);

// Removes weaker tokens from a valid non-empty held-token list in place.
// Returns false for an empty list, unknown token, or invalid argument.
bool NormalizePermissionTokens(const PermissionTokenOrder& order,
                               PermissionTokenId* tokens, uint32_t count,
                               uint32_t* normalized_count);

// A resource-share table has exactly one entry per configured token. Stronger
// tokens must receive a share greater than or equal to weaker tokens.
bool ValidateResourceShareTable(const PermissionTokenOrder& order,
                                const ResourceShareEntry* entries,
                                uint32_t count);

// Returns min(user share, process share), where each subject's share is the
// largest value assigned to any token it holds.
bool EffectiveResourceShare(
    const PermissionTokenOrder& order,
    const PermissionTokenId* user_tokens, uint32_t user_token_count,
    const ResourceShareEntry* user_shares, uint32_t user_share_count,
    const PermissionTokenId* process_tokens, uint32_t process_token_count,
    const ResourceShareEntry* process_shares, uint32_t process_share_count,
    uint64_t* effective_share);

}  // namespace ooos

#endif  // OOOS_CORE_PERMISSIONS_H_
