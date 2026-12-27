#include <cstddef>
#include <cstdint>

#include "ooos/user_startup.h"
#include "test_harness.h"

namespace {

constexpr uint32_t kStartupBytes = 4096;
constexpr uint32_t kExtension = 20;
constexpr uint32_t kArgvOffset = 48;
constexpr uint32_t kEnvironmentOffset = 72;
constexpr uint32_t kStringsOffset = 88;

void Write32(uint8_t* bytes, uint32_t value) {
  for (uint32_t index = 0; index < 4; ++index)
    bytes[index] = static_cast<uint8_t>(value >> (index * 8));
}

void Write64(uint8_t* bytes, uint64_t value) {
  for (uint32_t index = 0; index < 8; ++index)
    bytes[index] = static_cast<uint8_t>(value >> (index * 8));
}

void BuildVersion4(uint8_t* startup) {
  Write32(startup, 4);
  Write32(startup + 4, 0);
  Write32(startup + 8, 0);
  Write32(startup + kExtension, 2);
  Write32(startup + kExtension + 4, 1);
  Write32(startup + kExtension + 8, kArgvOffset);
  Write32(startup + kExtension + 12, kEnvironmentOffset);
  Write32(startup + kExtension + 16, kStringsOffset);
  Write32(startup + kExtension + 20, 12);
  const uint64_t base = reinterpret_cast<uint64_t>(startup);
  Write64(startup + kArgvOffset, base + kStringsOffset);
  Write64(startup + kArgvOffset + 8, base + kStringsOffset + 4);
  Write64(startup + kArgvOffset + 16, 0);
  Write64(startup + kEnvironmentOffset, base + kStringsOffset + 6);
  Write64(startup + kEnvironmentOffset + 8, 0);
  const uint8_t strings[] = {'a', 'p', 'p', 0, 'x', 0, 'M', '=', '1', 0};
  for (uint32_t index = 0; index < sizeof(strings); ++index)
    startup[kStringsOffset + index] = strings[index];
  Write32(startup + kExtension + 20, sizeof(strings));
}

int EmptyLegacyStartup() {
  uint8_t startup[kStartupBytes]{};
  ooos::userspace::UserStartupInfo decoded{};
  Write32(startup, 2);
  OOOS_CHECK(ooos::userspace::DecodeUserStartupInfo(startup, &decoded));
  OOOS_CHECK(decoded.argc == 0 && decoded.argv != nullptr &&
             decoded.argv[0] == nullptr && decoded.environment != nullptr &&
             decoded.environment[0] == nullptr);
  Write32(startup, 3);
  OOOS_CHECK(ooos::userspace::DecodeUserStartupInfo(startup, &decoded));
  return 0;
}

int DecodeApplicationVectors() {
  alignas(8) uint8_t startup[kStartupBytes]{};
  BuildVersion4(startup);
  ooos::userspace::UserStartupInfo decoded{};
  OOOS_CHECK(ooos::userspace::DecodeUserStartupInfo(startup, &decoded));
  OOOS_CHECK(decoded.argc == 2);
  OOOS_CHECK(decoded.argv[0][0] == 'a' && decoded.argv[0][3] == 0);
  OOOS_CHECK(decoded.argv[1][0] == 'x' && decoded.argv[1][1] == 0);
  OOOS_CHECK(decoded.argv[2] == nullptr);
  OOOS_CHECK(decoded.environment[0][0] == 'M');
  OOOS_CHECK(decoded.environment[0][2] == '1');
  OOOS_CHECK(decoded.environment[1] == nullptr);
  return 0;
}

int RejectMalformedApplicationBlock() {
  alignas(8) uint8_t startup[kStartupBytes]{};
  ooos::userspace::UserStartupInfo decoded{};
  BuildVersion4(startup);
  Write32(startup + kExtension + 8, 4090);
  OOOS_CHECK(!ooos::userspace::DecodeUserStartupInfo(startup, &decoded));

  BuildVersion4(startup);
  Write64(startup + kArgvOffset, reinterpret_cast<uint64_t>(startup) + 4070);
  OOOS_CHECK(!ooos::userspace::DecodeUserStartupInfo(startup, &decoded));

  BuildVersion4(startup);
  Write32(startup + kExtension, 33);
  OOOS_CHECK(!ooos::userspace::DecodeUserStartupInfo(startup, &decoded));
  OOOS_CHECK(!ooos::userspace::DecodeUserStartupInfo(nullptr, &decoded));
  OOOS_CHECK(!ooos::userspace::DecodeUserStartupInfo(startup, nullptr));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"userspace.startup_legacy_empty_arguments", EmptyLegacyStartup},
      {"userspace.startup_application_vectors", DecodeApplicationVectors},
      {"userspace.startup_reject_malformed", RejectMalformedApplicationBlock},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
