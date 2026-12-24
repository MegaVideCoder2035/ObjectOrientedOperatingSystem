#include <cstdint>

#include "ooos/service_process.h"
#include "test_harness.h"

namespace {

using ooos::ServiceCallbacks;
using ooos::ServiceClock;
using ooos::ServiceProcessId;
using ooos::ServiceProcessInfo;
using ooos::ServiceProcessManager;
using ooos::ServiceProcessState;
using ooos::ServiceProcessStatus;
using ooos::kInitialRestartDelayMs;
using ooos::kMaximumRestartDelayMs;

struct FakeService {
  bool start_ok = true;
  bool step_ok = true;
  uint32_t starts = 0;
  uint32_t steps = 0;
  uint32_t stops = 0;
  uint32_t disabled = 0;
  uint32_t failures = 0;
};

bool StartService(void* context) {
  FakeService* service = static_cast<FakeService*>(context);
  ++service->starts;
  return service->start_ok;
}

bool StepService(void* context) {
  FakeService* service = static_cast<FakeService*>(context);
  ++service->steps;
  return service->step_ok;
}

void StopService(void* context) {
  FakeService* service = static_cast<FakeService*>(context);
  ++service->stops;
}

void DisableService(void* context) {
  FakeService* service = static_cast<FakeService*>(context);
  ++service->disabled;
}

void FailService(void* context) {
  FakeService* service = static_cast<FakeService*>(context);
  ++service->failures;
}

ServiceCallbacks CallbacksFor(FakeService* service) {
  ServiceCallbacks callbacks{};
  callbacks.context = service;
  callbacks.start = StartService;
  callbacks.step = StepService;
  callbacks.stop = StopService;
  callbacks.on_failure = FailService;
  callbacks.on_disabled = DisableService;
  return callbacks;
}

struct FakeClock {
  uint64_t now_ms;
};

uint64_t ReadClock(void* context) {
  return static_cast<FakeClock*>(context)->now_ms;
}

void Initialize(ServiceProcessManager* manager, FakeClock* clock) {
  manager->Initialize(ServiceClock{clock, ReadClock});
}

int RegisterValidation() {
  FakeClock clock{0};
  ServiceProcessManager manager;
  Initialize(&manager, &clock);
  FakeService service;
  const ServiceCallbacks callbacks = CallbacksFor(&service);
  ServiceProcessId id = 0;
  OOOS_CHECK(manager.Register(nullptr, true, callbacks, &id) ==
             ServiceProcessStatus::kInvalidService);
  OOOS_CHECK(manager.Register("", true, callbacks, &id) ==
             ServiceProcessStatus::kInvalidService);
  OOOS_CHECK(manager.Register("folder", true, callbacks, nullptr) ==
             ServiceProcessStatus::kInvalidService);
  ServiceCallbacks no_step = callbacks;
  no_step.step = nullptr;
  OOOS_CHECK(manager.Register("folder", true, no_step, &id) ==
             ServiceProcessStatus::kInvalidService);

  OOOS_CHECK(manager.Register("folder", true, callbacks, &id) ==
             ServiceProcessStatus::kOk);
  OOOS_CHECK(id == 1);
  ServiceProcessId duplicate = 0;
  OOOS_CHECK(manager.Register("folder", false, callbacks, &duplicate) ==
             ServiceProcessStatus::kAlreadyRegistered);
  ServiceProcessId looked_up = 0;
  OOOS_CHECK(manager.LookupName("folder", &looked_up) && looked_up == id);
  OOOS_CHECK(!manager.LookupName("missing", &looked_up));
  OOOS_CHECK(!manager.LookupName("folder", nullptr));

  ServiceProcessInfo info{};
  OOOS_CHECK(manager.Get(id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kStopped);
  OOOS_CHECK(info.ensure_alive);
  OOOS_CHECK(info.next_delay_ms == kInitialRestartDelayMs);
  OOOS_CHECK(!manager.Get(0, &info));
  OOOS_CHECK(!manager.Get(id, nullptr));

  for (uint32_t index = 1; index < ServiceProcessManager::kMaximumServices;
       ++index) {
    char name[] = "service0";
    name[7] = static_cast<char>('0' + index);
    OOOS_CHECK(manager.Register(name, false, callbacks, &looked_up) ==
               ServiceProcessStatus::kOk);
  }
  OOOS_CHECK(manager.Register("extra", false, callbacks, &looked_up) ==
             ServiceProcessStatus::kTableFull);
  return 0;
}

int StartStepStop() {
  FakeClock clock{0};
  ServiceProcessManager manager;
  Initialize(&manager, &clock);
  FakeService service;
  ServiceProcessId id = 0;
  OOOS_CHECK(manager.Register("folder", true, CallbacksFor(&service), &id) ==
             ServiceProcessStatus::kOk);

  // An unstarted service cannot step.
  OOOS_CHECK(manager.Step(id) == ServiceProcessStatus::kInvalidState);
  OOOS_CHECK(manager.Start(id) == ServiceProcessStatus::kOk);
  OOOS_CHECK(service.starts == 1);
  ServiceProcessInfo info{};
  OOOS_CHECK(manager.Get(id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kRunning);
  OOOS_CHECK(manager.Start(id) == ServiceProcessStatus::kInvalidState);
  OOOS_CHECK(manager.Step(id) == ServiceProcessStatus::kOk);
  OOOS_CHECK(service.steps == 1);

  // Controlled stop calls the stop callback and does not restart.
  OOOS_CHECK(manager.Stop(id) == ServiceProcessStatus::kOk);
  OOOS_CHECK(service.stops == 1);
  OOOS_CHECK(manager.Get(id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kStopped);
  clock.now_ms += 100000;
  OOOS_CHECK(manager.Poll() == 0);
  OOOS_CHECK(service.starts == 1);
  OOOS_CHECK(manager.Stop(id) == ServiceProcessStatus::kInvalidState);
  return 0;
}

int RemoveService() {
  FakeClock clock{0};
  ServiceProcessManager manager;
  Initialize(&manager, &clock);
  FakeService service;
  ServiceProcessId id = 0;
  OOOS_CHECK(manager.Register("folder", true, CallbacksFor(&service), &id) ==
             ServiceProcessStatus::kOk);
  OOOS_CHECK(manager.Start(id) == ServiceProcessStatus::kOk);
  // Removing a running service calls its stop callback and frees the entry.
  OOOS_CHECK(manager.Remove(id) == ServiceProcessStatus::kOk);
  OOOS_CHECK(service.stops == 1);
  ServiceProcessInfo info{};
  OOOS_CHECK(!manager.Get(id, &info));
  ServiceProcessId looked_up = 0;
  OOOS_CHECK(!manager.LookupName("folder", &looked_up));
  OOOS_CHECK(manager.Remove(id) == ServiceProcessStatus::kInvalidService);
  OOOS_CHECK(manager.Remove(0) == ServiceProcessStatus::kInvalidService);
  // The name can be registered again after removal.
  ServiceProcessId again = 0;
  OOOS_CHECK(manager.Register("folder", true, CallbacksFor(&service),
                              &again) == ServiceProcessStatus::kOk);
  OOOS_CHECK(again != 0);
  // Removing a service that was not started does not call stop.
  OOOS_CHECK(manager.Remove(again) == ServiceProcessStatus::kOk);
  OOOS_CHECK(service.stops == 1);
  return 0;
}

int EnsureAliveRestartBackoff() {
  FakeClock clock{0};
  ServiceProcessManager manager;
  Initialize(&manager, &clock);
  FakeService service;
  ServiceProcessId id = 0;
  OOOS_CHECK(manager.Register("folder", true, CallbacksFor(&service), &id) ==
             ServiceProcessStatus::kOk);
  OOOS_CHECK(manager.Start(id) == ServiceProcessStatus::kOk);

  // First failure waits 1000 ms.
  service.step_ok = false;
  OOOS_CHECK(manager.Step(id) == ServiceProcessStatus::kStepFailed);
  OOOS_CHECK(service.failures == 1);
  ServiceProcessInfo info{};
  OOOS_CHECK(manager.Get(id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kFailed);
  OOOS_CHECK(info.next_delay_ms == 2 * kInitialRestartDelayMs);
  OOOS_CHECK(info.next_restart_at_ms == kInitialRestartDelayMs);
  clock.now_ms = kInitialRestartDelayMs - 1;
  OOOS_CHECK(manager.Poll() == 0);
  OOOS_CHECK(service.starts == 1);

  // Restart succeeds and resets the delay.
  service.step_ok = true;
  clock.now_ms = kInitialRestartDelayMs;
  OOOS_CHECK(manager.Poll() == 1);
  OOOS_CHECK(service.starts == 2);
  OOOS_CHECK(manager.Get(id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kRunning);
  OOOS_CHECK(info.next_delay_ms == kInitialRestartDelayMs);

  // Consecutive failed restarts double the delay up to the 15 second cap.
  service.start_ok = false;
  OOOS_CHECK(manager.ReportFailure(id) == ServiceProcessStatus::kOk);
  uint64_t expected_delay = 2 * kInitialRestartDelayMs;
  OOOS_CHECK(manager.Get(id, &info));
  OOOS_CHECK(info.next_restart_at_ms == clock.now_ms + kInitialRestartDelayMs);
  OOOS_CHECK(info.next_delay_ms == expected_delay);
  for (uint32_t attempt = 0; attempt < 5; ++attempt) {
    const uint64_t due = info.next_restart_at_ms;
    clock.now_ms = due;
    OOOS_CHECK(manager.Poll() == 0);
    OOOS_CHECK(manager.Get(id, &info));
    OOOS_CHECK(info.state == ServiceProcessState::kFailed);
    OOOS_CHECK(info.next_restart_at_ms == due + expected_delay);
    const uint64_t doubled = expected_delay * 2;
    expected_delay = doubled > kMaximumRestartDelayMs ? kMaximumRestartDelayMs
                                                      : doubled;
    OOOS_CHECK(info.next_delay_ms == expected_delay);
  }
  OOOS_CHECK(expected_delay == kMaximumRestartDelayMs);
  OOOS_CHECK(info.restart_count == 6);

  // A later successful restart returns the service to running.
  service.start_ok = true;
  clock.now_ms = info.next_restart_at_ms;
  OOOS_CHECK(manager.Poll() == 1);
  OOOS_CHECK(manager.Get(id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kRunning);
  OOOS_CHECK(info.next_delay_ms == kInitialRestartDelayMs);
  return 0;
}

int FailedStartAndDisabledServices() {
  FakeClock clock{0};
  ServiceProcessManager manager;
  Initialize(&manager, &clock);
  FakeService fragile;
  fragile.start_ok = false;
  ServiceProcessId fragile_id = 0;
  OOOS_CHECK(manager.Register("fragile", true, CallbacksFor(&fragile),
                              &fragile_id) == ServiceProcessStatus::kOk);
  OOOS_CHECK(manager.Start(fragile_id) == ServiceProcessStatus::kStartupFailed);
  OOOS_CHECK(fragile.failures == 1);
  ServiceProcessInfo info{};
  OOOS_CHECK(manager.Get(fragile_id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kFailed);
  OOOS_CHECK(info.next_restart_at_ms == kInitialRestartDelayMs);

  // A failed restart keeps the service failed and grows the delay.
  clock.now_ms = kInitialRestartDelayMs;
  OOOS_CHECK(manager.Poll() == 0);
  OOOS_CHECK(fragile.failures == 2);
  OOOS_CHECK(manager.Get(fragile_id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kFailed);
  OOOS_CHECK(info.restart_count == 1);
  OOOS_CHECK(info.next_restart_at_ms ==
             kInitialRestartDelayMs + 2 * kInitialRestartDelayMs);
  OOOS_CHECK(info.next_delay_ms == 4 * kInitialRestartDelayMs);
  OOOS_CHECK(manager.ReportFailure(fragile_id) ==
             ServiceProcessStatus::kInvalidState);

  // A service without ensure_alive is disabled on failure, not restarted.
  FakeService optional;
  ServiceProcessId optional_id = 0;
  OOOS_CHECK(manager.Register("optional", false, CallbacksFor(&optional),
                              &optional_id) == ServiceProcessStatus::kOk);
  OOOS_CHECK(manager.Start(optional_id) == ServiceProcessStatus::kOk);
  optional.step_ok = false;
  OOOS_CHECK(manager.Step(optional_id) == ServiceProcessStatus::kStepFailed);
  OOOS_CHECK(manager.Get(optional_id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kDisabled);
  OOOS_CHECK(optional.disabled == 1);
  OOOS_CHECK(optional.failures == 1);
  clock.now_ms = 1000000;
  OOOS_CHECK(manager.Poll() == 0);
  OOOS_CHECK(optional.starts == 1);
  OOOS_CHECK(manager.Step(optional_id) == ServiceProcessStatus::kInvalidState);

  // A disabled service can be started again by boot code.
  optional.step_ok = true;
  OOOS_CHECK(manager.Start(optional_id) == ServiceProcessStatus::kOk);
  OOOS_CHECK(optional.starts == 2);
  OOOS_CHECK(manager.Get(optional_id, &info));
  OOOS_CHECK(info.state == ServiceProcessState::kRunning);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"service_process.register_validation", RegisterValidation},
      {"service_process.start_step_stop", StartStepStop},
      {"service_process.remove", RemoveService},
      {"service_process.ensure_alive_restart_backoff",
       EnsureAliveRestartBackoff},
      {"service_process.failed_start_and_disabled_services",
       FailedStartAndDisabledServices},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
