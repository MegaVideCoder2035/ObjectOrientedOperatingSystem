#include "ooos/request_fingerprint.h"

#include "test_harness.h"

int main() {
  using ooos::EmptyRequestFingerprint;
  using ooos::ExtendRequestFingerprint;

  const uint8_t first[] = {1, 2, 3};
  const uint8_t second[] = {1, 3, 2};
  const auto base = EmptyRequestFingerprint();
  const auto ordered = ExtendRequestFingerprint(base, first, sizeof(first));
  const auto reordered = ExtendRequestFingerprint(base, second, sizeof(second));
  OOOS_CHECK(ordered.first != base.first || ordered.second != base.second);
  OOOS_CHECK(ordered.first != reordered.first ||
             ordered.second != reordered.second);
  OOOS_CHECK(ExtendRequestFingerprint(base, nullptr, 0).first == base.first);
  OOOS_CHECK(ExtendRequestFingerprint(base, nullptr, 0).second == base.second);

  const auto split = ExtendRequestFingerprint(
      ExtendRequestFingerprint(base, first, 1), first + 1, 2);
  OOOS_CHECK(split.first == ordered.first && split.second == ordered.second);
  return 0;
}
