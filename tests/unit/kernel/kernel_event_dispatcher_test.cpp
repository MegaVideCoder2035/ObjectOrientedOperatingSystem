#include <cstddef>
#include <cstdlib>

#include "ooos/kernel_event_dispatcher.h"
#include "test_harness.h"

namespace {

void* Allocate(void*, uint64_t size) {
  return std::malloc(static_cast<std::size_t>(size));
}

void Free(void*, void* memory, uint64_t) { std::free(memory); }

int CredentialDeliveryRequiresVerifiedSubscription() {
  ooos::EndpointTable endpoints;
  endpoints.Initialize(ooos::MessageMemory{nullptr, Allocate, Free});
  ooos::WakeList wakes;
  ooos::EndpointId private_endpoint = 0;
  ooos::EndpointId other_endpoint = 0;
  OOOS_CHECK(endpoints.Create(42, false, &private_endpoint) ==
             ooos::MessageStatus::kOk);
  OOOS_CHECK(endpoints.Create(43, true, &other_endpoint) ==
             ooos::MessageStatus::kOk);

  ooos::KernelEventDispatcher dispatcher;
  const uint32_t credential_mask = ooos::core::KernelEventMask(
      ooos::core::KernelEventKind::kProcessCredentialsAvailable);
  OOOS_CHECK(!dispatcher.Subscribe(&endpoints, 43, private_endpoint,
                                   credential_mask));
  OOOS_CHECK(dispatcher.Subscribe(&endpoints, 42, private_endpoint,
                                  credential_mask));

  ooos::core::ProcessCredentialsAvailableEvent event{};
  event.process_id = 9;
  event.user_id = 1;
  event.user_token_count = 1;
  event.user_tokens[0] = 30;
  event.process_token_count = 1;
  event.process_tokens[0] = 20;
  uint8_t payload[ooos::core::kKernelEventMaximumPayloadBytes]{};
  uint32_t payload_bytes = 0;
  OOOS_CHECK(ooos::core::EncodeProcessCredentialsPayload(
      event, payload, sizeof(payload), &payload_bytes));
  OOOS_CHECK(dispatcher.Publish(
      ooos::core::KernelEventKind::kProcessCredentialsAvailable, payload,
      payload_bytes));
  OOOS_CHECK(dispatcher.PendingCount() == 1);
  OOOS_CHECK(dispatcher.Pump(&endpoints, 1, &wakes) == 1);

  uint8_t wire[ooos::core::kKernelEventMaximumBytes]{};
  uint32_t wire_bytes = 0;
  uint64_t sender = 0;
  OOOS_CHECK(endpoints.Receive(private_endpoint, 42, wire, sizeof(wire),
                               &wire_bytes, &sender) ==
             ooos::MessageStatus::kOk);
  OOOS_CHECK(sender == 1);
  ooos::core::KernelEventView view{};
  OOOS_CHECK(ooos::core::DecodeKernelEvent(wire, wire_bytes, &view));
  ooos::core::ProcessCredentialsAvailableEvent decoded{};
  OOOS_CHECK(ooos::core::DecodeProcessCredentialsPayload(
      view.payload, view.payload_bytes, &decoded));
  OOOS_CHECK(decoded.process_id == 9 && decoded.user_tokens[0] == 30 &&
             decoded.process_tokens[0] == 20);

  uint8_t unexpected[ooos::core::kKernelEventMaximumBytes]{};
  uint32_t unexpected_bytes = 0;
  OOOS_CHECK(endpoints.Receive(other_endpoint, 43, unexpected,
                               sizeof(unexpected), &unexpected_bytes) ==
             ooos::MessageStatus::kQueueEmpty);
  endpoints.Shutdown();
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"kernel_event_dispatcher.private_credentials",
       CredentialDeliveryRequiresVerifiedSubscription},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
