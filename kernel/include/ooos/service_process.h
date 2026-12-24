#ifndef OOOS_KERNEL_SERVICE_PROCESS_H_
#define OOOS_KERNEL_SERVICE_PROCESS_H_

#include <stdint.h>

#include "ooos/service.h"

namespace ooos {

// Service process lifecycle and restart policy. See
// docs/protocols/service_lifecycle.md.
using ServiceProcessId = uint32_t;
constexpr uint64_t kInitialRestartDelayMs = 1000;
constexpr uint64_t kMaximumRestartDelayMs = 15000;

enum class ServiceProcessState { kStopped, kRunning, kFailed, kDisabled };

enum class ServiceProcessStatus {
  kOk,
  kInvalidService,
  kAlreadyRegistered,
  kTableFull,
  kInvalidState,
  kStartupFailed,
  kStepFailed,
};

// Monotonic millisecond clock for restart delays. Host tests supply their own
// clock; the kernel connects it to the timer.
struct ServiceClock {
  void* context;
  uint64_t (*now_ms)(void* context);
};

// A service loop step called from the kernel service thread or a host test.
// start and stop are optional. step handles one request or event and returns
// false on failure.
struct ServiceCallbacks {
  void* context = nullptr;
  bool (*start)(void* context) = nullptr;
  bool (*step)(void* context) = nullptr;
  void (*stop)(void* context) = nullptr;
  // Called on every failure, before any restart is scheduled. A service
  // without ensure_alive calls on_disabled after this callback.
  void (*on_failure)(void* context) = nullptr;
  // Called once when a service without ensure_alive is disabled.
  void (*on_disabled)(void* context) = nullptr;
};

struct ServiceProcessInfo {
  ServiceProcessId id;
  char name[kMaximumServiceName + 1];
  bool ensure_alive;
  ServiceProcessState state;
  uint32_t restart_count;
  uint64_t next_restart_at_ms;
  uint64_t next_delay_ms;
};

class ServiceProcessManager {
 public:
  static constexpr uint32_t kMaximumServices = 8;

  void Initialize(const ServiceClock& clock);
  ServiceProcessStatus Register(const char* name, bool ensure_alive,
                                const ServiceCallbacks& callbacks,
                                ServiceProcessId* service);
  // Starts a stopped or disabled service. A failed start follows the failure
  // policy: ensure_alive schedules a restart, other services are disabled.
  ServiceProcessStatus Start(ServiceProcessId service);
  // Runs one service loop iteration. A false step result follows the failure
  // policy.
  ServiceProcessStatus Step(ServiceProcessId service);
  // Controlled shutdown. Stops the service and cancels any pending restart.
  ServiceProcessStatus Stop(ServiceProcessId service);
  // Removes a service entry. A running service gets its stop callback first.
  // Used to roll back a partial bootstrap startup.
  ServiceProcessStatus Remove(ServiceProcessId service);
  // Reports an exit or failure while the service is running.
  ServiceProcessStatus ReportFailure(ServiceProcessId service);
  // Restarts due ensure_alive services. Returns the number of restarts tried.
  uint32_t Poll();
  bool Get(ServiceProcessId service, ServiceProcessInfo* info) const;
  bool LookupName(const char* name, ServiceProcessId* service) const;

 private:
  struct Entry {
    bool occupied;
    char name[kMaximumServiceName + 1];
    bool ensure_alive;
    ServiceCallbacks callbacks;
    ServiceProcessState state;
    uint32_t restart_count;
    uint64_t next_restart_at_ms;
    uint64_t next_delay_ms;
  };

  uint64_t Now() const;
  void Fail(Entry* entry);
  uint32_t Restart(Entry* entry);

  Entry entries_[kMaximumServices];
  ServiceClock clock_{nullptr, nullptr};
};

}  // namespace ooos

#endif  // OOOS_KERNEL_SERVICE_PROCESS_H_
