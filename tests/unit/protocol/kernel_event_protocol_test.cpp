#include <cstdint>

#include "ooos/kernel_event_protocol.h"
#include "test_harness.h"

namespace {

int ProcessExitCarriesStatus() {
  uint8_t payload[12]{};
  OOOS_CHECK(ooos::core::EncodeProcessExitedPayload(0x1020304050607080ULL,
                                                    0xA1B2C3D4, payload,
                                                    sizeof(payload)));
  OOOS_CHECK(payload[8] == 0xD4 && payload[9] == 0xC3 &&
             payload[10] == 0xB2 && payload[11] == 0xA1);

  uint8_t wire[ooos::core::kKernelEventMaximumBytes]{};
  uint32_t wire_bytes = 0;
  OOOS_CHECK(ooos::core::EncodeKernelEvent(
      ooos::core::KernelEventKind::kProcessExited, 7, payload, sizeof(payload),
      wire, sizeof(wire), &wire_bytes));
  ooos::core::KernelEventView view{};
  OOOS_CHECK(ooos::core::DecodeKernelEvent(wire, wire_bytes, &view));
  OOOS_CHECK(view.kind == ooos::core::KernelEventKind::kProcessExited);
  ooos::core::ProcessExitedEvent event{};
  OOOS_CHECK(ooos::core::DecodeProcessExitedPayload(view.payload,
                                                     view.payload_bytes,
                                                     &event));
  OOOS_CHECK(event.process_id == 0x1020304050607080ULL);
  OOOS_CHECK(event.exit_status == 0xA1B2C3D4);
  return 0;
}

int RejectMalformedExitPayload() {
  uint8_t payload[12]{};
  ooos::core::ProcessExitedEvent event{};
  OOOS_CHECK(!ooos::core::EncodeProcessExitedPayload(0, 1, payload,
                                                      sizeof(payload)));
  OOOS_CHECK(!ooos::core::EncodeProcessExitedPayload(1, 1, payload, 11));
  OOOS_CHECK(!ooos::core::DecodeProcessExitedPayload(payload, 11, &event));
  payload[0] = 1;
  OOOS_CHECK(ooos::core::DecodeProcessExitedPayload(payload, sizeof(payload),
                                                     &event));
  OOOS_CHECK(event.process_id == 1 && event.exit_status == 0);
  return 0;
}

int DeviceInterruptIsBoundedAndTyped() {
  const ooos::core::DeviceInterruptEvent expected{2, 1, {0, 0, 0}};
  uint8_t payload[8]{};
  OOOS_CHECK(ooos::core::EncodeDeviceInterruptPayload(
      expected, payload, sizeof(payload)));
  uint8_t wire[ooos::core::kKernelEventMaximumBytes]{};
  uint32_t wire_bytes = 0;
  OOOS_CHECK(ooos::core::EncodeKernelEvent(
      ooos::core::KernelEventKind::kDeviceInterrupt, 9, payload,
      sizeof(payload), wire, sizeof(wire), &wire_bytes));
  ooos::core::KernelEventView view{};
  OOOS_CHECK(ooos::core::DecodeKernelEvent(wire, wire_bytes, &view));
  OOOS_CHECK(view.kind == ooos::core::KernelEventKind::kDeviceInterrupt);
  ooos::core::DeviceInterruptEvent decoded{};
  OOOS_CHECK(ooos::core::DecodeDeviceInterruptPayload(
      view.payload, view.payload_bytes, &decoded));
  OOOS_CHECK(decoded.device_identity == 2 && decoded.irq_line == 1);
  payload[7] = 1;
  OOOS_CHECK(!ooos::core::DecodeDeviceInterruptPayload(
      payload, sizeof(payload), &decoded));
  return 0;
}

int ProcessCredentialsRoundTripAndBounds() {
  ooos::core::ProcessCredentialsAvailableEvent expected{};
  expected.process_id = 0x1020304050607080ULL;
  expected.user_id = 0x8877665544332211ULL;
  expected.user_token_count = 2;
  expected.process_token_count = 3;
  expected.user_tokens[0] = 0x12345678;
  expected.user_tokens[1] = 0xABCDEF01;
  expected.process_tokens[0] = 7;
  expected.process_tokens[1] = 9;
  expected.process_tokens[2] = 11;
  uint8_t payload[ooos::core::kKernelEventMaximumPayloadBytes]{};
  uint32_t payload_bytes = 0;
  OOOS_CHECK(ooos::core::EncodeProcessCredentialsPayload(
      expected, payload, sizeof(payload), &payload_bytes));
  OOOS_CHECK(payload_bytes == 20 + 5 * sizeof(uint32_t));
  uint8_t wire[ooos::core::kKernelEventMaximumBytes]{};
  uint32_t wire_bytes = 0;
  OOOS_CHECK(ooos::core::EncodeKernelEvent(
      ooos::core::KernelEventKind::kProcessCredentialsAvailable, 10, payload,
      payload_bytes, wire, sizeof(wire), &wire_bytes));
  ooos::core::KernelEventView view{};
  OOOS_CHECK(ooos::core::DecodeKernelEvent(wire, wire_bytes, &view));
  OOOS_CHECK(view.kind ==
             ooos::core::KernelEventKind::kProcessCredentialsAvailable);
  ooos::core::ProcessCredentialsAvailableEvent decoded{};
  OOOS_CHECK(ooos::core::DecodeProcessCredentialsPayload(
      view.payload, view.payload_bytes, &decoded));
  OOOS_CHECK(decoded.process_id == expected.process_id);
  OOOS_CHECK(decoded.user_id == expected.user_id);
  OOOS_CHECK(decoded.user_token_count == 2 &&
             decoded.user_tokens[1] == 0xABCDEF01);
  OOOS_CHECK(decoded.process_token_count == 3 &&
             decoded.process_tokens[2] == 11);

  expected.user_token_count = ooos::core::kKernelEventMaximumTokenCount;
  expected.process_token_count = ooos::core::kKernelEventMaximumTokenCount;
  for (uint32_t index = 0; index < ooos::core::kKernelEventMaximumTokenCount;
       ++index) {
    expected.user_tokens[index] = index + 1;
    expected.process_tokens[index] = index + 129;
  }
  OOOS_CHECK(ooos::core::EncodeProcessCredentialsPayload(
      expected, payload, sizeof(payload), &payload_bytes));
  OOOS_CHECK(payload_bytes == ooos::core::kKernelEventMaximumPayloadBytes);
  OOOS_CHECK(ooos::core::EncodeKernelEvent(
      ooos::core::KernelEventKind::kProcessCredentialsAvailable, 11, payload,
      payload_bytes, wire, sizeof(wire), &wire_bytes));
  OOOS_CHECK(wire_bytes == ooos::core::kKernelEventMaximumBytes);
  OOOS_CHECK(ooos::core::DecodeKernelEvent(wire, wire_bytes, &view));
  OOOS_CHECK(ooos::core::DecodeProcessCredentialsPayload(
      view.payload, view.payload_bytes, &decoded));
  OOOS_CHECK(decoded.user_tokens[127] == 128 &&
             decoded.process_tokens[127] == 256);

  expected.user_token_count =
      ooos::core::kKernelEventMaximumTokenCount + 1;
  OOOS_CHECK(!ooos::core::EncodeProcessCredentialsPayload(
      expected, payload, sizeof(payload), &payload_bytes));
  expected.user_token_count = 1;
  expected.user_tokens[0] = 0;
  OOOS_CHECK(!ooos::core::EncodeProcessCredentialsPayload(
      expected, payload, sizeof(payload), &payload_bytes));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"kernel_event.process_exit_status", ProcessExitCarriesStatus},
      {"kernel_event.reject_malformed_exit", RejectMalformedExitPayload},
      {"kernel_event.device_interrupt", DeviceInterruptIsBoundedAndTyped},
      {"kernel_event.process_credentials", ProcessCredentialsRoundTripAndBounds},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
