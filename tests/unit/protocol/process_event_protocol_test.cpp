#include <stdint.h>

#include "ooos/process_event_protocol.h"
#include "test_harness.h"

namespace {

int RoundTrip() {
  uint8_t wire[ooos::module::kProcessExitEventBytes]{};
  OOOS_CHECK(ooos::module::EncodeProcessExitEvent(0x12345678, wire,
                                                  sizeof(wire)));
  OOOS_CHECK(wire[0] == 1 && wire[1] == 1 && wire[2] == 0 && wire[3] == 0);
  OOOS_CHECK(wire[4] == 0x78 && wire[5] == 0x56 && wire[6] == 0x34 &&
             wire[7] == 0x12);
  ooos::module::ProcessExitEvent event{};
  OOOS_CHECK(ooos::module::DecodeProcessExitEvent(wire, sizeof(wire), &event));
  OOOS_CHECK(event.process_id == 0x12345678);
  return 0;
}

int RejectInvalidEvents() {
  uint8_t wire[ooos::module::kProcessExitEventBytes]{};
  ooos::module::ProcessExitEvent event{};
  OOOS_CHECK(!ooos::module::EncodeProcessExitEvent(0, wire, sizeof(wire)));
  OOOS_CHECK(!ooos::module::EncodeProcessExitEvent(
      1, wire, ooos::module::kProcessExitEventBytes - 1));
  OOOS_CHECK(!ooos::module::DecodeProcessExitEvent(nullptr, sizeof(wire),
                                                   &event));
  OOOS_CHECK(!ooos::module::DecodeProcessExitEvent(wire, sizeof(wire), nullptr));
  OOOS_CHECK(!ooos::module::DecodeProcessExitEvent(wire, sizeof(wire) - 1,
                                                   &event));
  wire[0] = 1;
  wire[1] = 1;
  OOOS_CHECK(!ooos::module::DecodeProcessExitEvent(wire, sizeof(wire), &event));
  wire[2] = 1;
  OOOS_CHECK(!ooos::module::DecodeProcessExitEvent(wire, sizeof(wire), &event));
  wire[2] = 0;
  wire[4] = 1;
  OOOS_CHECK(ooos::module::DecodeProcessExitEvent(wire, sizeof(wire), &event));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"process_event.round_trip", RoundTrip},
      {"process_event.validation", RejectInvalidEvents},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
