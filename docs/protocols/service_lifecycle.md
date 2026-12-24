# Service Process Lifecycle (prototype)

Status: design decision. This document defines the service process lifecycle,
the `ensure_alive` restart policy, and the failure rules for kernel boot
services. The code that implements this framework is
`kernel/include/ooos/service_process.h` and `kernel/service_process.cpp`.

## Bootstrap services

The VFS, the root folder service, and the file service are bootstrap services.
They are part of the kernel image because no file can be loaded from a
filesystem before they work. Boot mounts the embedded read-only EROFS image at
`/erofs` through the VFS before other filesystem mounts. The in-memory
dictionary filesystem driver is kept only for host tests.

- They run as separate kernel-level service processes. The kernel does not
  handle their requests through direct C++ calls on the request path.
- Each service process owns one public listening endpoint.
- The kernel boot service manager starts them and tracks their state.
- Their namespace and data are still in kernel memory in this prototype.
  Turning the mock folder and file tables into a real VFS is separate work.

The discovery service is also a temporary kernel-level bootstrap service. It
answers service-name lookup requests using the global registry as defined in
`docs/protocols/service_discovery.md`. The long-term rule is that only the VFS
and EROFS stay kernel-resident; other services move to the loader when it
exists.

## Kernel service processes

Each bootstrap service process runs ring 0 with its own address space. Its
code is compiled into the kernel image, and its stack is a physical page that
the shared kernel identity mapping makes visible in every address space. The
service loop calls `ServiceProcessManager::Step` and then yields cooperatively
to the scheduler. Kernel service threads are not preempted by the timer; the
timer still counts ticks and calls `ServiceProcessManager::Poll` to restart due
services. A timer tick that interrupts a ring-0 service thread defers `Poll`
to the thread's next yield or block point, so a restart never mutates VFS,
mount, or registry state during a service step. When a service fails or stops, the manager releases its process and
frees its kernel stack. An exiting service thread switches to the next process
before it destroys its own address space, and the stack page is freed after
the switch. A restart creates a new service process and stack. A process entry
that the `ServiceThreadSink::release` callback does not destroy is destroyed by
the manager. `BootServiceManager` exposes a `ServiceThreadSink` so host tests
can keep driving services without kernel threads.

## States

A service process has one lifecycle state:

| State | Meaning |
|---|---|
| `kStopped` | Registered but not started, or shut down in a controlled way. |
| `kRunning` | Started and able to handle requests. |
| `kFailed` | Failed while started and waiting for a restart. |
| `kDisabled` | Stopped after a failure and not scheduled to restart. |

A kernel boot service has an `ensure_alive` flag.

## Start and controlled stop

- `Start` calls the service start callback. A successful start moves the
  service from `kStopped` to `kRunning`. A failed start is handled as a
  failure of the service.
- `Step` runs one service loop iteration while the service is `kRunning`. A
  step that fails is handled as a service failure. A malformed, oversized, or
  undeliverable client request is not a service failure: the dispatcher uses a
  fitting receive, discards the bad request, and keeps the service running.
  Only a broken listening endpoint fails the step.
- `Stop` is the controlled shutdown path. It calls the service stop callback,
  closes the owned endpoint, unregisters the service, and moves the service to
  `kStopped`. A stopped service is not restarted, even when it has
  `ensure_alive`.

## Failure and restart policy

The boot service manager behaves like a service manager such as systemd or
OpenRC.

- A service with `ensure_alive` that fails or exits is moved to `kFailed` and
  scheduled for restart.
- The restart delay grows exponentially: 1 second, 2 seconds, 4 seconds, and so
  on. The delay is capped at 15 seconds (`kMaximumRestartDelayMs = 15000`).
- The first restart uses `kInitialRestartDelayMs = 1000`. Each later failure
  doubles the delay up to the cap. A running service resets its delay only
  after a full successful start step. In this prototype a successful start is
  enough to reset the delay.
- A failed restart keeps the service in `kFailed` and schedules the next
  restart with the next delay.
- A service without `ensure_alive` that fails or exits is moved to
  `kDisabled` and is not restarted. It stays disabled until boot code starts
  it again.
- The manager's clock is supplied through a callback so host tests control
  time. The kernel uses the timer tick or another monotonic millisecond source.

## Failure side effects

When a service fails, exits, or is disabled:

1. Close the service's owned endpoint. Blocked senders wake with
   `kEndpointClosed`.
2. Wake any process waiting on the service with an error result.
3. Unregister the service name from the global registry, or mark it unavailable
   while a restart is pending.
4. Mark mounts that refer to the service as unavailable. They are restored when
   the service restarts and re-registers.
5. Emit one bounded COM1 line with the service name and the reason.

Other services and processes continue.

In the prototype, `BootServiceManager` implements these steps through the
`on_failure`, `stop`, and `start` service callbacks. On failure or stop it
closes the owned endpoint, collects the endpoint wake list, unregisters the
registry name, and marks the mount unavailable. It also emits one bounded
line, for example `service folder failed`. `SetWakeSink` passes the wake list
to the kernel scheduler or to a host test capture. `SetLogSink` passes the
line to the kernel COM1 writer or to a host test capture. On restart, the
`start` callback creates a new public endpoint, registers the name again, and
restores the mount. If the registry gives a different service ID, the mount is
rebound to it. A controlled `Stop` runs the same teardown and does not
schedule a restart.

Exception: a mount returns `kInvalidMount` while its service is unavailable,
and `kNotFound` when no service is mounted there.

The service clock is connected to the PIT timer. `TimerInterrupt` calls
`TimerTick`, and `TimerMilliseconds` converts ticks at 100 Hz to milliseconds.
`InitializeTimer` resets the tick count when the timer starts.

## Logging

COM1 is the current diagnostic channel. A later increment replaces direct COM1
writes with a journal and a dmesg-style ring buffer. The journal records
service failures, exits, restarts, and configuration changes. The panic path
still writes directly to COM1.

The prototype only logs failure and stop lines through the manager sink. Log
lines are truncated to 63 bytes including the null terminator.

## Bootstrap startup rollback

`BootServiceManager::StartProcesses` rolls back partial startup. If process
creation, lifecycle registration, a service start, or mounting the system tree
fails, the manager removes the registered lifecycle entries (stopping any
running service through its stop callback), destroys created service
processes, and resets the registry, VFS, and startup state. The manager keeps
its log, wake, and thread sinks, so boot code or a test can try startup again.
The legacy `Start(owner, endpoints)` path also closes its endpoints and removes
partial registry and mount state when a later startup step fails.

Message wake delivery stores a result in a saved user context only for user
processes. Kernel service processes have no user context, and a wake result for
them is ignored without a panic.

## Open work

- Kernel service threads yield cooperatively. Timer preemption of ring-0
  threads, per-thread blocking waits, and larger kernel stacks can come later.
- Connection object lifetime, client disconnect handling, and per-service
  concurrency policy are not defined yet.
- Configuration for services is built into kernel boot code in version 1.
