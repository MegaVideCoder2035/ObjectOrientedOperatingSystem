#ifndef OOOS_CORE_USER_DATABASE_H_
#define OOOS_CORE_USER_DATABASE_H_

#include <stdint.h>

#include "ooos/permissions.h"

namespace ooos {

using UserId = uint64_t;

constexpr UserId kRootUserId = 1;
constexpr uint32_t kUserDatabaseMaximumAccounts = 1024;
constexpr uint32_t kUserDatabaseMaximumNameBytes = 63;
constexpr uint32_t kUserDatabaseMaximumPathBytes = 255;
constexpr uint32_t kUserDatabaseMaximumPasswordHashBytes = 128;

struct UserDatabaseSummary {
  uint64_t next_user_id = 0;
  uint32_t account_count = 0;
};

// Version 1 is a map containing `format_version`, `next_user_id`, and an
// ordered `users` list. Root ID 1 has parent_id 0 and only id, parent_id, and
// tokens. Other records also carry name, home, shell, and password_hash bytes.
// Hash bytes are opaque to core; plaintext strings are never accepted there.
bool ValidateUserDatabase(const Value& root,
                          const PermissionTokenOrder& token_order,
                          UserDatabaseSummary* summary);

}  // namespace ooos

#endif  // OOOS_CORE_USER_DATABASE_H_
