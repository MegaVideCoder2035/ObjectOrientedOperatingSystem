#include "ooos/vfs_credentials.h"

#include "test_harness.h"

namespace {

ooos::core::ProcessCredentialsAvailableEvent Snapshot(uint64_t process_id) {
  ooos::core::ProcessCredentialsAvailableEvent snapshot{};
  snapshot.process_id = process_id;
  snapshot.user_id = 1;
  snapshot.user_token_count = 1;
  snapshot.user_tokens[0] = 30;
  snapshot.process_token_count = 1;
  snapshot.process_tokens[0] = 20;
  return snapshot;
}

int StoreLookupAndRemove() {
  ooos::module::VfsCredentialTable credentials;
  const auto snapshot = Snapshot(7);
  OOOS_CHECK(credentials.Store(snapshot));
  OOOS_CHECK(credentials.Store(snapshot));
  const auto* found = credentials.Find(7);
  OOOS_CHECK(found != nullptr && found->user_id == 1);
  OOOS_CHECK(found->user_tokens[0] == 30 &&
             found->process_tokens[0] == 20);

  auto changed = snapshot;
  changed.process_tokens[0] = 30;
  OOOS_CHECK(!credentials.Store(changed));
  OOOS_CHECK(credentials.Find(7) == nullptr);

  OOOS_CHECK(credentials.Store(snapshot));
  OOOS_CHECK(credentials.Remove(7));
  OOOS_CHECK(credentials.Find(7) == nullptr);
  OOOS_CHECK(!credentials.Remove(7));
  return 0;
}

int RejectInvalidAndBoundCapacity() {
  ooos::module::VfsCredentialTable credentials;
  auto invalid = Snapshot(1);
  invalid.user_id = 0;
  OOOS_CHECK(!credentials.Store(invalid));
  invalid = Snapshot(1);
  invalid.process_tokens[0] = 0;
  OOOS_CHECK(!credentials.Store(invalid));

  for (uint32_t index = 0;
       index < ooos::module::VfsCredentialTable::kCapacity; ++index) {
    OOOS_CHECK(credentials.Store(Snapshot(index + 1)));
  }
  OOOS_CHECK(!credentials.Store(
      Snapshot(ooos::module::VfsCredentialTable::kCapacity + 1)));
  OOOS_CHECK(credentials.Remove(4));
  OOOS_CHECK(credentials.Store(
      Snapshot(ooos::module::VfsCredentialTable::kCapacity + 1)));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"vfs_credentials.store_lookup_remove", StoreLookupAndRemove},
      {"vfs_credentials.validation_and_capacity", RejectInvalidAndBoundCapacity},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
