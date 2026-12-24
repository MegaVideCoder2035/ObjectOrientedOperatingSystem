#ifndef OOOS_KERNEL_SERVICE_MANAGER_H_
#define OOOS_KERNEL_SERVICE_MANAGER_H_

#include "ooos/discovery_service.h"
#include "ooos/file_service.h"
#include "ooos/folder_service.h"
#include "ooos/message.h"
#include "ooos/process.h"
#include "ooos/service.h"
#include "ooos/service_process.h"
#include "ooos/vfs.h"

namespace ooos {

// Kernel-supplied sinks for bootstrap service failure side effects. Host
// tests leave them unset. The kernel connects a COM1 logger and a scheduler
// wake handler.
struct ServiceLogSink {
  void* context = nullptr;
  void (*write_line)(void* context, const char* line) = nullptr;
};

struct ServiceWakeSink {
  void* context = nullptr;
  void (*apply)(void* context, const WakeList& wakes) = nullptr;
};

// Kernel-supplied ring-0 service thread control. Host tests leave it unset
// and drive the services through ServiceProcessManager directly.
struct ServiceThreadSink {
  void* context = nullptr;
  // Launches the process the first time, or respawns it after it blocked.
  bool (*ensure_running)(void* context, ProcessId process,
                         void (*entry)(void*), void* argument) = nullptr;
  void (*yield)(void* context) = nullptr;
  void (*block)(void* context) = nullptr;
  // Stops and releases a service process, including its kernel stack. The
  // manager destroys the process entry when the sink does not do it.
  void (*release)(void* context, ProcessId process) = nullptr;
};

class BootServiceManager {
 public:
  void Initialize();
  // Sets the embedded boot EROFS image bytes. The bytes must stay valid while
  // the manager is running. Boot startup mounts this image at /erofs.
  void SetErofsImage(const uint8_t* image, uint32_t size) {
    erofs_image_ = image;
    erofs_image_size_ = size;
  }
  void SetLogSink(const ServiceLogSink& sink) { log_ = sink; }
  void SetWakeSink(const ServiceWakeSink& sink) { wake_ = sink; }
  void SetThreadSink(const ServiceThreadSink& sink) { thread_ = sink; }
  ServiceStatus Start(ObjectId owner, EndpointId folder_endpoint,
                      EndpointId filesystem_endpoint);
  ServiceStatus Start(ObjectId owner, EndpointTable* endpoints);
  // Drops registrations and mount availability for a process that exited.
  uint32_t ProcessExited(ObjectId owner);

  // Starts the kernel-resident folder, file, and discovery bootstrap services
  // as separate kernel-level service processes. Each
  // service owns a public listening endpoint, is registered in the service
  // registry, and is supervised by `lifecycle` with ensure_alive set.
  ServiceStatus StartProcesses(ProcessTable* processes,
                               EndpointTable* endpoints,
                               ServiceProcessManager* lifecycle,
                               ObjectId* folder_process = nullptr,
                               ObjectId* filesystem_process = nullptr);
  ServiceId FolderServiceId() const { return folder_service_id_; }
  ServiceId FilesystemServiceId() const { return filesystem_service_id_; }
  ServiceProcessId FolderServiceProcess() const {
    return folder_service_process_;
  }
  ServiceProcessId FilesystemServiceProcess() const {
    return filesystem_service_process_;
  }
  ServiceProcessId DiscoveryServiceProcess() const {
    return discovery_service_process_;
  }
  EndpointId FolderEndpoint() const { return folder_endpoint_; }
  EndpointId FilesystemEndpoint() const { return filesystem_endpoint_; }
  EndpointId DiscoveryEndpoint() const { return discovery_endpoint_; }

  ServiceStatus LookupService(const char* name, ServiceId* service) const;
  ServiceStatus LookupMount(const char* path, ServiceId* service) const;
  ServiceStatus ResolvePath(FolderId start, const char* path, FolderId* folder,
                            ServiceId* service = nullptr) const;
  ServiceStatus ServiceEndpoint(const char* name, EndpointId* endpoint) const;
  const VirtualFileSystem& FileSystem() const { return filesystem_; }

 private:
  static constexpr EndpointId kNoEndpoint = static_cast<EndpointId>(-1);

  static bool FolderStep(void* context);
  static bool FileStep(void* context);
  static bool DiscoveryStep(void* context);
  static bool FolderStart(void* context);
  static bool FileStart(void* context);
  static bool DiscoveryStart(void* context);
  static void FolderFailed(void* context);
  static void FileFailed(void* context);
  static void DiscoveryFailed(void* context);
  static void FolderStop(void* context);
  static void FileStop(void* context);
  static void DiscoveryStop(void* context);
  static void FolderThreadEntry(void* context);
  static void FileThreadEntry(void* context);
  static void DiscoveryThreadEntry(void* context);
  void RunServiceThread(uint32_t role);

  bool BringUpService(const char* name, ProcessId* process,
                      EndpointId* endpoint, ServiceId* service);
  void TearDownService(const char* name, const char* reason,
                       ProcessId* process, EndpointId* endpoint,
                       ServiceId* service);
  void ResetStartupState();
  void EmitLog(const char* name, const char* reason);
  void ApplyWakes(const WakeList& wakes);
  ServiceStatus MountSystemTree(ServiceId folder_service,
                                ServiceId filesystem_service);

  ServiceRegistry registry_;
  VirtualFileSystem filesystem_;
  FolderService folder_service_;
  FileService file_service_;
  DiscoveryService discovery_service_;
  EndpointId folder_endpoint_ = kNoEndpoint;
  EndpointId filesystem_endpoint_ = kNoEndpoint;
  EndpointId discovery_endpoint_ = kNoEndpoint;
  ServiceId folder_service_id_ = 0;
  ServiceId filesystem_service_id_ = 0;
  ServiceId discovery_service_id_ = 0;
  ProcessTable* processes_ = nullptr;
  EndpointTable* endpoints_ = nullptr;
  ServiceProcessManager* lifecycle_ = nullptr;
  ProcessId folder_process_ = 0;
  ProcessId filesystem_process_ = 0;
  ProcessId discovery_process_ = 0;
  ServiceProcessId folder_service_process_ = 0;
  ServiceProcessId filesystem_service_process_ = 0;
  ServiceProcessId discovery_service_process_ = 0;
  const uint8_t* erofs_image_ = nullptr;
  uint32_t erofs_image_size_ = 0;
  ServiceLogSink log_;
  ServiceWakeSink wake_;
  ServiceThreadSink thread_;
};

}  // namespace ooos

#endif  // OOOS_KERNEL_SERVICE_MANAGER_H_
