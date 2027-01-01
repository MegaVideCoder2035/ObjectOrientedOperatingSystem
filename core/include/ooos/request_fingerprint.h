#ifndef OOOS_CORE_REQUEST_FINGERPRINT_H_
#define OOOS_CORE_REQUEST_FINGERPRINT_H_

#include <stdint.h>

namespace ooos {

// A stable, non-cryptographic 128-bit fingerprint for retry reconciliation.
// It detects accidental reuse of an operation ID for different request data;
// it does not provide authentication or collision resistance against attacks.
struct RequestFingerprint {
  uint64_t first;
  uint64_t second;
};

constexpr uint32_t kRequestFingerprintBytes = sizeof(RequestFingerprint);

constexpr RequestFingerprint EmptyRequestFingerprint() {
  return RequestFingerprint{0xCBF29CE484222325ull,
                            0x84222325CBF29CE4ull};
}

constexpr RequestFingerprint ExtendRequestFingerprint(
    RequestFingerprint fingerprint, const uint8_t* bytes, uint32_t length) {
  if (bytes == nullptr && length != 0) return fingerprint;
  for (uint32_t index = 0; index < length; ++index) {
    fingerprint.first =
        (fingerprint.first ^ bytes[index]) * 0x100000001B3ull;
    fingerprint.second =
        (fingerprint.second ^ (static_cast<uint64_t>(bytes[index]) + 0x9D)) *
        0x9E3779B185EBCA87ull;
  }
  return fingerprint;
}

}  // namespace ooos

#endif  // OOOS_CORE_REQUEST_FINGERPRINT_H_
