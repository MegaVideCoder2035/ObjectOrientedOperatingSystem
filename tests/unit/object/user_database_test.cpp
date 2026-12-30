#include <cstdint>

#include "ooos/permissions.h"
#include "ooos/serialization.h"
#include "ooos/user_database.h"
#include "test_harness.h"

namespace {

constexpr ooos::PermissionTokenId kTokens[] = {1, 2};
constexpr uint8_t kDominance[] = {1, 0, 1, 1};
constexpr uint8_t kRootIdKey[] = "id";
constexpr uint8_t kParentIdKey[] = "parent_id";
constexpr uint8_t kTokensKey[] = "tokens";
constexpr uint8_t kNameKey[] = "name";
constexpr uint8_t kHomeKey[] = "home";
constexpr uint8_t kShellKey[] = "shell";
constexpr uint8_t kPasswordHashKey[] = "password_hash";
constexpr uint8_t kVersionKey[] = "format_version";
constexpr uint8_t kNextIdKey[] = "next_user_id";
constexpr uint8_t kUsersKey[] = "users";

struct AccountStorage {
  uint8_t id_bytes[8]{};
  uint8_t parent_id_bytes[8]{};
  ooos::Value id{};
  ooos::Value parent_id{};
  ooos::Value token_values[1]{};
  ooos::Value tokens{};
  ooos::Value name{};
  ooos::Value home{};
  ooos::Value shell{};
  ooos::Value password_hash{};
  ooos::ValueMapEntry fields[7]{};
  ooos::Value record{};
};

bool MakeOrder(ooos::PermissionTokenOrder* order) {
  return order->Initialize(kTokens, 2, kDominance, sizeof(kDominance), 1, 2);
}

ooos::Value Integer(int64_t integer) {
  ooos::Value value{};
  value.type = ooos::ValueType::kInteger;
  value.integer = integer;
  return value;
}

ooos::Value U64(uint64_t integer, uint8_t bytes[8]) {
  for (uint32_t i = 0; i < 8; ++i)
    bytes[i] = static_cast<uint8_t>(integer >> (i * 8));
  ooos::Value value{};
  value.type = ooos::ValueType::kBytes;
  value.bytes = bytes;
  value.length = 8;
  return value;
}

ooos::Value Text(const char* text, uint32_t length) {
  ooos::Value value{};
  value.type = ooos::ValueType::kString;
  value.bytes = reinterpret_cast<const uint8_t*>(text);
  value.length = length;
  return value;
}

ooos::Value Bytes(const uint8_t* bytes, uint32_t length) {
  ooos::Value value{};
  value.type = ooos::ValueType::kBytes;
  value.bytes = bytes;
  value.length = length;
  return value;
}

void MakeRoot(AccountStorage* account) {
  account->id = U64(1, account->id_bytes);
  account->parent_id = U64(0, account->parent_id_bytes);
  account->token_values[0] = Integer(2);
  account->tokens.type = ooos::ValueType::kList;
  account->tokens.elements = account->token_values;
  account->tokens.element_count = 1;
  account->fields[0] = {2, kRootIdKey, &account->id};
  account->fields[1] = {9, kParentIdKey, &account->parent_id};
  account->fields[2] = {6, kTokensKey, &account->tokens};
  account->record.type = ooos::ValueType::kMap;
  account->record.entries = account->fields;
  account->record.entry_count = 3;
}

void MakeUser(AccountStorage* account, uint64_t id, uint64_t parent_id,
              uint32_t token, const char* name, const char* home,
              const char* shell, const uint8_t* hash, uint32_t hash_length,
              bool hash_is_string = false) {
  account->id = U64(id, account->id_bytes);
  account->parent_id = U64(parent_id, account->parent_id_bytes);
  account->token_values[0] = Integer(token);
  account->tokens.type = ooos::ValueType::kList;
  account->tokens.elements = account->token_values;
  account->tokens.element_count = 1;
  account->name = Text(name, static_cast<uint32_t>(__builtin_strlen(name)));
  account->home = Text(home, static_cast<uint32_t>(__builtin_strlen(home)));
  account->shell = Text(shell, static_cast<uint32_t>(__builtin_strlen(shell)));
  account->password_hash = hash_is_string
                               ? Text(reinterpret_cast<const char*>(hash),
                                      hash_length)
                               : Bytes(hash, hash_length);
  account->fields[0] = {2, kRootIdKey, &account->id};
  account->fields[1] = {9, kParentIdKey, &account->parent_id};
  account->fields[2] = {6, kTokensKey, &account->tokens};
  account->fields[3] = {4, kNameKey, &account->name};
  account->fields[4] = {4, kHomeKey, &account->home};
  account->fields[5] = {5, kShellKey, &account->shell};
  account->fields[6] = {13, kPasswordHashKey, &account->password_hash};
  account->record.type = ooos::ValueType::kMap;
  account->record.entries = account->fields;
  account->record.entry_count = 7;
}

ooos::Value Database(const ooos::Value* accounts, uint32_t account_count,
                     uint64_t next_id, uint8_t next_id_bytes[8],
                     ooos::ValueMapEntry fields[3], ooos::Value* version,
                     ooos::Value* next, ooos::Value* users) {
  *version = Integer(1);
  *next = U64(next_id, next_id_bytes);
  users->type = ooos::ValueType::kList;
  users->elements = accounts;
  users->element_count = account_count;
  fields[0] = {14, kVersionKey, version};
  fields[1] = {12, kNextIdKey, next};
  fields[2] = {5, kUsersKey, users};
  ooos::Value database{};
  database.type = ooos::ValueType::kMap;
  database.entries = fields;
  database.entry_count = 3;
  return database;
}

int ValidRootAndDelegatedAccounts() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(MakeOrder(&order));
  AccountStorage root{};
  AccountStorage alice{};
  AccountStorage bob{};
  MakeRoot(&root);
  const uint8_t hash[] = {0, 0xA5, 0xFF, 0x10};
  constexpr uint64_t kFirstLargeId = UINT64_C(0x8000000000000000);
  MakeUser(&alice, kFirstLargeId, 1, 1, "alice", "/home/alice", "/bin/oopsl",
           hash, sizeof(hash));
  MakeUser(&bob, kFirstLargeId + 1, kFirstLargeId, 1, "bob", "/home/bob",
           "/bin/oopsl", hash, sizeof(hash));
  const ooos::Value accounts[] = {root.record, alice.record, bob.record};
  uint8_t next_id_bytes[8]{};
  ooos::ValueMapEntry fields[3]{};
  ooos::Value version{}, next{}, users{};
  ooos::Value database = Database(accounts, 3, kFirstLargeId + 2, next_id_bytes,
                                  fields,
                                  &version, &next, &users);
  ooos::UserDatabaseSummary summary{};
  OOOS_CHECK(ooos::ValidateUserDatabase(database, order, &summary));
  OOOS_CHECK(summary.account_count == 3 &&
             summary.next_user_id == kFirstLargeId + 2);
  return 0;
}

int RejectEscalationAndPlaintext() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(MakeOrder(&order));
  AccountStorage root{};
  AccountStorage alice{};
  AccountStorage bob{};
  MakeRoot(&root);
  const uint8_t hash[] = {0xA5, 0x5A};
  MakeUser(&alice, 2, 1, 1, "alice", "/home/alice", "/bin/oopsl", hash,
           sizeof(hash));
  MakeUser(&bob, 3, 2, 2, "bob", "/home/bob", "/bin/oopsl", hash,
           sizeof(hash));
  const ooos::Value accounts[] = {root.record, alice.record, bob.record};
  uint8_t next_id_bytes[8]{};
  ooos::ValueMapEntry fields[3]{};
  ooos::Value version{}, next{}, users{};
  ooos::Value database = Database(accounts, 3, 4, next_id_bytes, fields,
                                  &version, &next, &users);
  ooos::UserDatabaseSummary summary{};
  OOOS_CHECK(!ooos::ValidateUserDatabase(database, order, &summary));

  MakeUser(&bob, 3, 2, 1, "bob", "/home/bob", "/bin/oopsl", hash,
           sizeof(hash), true);
  database = Database(accounts, 3, 4, next_id_bytes, fields, &version, &next,
                      &users);
  OOOS_CHECK(!ooos::ValidateUserDatabase(database, order, &summary));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"user_database.valid_root_and_delegated_accounts",
       ValidRootAndDelegatedAccounts},
      {"user_database.reject_escalation_and_plaintext",
       RejectEscalationAndPlaintext},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
