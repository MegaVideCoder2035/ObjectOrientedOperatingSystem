#include <cstdint>

#include "ooos/process_create_protocol.h"
#include "test_harness.h"

namespace {

int RoundTripsAndRejectsMalformedRequests() {
  const ooos::module::ProcessCreateRequest expected{
      4096, 0x12345000, 2, 1, 0x23456000, 0x34567000};
  uint8_t bytes[ooos::module::kProcessCreateRequestBytes]{};
  OOOS_CHECK(ooos::module::EncodeProcessCreateRequest(expected, bytes));
  ooos::module::ProcessCreateRequest decoded{};
  OOOS_CHECK(ooos::module::DecodeProcessCreateRequest(bytes, &decoded));
  OOOS_CHECK(decoded.image_bytes == expected.image_bytes);
  OOOS_CHECK(decoded.image_address == expected.image_address);
  OOOS_CHECK(decoded.argument_count == expected.argument_count);
  OOOS_CHECK(decoded.environment_count == expected.environment_count);
  OOOS_CHECK(decoded.arguments_address == expected.arguments_address);
  OOOS_CHECK(decoded.environment_address == expected.environment_address);

  bytes[2] = 1;
  OOOS_CHECK(!ooos::module::DecodeProcessCreateRequest(bytes, &decoded));
  auto invalid = expected;
  invalid.argument_count = ooos::module::kProcessCreateMaximumArguments + 1;
  OOOS_CHECK(!ooos::module::EncodeProcessCreateRequest(invalid, bytes));
  invalid = expected;
  invalid.image_bytes = ooos::module::kProcessCreateMaximumImageBytes + 1;
  OOOS_CHECK(!ooos::module::EncodeProcessCreateRequest(invalid, bytes));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"process_create_protocol.round_trip_and_validation",
       RoundTripsAndRejectsMalformedRequests},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
