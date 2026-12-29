#include "ooos/permissions.h"
#include "test_harness.h"

namespace {

constexpr ooos::PermissionTokenId kWeak = 1;
constexpr ooos::PermissionTokenId kRead = 2;
constexpr ooos::PermissionTokenId kWrite = 3;
constexpr ooos::PermissionTokenId kAdmin = 4;
constexpr ooos::PermissionTokenId kExtra = 5;

const ooos::PermissionTokenId kTokens[] = {kWeak, kRead, kWrite, kAdmin};
const ooos::TokenDominance kOrder[] = {
    {kWeak, kWeak},   {kRead, kRead},   {kWrite, kWrite},
    {kAdmin, kAdmin}, {kRead, kWeak},   {kWrite, kWeak},
    {kAdmin, kWeak},  {kAdmin, kRead},  {kAdmin, kWrite},
};

bool Initialize(ooos::PermissionTokenOrder* order) {
  return order->Initialize(kTokens, sizeof(kTokens) / sizeof(kTokens[0]),
                           kOrder, sizeof(kOrder) / sizeof(kOrder[0]), kWeak,
                           kAdmin);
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

int RejectInvalidOrder() {
  ooos::PermissionTokenOrder order;
  const ooos::TokenDominance cyclic[] = {
      {kWeak, kWeak},   {kRead, kRead}, {kWrite, kWrite},
      {kAdmin, kAdmin}, {kRead, kWeak}, {kWrite, kWeak},
      {kAdmin, kWeak},  {kAdmin, kRead}, {kRead, kAdmin},
      {kAdmin, kWrite},
  };
  OOOS_CHECK(!order.Initialize(kTokens, 4, cyclic,
                               sizeof(cyclic) / sizeof(cyclic[0]), kWeak,
                               kAdmin));
  OOOS_CHECK(!ooos::HasPermission(order, kTokens, 1, kTokens, 1));
  return 0;
}

int RejectNonTransitiveOrder() {
  ooos::PermissionTokenOrder order;
  const ooos::PermissionTokenId tokens[] = {kWeak, kRead, kWrite, kAdmin,
                                            kExtra};
  const ooos::TokenDominance non_transitive[] = {
      {kWeak, kWeak},     {kRead, kRead},    {kWrite, kWrite},
      {kAdmin, kAdmin},   {kExtra, kExtra},  {kRead, kWeak},
      {kWrite, kWeak},    {kAdmin, kWeak},   {kExtra, kWeak},
      {kAdmin, kRead},    {kAdmin, kWrite},  {kAdmin, kExtra},
      {kExtra, kWrite},   {kRead, kExtra},
  };
  OOOS_CHECK(!order.Initialize(tokens, 5, non_transitive,
                               sizeof(non_transitive) /
                                   sizeof(non_transitive[0]),
                               kWeak, kAdmin));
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

}  // namespace

int main() {
  const TestCase tests[] = {
      {"permissions.valid_order_and_permission", ValidOrderAndPermission},
      {"permissions.normalize_held_tokens", NormalizeHeldTokens},
      {"permissions.preserve_incomparable_tokens", PreserveIncomparableTokens},
      {"permissions.reject_invalid_order", RejectInvalidOrder},
      {"permissions.reject_non_transitive_order", RejectNonTransitiveOrder},
      {"permissions.reject_unknown_and_empty_sets", RejectUnknownAndEmptySets},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
