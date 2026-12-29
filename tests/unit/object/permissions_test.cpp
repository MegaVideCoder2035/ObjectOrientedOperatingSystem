#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "ooos/permissions.h"
#include "ooos/serialization.h"
#include "test_harness.h"

namespace {

struct PolicyTestMemory {
  uint32_t allocations = 0;
  uint32_t releases = 0;
};

void* AllocatePolicyMemory(void* context, uint64_t size, uint64_t alignment) {
  (void)alignment;
  auto* memory = static_cast<PolicyTestMemory*>(context);
  void* allocation = std::malloc(static_cast<size_t>(size));
  if (allocation != nullptr) ++memory->allocations;
  return allocation;
}

void ReleasePolicyMemory(void* context, void* allocation, uint64_t size,
                         uint64_t alignment) {
  (void)size;
  (void)alignment;
  auto* memory = static_cast<PolicyTestMemory*>(context);
  if (allocation != nullptr) {
    ++memory->releases;
    std::free(allocation);
  }
}

constexpr ooos::PermissionTokenId kWeak = 1;
constexpr ooos::PermissionTokenId kRead = 2;
constexpr ooos::PermissionTokenId kWrite = 3;
constexpr ooos::PermissionTokenId kAdmin = 4;
constexpr ooos::PermissionTokenId kExtra = 5;

const ooos::PermissionTokenId kTokens[] = {kWeak, kRead, kWrite, kAdmin};
const uint8_t kOrder[] = {
    1, 0, 0, 0,  // weakest
    1, 1, 0, 0,  // read
    1, 0, 1, 0,  // write (incomparable with read)
    1, 1, 1, 1,  // admin
};

bool Initialize(ooos::PermissionTokenOrder* order) {
  return order->Initialize(kTokens, sizeof(kTokens) / sizeof(kTokens[0]),
                           kOrder, sizeof(kOrder), kWeak, kAdmin);
}

int ValidOrderAndPermission() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(Initialize(&order));
  OOOS_CHECK(order.Weakest() == kWeak);
  OOOS_CHECK(order.Strongest() == kAdmin);
  OOOS_CHECK(order.IsAtLeastAsStrong(kAdmin, kRead));
  OOOS_CHECK(!order.IsAtLeastAsStrong(kRead, kWrite));
  const ooos::PermissionTokenId held[] = {kAdmin};
  const ooos::PermissionTokenId grant[] = {kWrite};
  OOOS_CHECK(ooos::HasPermission(order, held, 1, grant, 1));
  return 0;
}

int NormalizeHeldTokens() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(Initialize(&order));
  ooos::PermissionTokenId held[] = {kWeak, kRead, kAdmin, kWrite, kRead};
  uint32_t count = 0;
  OOOS_CHECK(ooos::NormalizePermissionTokens(order, held, 5, &count));
  OOOS_CHECK(count == 1);
  OOOS_CHECK(held[0] == kAdmin);
  return 0;
}

int PreserveIncomparableTokens() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(Initialize(&order));
  const ooos::PermissionTokenId held[] = {kRead};
  const ooos::PermissionTokenId grant[] = {kWrite};
  OOOS_CHECK(!ooos::HasPermission(order, held, 1, grant, 1));
  ooos::PermissionTokenId tokens[] = {kRead, kWrite};
  uint32_t count = 0;
  OOOS_CHECK(ooos::NormalizePermissionTokens(order, tokens, 2, &count));
  OOOS_CHECK(count == 2);
  OOOS_CHECK(tokens[0] == kRead && tokens[1] == kWrite);
  return 0;
}

int RequireBothUserAndProcessPermission() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(Initialize(&order));
  const ooos::PermissionTokenId user_admin[] = {kAdmin};
  const ooos::PermissionTokenId process_read[] = {kRead};
  const ooos::PermissionTokenId user_read[] = {kRead};
  const ooos::PermissionTokenId process_write[] = {kWrite};
  const ooos::PermissionTokenId read_grant[] = {kRead};
  const ooos::PermissionTokenId write_grant[] = {kWrite};

  OOOS_CHECK(ooos::HasEffectivePermission(
      order, user_admin, 1, process_read, 1, read_grant, 1));
  OOOS_CHECK(!ooos::HasEffectivePermission(
      order, user_read, 1, process_write, 1, read_grant, 1));
  OOOS_CHECK(!ooos::HasEffectivePermission(
      order, user_read, 1, process_write, 1, write_grant, 1));
  OOOS_CHECK(!ooos::HasEffectivePermission(
      order, user_admin, 1, nullptr, 0, read_grant, 1));
  OOOS_CHECK(!ooos::HasEffectivePermission(
      order, user_admin, 1, process_read, 1, nullptr, 0));
  return 0;
}

int RejectInvalidOrder() {
  ooos::PermissionTokenOrder order;
  const uint8_t cyclic[] = {
      1, 0, 0, 0,
      1, 1, 0, 1,
      1, 0, 1, 0,
      1, 1, 1, 1,
  };
  OOOS_CHECK(!order.Initialize(kTokens, 4, cyclic, sizeof(cyclic), kWeak,
                               kAdmin));
  OOOS_CHECK(!ooos::HasPermission(order, kTokens, 1, kTokens, 1));
  return 0;
}

int RejectMalformedMatrixAndOversizedOrder() {
  ooos::PermissionTokenOrder order;
  uint8_t malformed[sizeof(kOrder)];
  for (uint32_t index = 0; index < sizeof(kOrder); ++index)
    malformed[index] = kOrder[index];
  malformed[3] = 2;
  OOOS_CHECK(!order.Initialize(kTokens, 4, malformed, sizeof(malformed),
                               kWeak, kAdmin));
  OOOS_CHECK(!order.Initialize(kTokens, 4, kOrder, sizeof(kOrder) - 1, kWeak,
                               kAdmin));
  OOOS_CHECK(!order.Initialize(kTokens, 129, kOrder, sizeof(kOrder), kWeak,
                               kAdmin));
  return 0;
}

int RejectNonTransitiveOrder() {
  ooos::PermissionTokenOrder order;
  const ooos::PermissionTokenId tokens[] = {kWeak, kRead, kWrite, kAdmin,
                                            kExtra};
  const uint8_t non_transitive[] = {
      1, 0, 0, 0, 0,  // weakest
      1, 1, 0, 0, 1,  // read >= extra
      1, 0, 1, 0, 0,  // write
      1, 1, 1, 1, 1,  // admin
      1, 0, 1, 0, 1,  // extra >= write, but read !>= write
  };
  OOOS_CHECK(!order.Initialize(tokens, 5, non_transitive,
                               sizeof(non_transitive), kWeak, kAdmin));
  return 0;
}

int RejectUnknownAndEmptySets() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(Initialize(&order));
  const ooos::PermissionTokenId unknown[] = {99};
  const ooos::PermissionTokenId valid[] = {kWeak};
  OOOS_CHECK(!ooos::HasPermission(order, unknown, 1, valid, 1));
  OOOS_CHECK(!ooos::HasPermission(order, valid, 0, valid, 1));
  ooos::PermissionTokenId invalid_held[] = {99};
  uint32_t count = 42;
  OOOS_CHECK(!ooos::NormalizePermissionTokens(order, invalid_held, 1,
                                              &count));
  OOOS_CHECK(count == 42);
  return 0;
}

int ResourceSharesAreMonotoneAndConstrainedByBothSubjects() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(Initialize(&order));
  const ooos::ResourceShareEntry shares[] = {
      {kWeak, 1}, {kRead, 4}, {kWrite, 6}, {kAdmin, 10}};
  OOOS_CHECK(ooos::ValidateResourceShareTable(order, shares, 4));
  const ooos::PermissionTokenId user_tokens[] = {kRead};
  const ooos::PermissionTokenId process_tokens[] = {kWrite};
  uint64_t effective = 0;
  OOOS_CHECK(ooos::EffectiveResourceShare(
      order, user_tokens, 1, shares, 4, process_tokens, 1, shares, 4,
      &effective));
  OOOS_CHECK(effective == 4);
  return 0;
}

int RejectNonMonotoneOrIncompleteResourceShares() {
  ooos::PermissionTokenOrder order;
  OOOS_CHECK(Initialize(&order));
  const ooos::ResourceShareEntry non_monotone[] = {
      {kWeak, 1}, {kRead, 11}, {kWrite, 6}, {kAdmin, 10}};
  OOOS_CHECK(!ooos::ValidateResourceShareTable(order, non_monotone, 4));
  const ooos::ResourceShareEntry incomplete[] = {
      {kWeak, 1}, {kRead, 4}, {kWrite, 6}};
  OOOS_CHECK(!ooos::ValidateResourceShareTable(order, incomplete, 3));
  return 0;
}

int DecodeSerializedPolicyObject() {
  const uint8_t version_key[] = "format_version";
  const uint8_t tokens_key[] = "tokens";
  const uint8_t dominance_key[] = "dominance";
  const uint8_t weakest_key[] = "weakest";
  const uint8_t strongest_key[] = "strongest";
  uint8_t matrix[] = {1, 0, 1, 1};
  ooos::Value version{};
  version.type = ooos::ValueType::kInteger;
  version.integer = 1;
  ooos::Value token_values[2]{};
  token_values[0].type = ooos::ValueType::kInteger;
  token_values[0].integer = kWeak;
  token_values[1].type = ooos::ValueType::kInteger;
  token_values[1].integer = kAdmin;
  ooos::Value tokens{};
  tokens.type = ooos::ValueType::kList;
  tokens.elements = token_values;
  tokens.element_count = 2;
  ooos::Value dominance{};
  dominance.type = ooos::ValueType::kBytes;
  dominance.bytes = matrix;
  dominance.length = sizeof(matrix);
  ooos::Value weakest{};
  weakest.type = ooos::ValueType::kInteger;
  weakest.integer = kWeak;
  ooos::Value strongest{};
  strongest.type = ooos::ValueType::kInteger;
  strongest.integer = kAdmin;
  const ooos::ValueMapEntry fields[] = {
      {sizeof(version_key) - 1, version_key, &version},
      {sizeof(tokens_key) - 1, tokens_key, &tokens},
      {sizeof(dominance_key) - 1, dominance_key, &dominance},
      {sizeof(weakest_key) - 1, weakest_key, &weakest},
      {sizeof(strongest_key) - 1, strongest_key, &strongest},
  };
  ooos::Value root{};
  root.type = ooos::ValueType::kMap;
  root.entries = fields;
  root.entry_count = sizeof(fields) / sizeof(fields[0]);

  PolicyTestMemory memory{};
  const ooos::ValueAllocator allocator{&memory, AllocatePolicyMemory,
                                       ReleasePolicyMemory};
  ooos::SerializedValue encoded{};
  OOOS_CHECK(ooos::SerializeValue(root, allocator, &encoded) ==
             ooos::SerializationStatus::kOk);
  ooos::ValueDocument document{};
  OOOS_CHECK(ooos::DeserializeValue(encoded.data, encoded.length, allocator,
                                    &document) ==
             ooos::SerializationStatus::kOk);
  ooos::PermissionPolicy policy{};
  OOOS_CHECK(ooos::DecodePermissionPolicy(document.root, &policy));
  OOOS_CHECK(policy.superuser_token == kAdmin);
  OOOS_CHECK(policy.order.IsAtLeastAsStrong(kAdmin, kWeak));
  OOOS_CHECK(!policy.order.IsAtLeastAsStrong(kWeak, kAdmin));
  ooos::ReleaseValueDocument(allocator, &document);
  ooos::ReleaseSerializedValue(allocator, &encoded);
  OOOS_CHECK(memory.allocations == memory.releases);

  version.integer = 2;
  OOOS_CHECK(!ooos::DecodePermissionPolicy(root, &policy));
  version.integer = 1;
  dominance.length = sizeof(matrix) - 1;
  OOOS_CHECK(!ooos::DecodePermissionPolicy(root, &policy));
  dominance.length = sizeof(matrix);
  matrix[0] = 2;
  OOOS_CHECK(!ooos::DecodePermissionPolicy(root, &policy));
  matrix[0] = 1;
  root.entry_count = 6;
  OOOS_CHECK(!ooos::DecodePermissionPolicy(root, &policy));
  OOOS_CHECK(policy.superuser_token == kAdmin);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"permissions.valid_order_and_permission", ValidOrderAndPermission},
      {"permissions.normalize_held_tokens", NormalizeHeldTokens},
      {"permissions.preserve_incomparable_tokens", PreserveIncomparableTokens},
      {"permissions.require_user_and_process",
       RequireBothUserAndProcessPermission},
      {"permissions.reject_invalid_order", RejectInvalidOrder},
      {"permissions.reject_malformed_matrix_and_oversized_order",
       RejectMalformedMatrixAndOversizedOrder},
      {"permissions.reject_non_transitive_order", RejectNonTransitiveOrder},
      {"permissions.reject_unknown_and_empty_sets", RejectUnknownAndEmptySets},
      {"permissions.resource_shares_are_monotone_and_constrained_by_both_subjects",
       ResourceSharesAreMonotoneAndConstrainedByBothSubjects},
      {"permissions.reject_non_monotone_or_incomplete_resource_shares",
       RejectNonMonotoneOrIncompleteResourceShares},
      {"permissions.decode_serialized_policy_object",
       DecodeSerializedPolicyObject},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
