#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "ooos/discovery_protocol.h"
#include "ooos/file_protocol.h"
#include "ooos/folder_protocol.h"
#include "ooos/message.h"
#include "ooos/process_event_protocol.h"
#include "ooos/process.h"
#include "ooos/service_manager.h"
#include "ooos/service_process.h"
#include "support/erofs_image.h"
#include "test_harness.h"

namespace {

std::vector<uint8_t> TestErofsImage() {
  std::vector<uint8_t> big(100);
  for (uint32_t index = 0; index < big.size(); ++index)
    big[index] = static_cast<uint8_t>(index * 3 + 1);
  const std::vector<ooos_test::ErofsTestFile> files = {
      {"etc/boot.conf", ooos_test::Bytes("hello")},
      {"etc/big.bin", big},
  };
  return ooos_test::BuildErofsImage(files);
}

using ooos::BootServiceManager;
using ooos::DecodeDiscoveryReply;
using ooos::DecodeFileReply;
using ooos::DecodeFolderReply;
using ooos::DiscoveryProtocolStatus;
using ooos::DiscoveryReplyMessage;
using ooos::DiscoveryRequest;
using ooos::DiscoveryRequestMessage;
using ooos::EncodeDiscoveryRequest;
using ooos::EncodeFileRequest;
using ooos::EncodeFolderRequest;
using ooos::EndpointId;
using ooos::EndpointTable;
using ooos::FileProtocolStatus;
using ooos::FileReplyMessage;
using ooos::FileRequest;
using ooos::FileRequestMessage;
using ooos::FileId;
using ooos::FileStatus;
using ooos::FolderId;
using ooos::FolderProtocolStatus;
using ooos::FolderReplyMessage;
using ooos::FolderRequest;
using ooos::FolderRequestMessage;
using ooos::kDiscoveryProtocolVersion;
using ooos::kFileProtocolVersion;
using ooos::kFolderProtocolVersion;
using ooos::kInitialRestartDelayMs;
using ooos::kMaximumFileMessageSize;
using ooos::kMaximumFolderMessageSize;
using ooos::kMaximumDiscoveryMessageSize;
using ooos::kMaximumMessageSize;
using ooos::MessageMemory;
using ooos::MessageStatus;
using ooos::ObjectId;
using ooos::Privilege;
using ooos::ProcessId;
using ooos::module::ProcessExitEvent;
using ooos::ProcessInfo;
using ooos::ProcessTable;
using ooos::ProcessStatus;
using ooos::ServiceClock;
using ooos::ServiceProcessId;
using ooos::ServiceProcessInfo;
using ooos::ServiceProcessManager;
using ooos::ServiceProcessState;
using ooos::ServiceProcessStatus;
using ooos::ServiceId;
using ooos::ServiceStatus;
using ooos::ServiceThreadSink;

struct TestAllocator {
  uint32_t allocations;
  uint32_t frees;
};

void* TestAllocate(void* context, uint64_t size) {
  TestAllocator* allocator = static_cast<TestAllocator*>(context);
  void* memory = std::malloc(static_cast<size_t>(size));
  if (memory == nullptr) return nullptr;
  ++allocator->allocations;
  return memory;
}

void TestFree(void* context, void* memory, uint64_t size) {
  (void)size;
  TestAllocator* allocator = static_cast<TestAllocator*>(context);
  ++allocator->frees;
  std::free(memory);
}

struct FakeClock {
  uint64_t now_ms;
};

struct ThreadCapture {
  uint32_t launches;
  uint32_t releases;
  ProcessId last_process;
  ProcessId last_release;
  void (*last_entry)(void*);
  uint32_t fail_on_launch;
};

bool EnsureThread(void* context, ProcessId process, void (*entry)(void*),
                  void* argument) {
  (void)argument;
  ThreadCapture* capture = static_cast<ThreadCapture*>(context);
  ++capture->launches;
  capture->last_process = process;
  capture->last_entry = entry;
  if (capture->fail_on_launch != 0 &&
      capture->launches == capture->fail_on_launch) {
    return false;
  }
  return true;
}

void ReleaseThread(void* context, ProcessId process) {
  ThreadCapture* capture = static_cast<ThreadCapture*>(context);
  ++capture->releases;
  capture->last_release = process;
}

uint64_t ReadClock(void* context) {
  return static_cast<FakeClock*>(context)->now_ms;
}

struct WakeCapture {
  uint32_t count;
  ObjectId process;
  MessageStatus status;
};

void CaptureWake(void* context, const ooos::WakeList& wakes) {
  WakeCapture* capture = static_cast<WakeCapture*>(context);
  for (uint32_t index = 0; index < wakes.Count(); ++index) {
    if (capture->count == 0) {
      capture->process = wakes.At(index).process;
      capture->status = wakes.At(index).status;
    }
    ++capture->count;
  }
}

struct LogCapture {
  uint32_t count;
  char line[64];
};

void CaptureLog(void* context, const char* line) {
  LogCapture* capture = static_cast<LogCapture*>(context);
  ++capture->count;
  std::strncpy(capture->line, line, sizeof(capture->line) - 1);
  capture->line[sizeof(capture->line) - 1] = '\0';
}

int StartAndRouteRequests() {
  TestAllocator allocator{0, 0};
  FakeClock clock{0};
  ProcessTable processes;
  processes.Initialize();
  EndpointTable endpoints;
  endpoints.Initialize(MessageMemory{&allocator, TestAllocate, TestFree});
  ServiceProcessManager lifecycle;
  lifecycle.Initialize(ServiceClock{&clock, ReadClock});
  BootServiceManager manager;
  manager.Initialize();
  const std::vector<uint8_t> image = TestErofsImage();
  manager.SetErofsImage(image.data(), static_cast<uint32_t>(image.size()));
  ThreadCapture threads{};
  manager.SetThreadSink(ServiceThreadSink{&threads, EnsureThread, nullptr,
                                         nullptr, ReleaseThread});

  ProcessId folder_process = 0;
  ProcessId filesystem_process = 0;
  OOOS_CHECK(manager.StartProcesses(&processes, &endpoints, &lifecycle,
                                    &folder_process,
                                    &filesystem_process) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder_process != 0 && filesystem_process != 0);
  OOOS_CHECK(folder_process != filesystem_process);
  ProcessInfo folder_info{};
  ProcessInfo filesystem_info{};
  OOOS_CHECK(processes.Get(folder_process, &folder_info));
  OOOS_CHECK(processes.Get(filesystem_process, &filesystem_info));
  OOOS_CHECK(folder_info.privilege == Privilege::kKernel);
  OOOS_CHECK(filesystem_info.privilege == Privilege::kKernel);
  OOOS_CHECK(processes.IsParent(processes.RootProcess(), folder_process));
  OOOS_CHECK(processes.IsParent(processes.RootProcess(), filesystem_process));
  OOOS_CHECK(threads.launches == 3);
  OOOS_CHECK(threads.last_process != folder_process &&
             threads.last_process != filesystem_process);

  // All bootstrap services are running under the lifecycle manager.
  ServiceProcessInfo folder_lifecycle{};
  ServiceProcessInfo filesystem_lifecycle{};
  ServiceProcessInfo discovery_lifecycle{};
  OOOS_CHECK(lifecycle.Get(manager.FolderServiceProcess(), &folder_lifecycle));
  OOOS_CHECK(lifecycle.Get(manager.FilesystemServiceProcess(),
                           &filesystem_lifecycle));
  OOOS_CHECK(lifecycle.Get(manager.DiscoveryServiceProcess(),
                           &discovery_lifecycle));
  OOOS_CHECK(folder_lifecycle.state == ServiceProcessState::kRunning);
  OOOS_CHECK(filesystem_lifecycle.state == ServiceProcessState::kRunning);
  OOOS_CHECK(discovery_lifecycle.state == ServiceProcessState::kRunning);
  OOOS_CHECK(folder_lifecycle.ensure_alive &&
             filesystem_lifecycle.ensure_alive &&
             discovery_lifecycle.ensure_alive);

  // The registry resolves both names and the endpoints are public.
  ooos::ServiceId service = 0;
  OOOS_CHECK(manager.LookupService("folder", &service) == ServiceStatus::kOk);
  OOOS_CHECK(service == manager.FolderServiceId());
  OOOS_CHECK(manager.LookupService("file", &service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(service == manager.FilesystemServiceId());
  EndpointId folder_endpoint = 0;
  EndpointId filesystem_endpoint = 0;
  bool folder_public = false;
  bool filesystem_public = false;
  OOOS_CHECK(manager.ServiceEndpoint("folder", &folder_endpoint) ==
             ServiceStatus::kOk);
  OOOS_CHECK(manager.ServiceEndpoint("file", &filesystem_endpoint) ==
             ServiceStatus::kOk);
  EndpointId discovery_endpoint = 0;
  bool discovery_public = false;
  OOOS_CHECK(manager.DiscoveryEndpoint() != 0);
  OOOS_CHECK(manager.ServiceEndpoint("discovery", &discovery_endpoint) ==
                 ServiceStatus::kOk &&
             discovery_endpoint == manager.DiscoveryEndpoint());
  OOOS_CHECK(endpoints.Access(folder_endpoint, &folder_public) ==
                 MessageStatus::kOk &&
             folder_public);
  OOOS_CHECK(endpoints.Access(filesystem_endpoint, &filesystem_public) ==
                 MessageStatus::kOk &&
             filesystem_public);
  OOOS_CHECK(endpoints.Access(discovery_endpoint, &discovery_public) ==
                 MessageStatus::kOk &&
             discovery_public);
  OOOS_CHECK(manager.LookupMount("/system", &service) == ServiceStatus::kOk);
  OOOS_CHECK(manager.LookupMount("/erofs", &service) == ServiceStatus::kOk);

  const ObjectId client = 42;
  EndpointId reply_endpoint = 0;
  OOOS_CHECK(endpoints.Create(client, true, &reply_endpoint) ==
             MessageStatus::kOk);

  // An idle step succeeds and does not consume anything.
  OOOS_CHECK(lifecycle.Step(manager.FolderServiceProcess()) ==
             ServiceProcessStatus::kOk);

  // Folder lookup request goes through the folder service process.
  FolderRequestMessage folder_request{};
  folder_request.version = kFolderProtocolVersion;
  folder_request.request_id = 5;
  folder_request.request = FolderRequest::kLookup;
  folder_request.folder = manager.FileSystem().Root();
  folder_request.reply_endpoint = reply_endpoint;
  folder_request.name_length = 6;
  const char folder_name[] = "system";
  for (uint32_t index = 0; index < folder_request.name_length; ++index)
    folder_request.name[index] = folder_name[index];
  uint8_t request_wire[kMaximumFolderMessageSize] = {};
  uint32_t request_length = 0;
  OOOS_CHECK(EncodeFolderRequest(folder_request, request_wire,
                                 sizeof(request_wire), &request_length) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(folder_endpoint, client, request_wire,
                            request_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FolderServiceProcess()) ==
             ServiceProcessStatus::kOk);
  uint8_t reply_wire[kMaximumFileMessageSize] = {};
  uint32_t reply_length = 0;
  FolderReplyMessage folder_reply{};
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFolderReply(reply_wire, reply_length, &folder_reply) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(folder_reply.request_id == folder_request.request_id);
  OOOS_CHECK(folder_reply.status == ServiceStatus::kOk);
  OOOS_CHECK(folder_reply.service == manager.FolderServiceId());
  OOOS_CHECK(folder_reply.endpoint == folder_endpoint);

  // Path lookup crosses mounts and returns the mounted service endpoint.
  FolderRequestMessage path_request{};
  path_request.version = kFolderProtocolVersion;
  path_request.request_id = 6;
  path_request.request = FolderRequest::kLookupPath;
  path_request.folder = manager.FileSystem().Root();
  path_request.reply_endpoint = reply_endpoint;
  const char storage_path[] = "/erofs/etc";
  path_request.name_length = 10;
  for (uint32_t index = 0; index < path_request.name_length; ++index)
    path_request.name[index] = storage_path[index];
  OOOS_CHECK(EncodeFolderRequest(path_request, request_wire,
                                 sizeof(request_wire), &request_length) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(folder_endpoint, client, request_wire,
                            request_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FolderServiceProcess()) ==
             ServiceProcessStatus::kOk);
  FolderReplyMessage path_reply{};
  reply_length = 0;
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFolderReply(reply_wire, reply_length, &path_reply) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(path_reply.request_id == path_request.request_id);
  OOOS_CHECK(path_reply.status == ServiceStatus::kOk);
  FolderId storage_folder = 0;
  ServiceId resolved_service = 0;
  OOOS_CHECK(manager.ResolvePath(manager.FileSystem().Root(), storage_path,
                                 &storage_folder, &resolved_service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(path_reply.folder == storage_folder);
  OOOS_CHECK(path_reply.service == manager.FilesystemServiceId());
  OOOS_CHECK(path_reply.endpoint == filesystem_endpoint);

  // Discovery lookup returns the public folder endpoint.
  DiscoveryRequestMessage discovery_request{};
  discovery_request.version = kDiscoveryProtocolVersion;
  discovery_request.request_id = 12;
  discovery_request.request = DiscoveryRequest::kLookup;
  discovery_request.reply_endpoint = reply_endpoint;
  discovery_request.name_length = 6;
  const char discovery_name[] = "folder";
  for (uint32_t index = 0; index < discovery_request.name_length; ++index)
    discovery_request.name[index] = discovery_name[index];
  uint8_t discovery_wire[kMaximumDiscoveryMessageSize] = {};
  uint32_t discovery_length = 0;
  OOOS_CHECK(EncodeDiscoveryRequest(discovery_request, discovery_wire,
                                    sizeof(discovery_wire),
                                    &discovery_length) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(discovery_endpoint, client, discovery_wire,
                            discovery_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.DiscoveryServiceProcess()) ==
             ServiceProcessStatus::kOk);
  DiscoveryReplyMessage discovery_reply{};
  reply_length = 0;
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeDiscoveryReply(reply_wire, reply_length,
                                  &discovery_reply) ==
             DiscoveryProtocolStatus::kOk);
  OOOS_CHECK(discovery_reply.request_id == discovery_request.request_id);
  OOOS_CHECK(discovery_reply.status == ServiceStatus::kOk);
  OOOS_CHECK(discovery_reply.endpoint == folder_endpoint);

  // EROFS files travel through the file service process. Create is rejected
  // with kReadOnly.
  FileRequestMessage file_request{};
  file_request.version = kFileProtocolVersion;
  file_request.request_id = 9;
  file_request.request = FileRequest::kCreate;
  file_request.object = storage_folder;
  file_request.reply_endpoint = reply_endpoint;
  file_request.payload_length = 8;
  const char file_name[] = "boot.log";
  for (uint32_t index = 0; index < file_request.payload_length; ++index)
    file_request.payload[index] = static_cast<uint8_t>(file_name[index]);
  uint8_t file_wire[kMaximumFileMessageSize] = {};
  uint32_t file_length = 0;
  OOOS_CHECK(EncodeFileRequest(file_request, file_wire, sizeof(file_wire),
                               &file_length) == FileProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(filesystem_endpoint, client, file_wire,
                            file_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FilesystemServiceProcess()) ==
             ServiceProcessStatus::kOk);
  FileReplyMessage file_reply{};
  reply_length = 0;
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFileReply(reply_wire, reply_length, &file_reply) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(file_reply.request_id == file_request.request_id);
  OOOS_CHECK(file_reply.status == FileStatus::kReadOnly);

  // Look up etc/boot.conf on the read-only EROFS mount.
  FileRequestMessage file_lookup{};
  file_lookup.version = kFileProtocolVersion;
  file_lookup.request_id = 11;
  file_lookup.request = FileRequest::kLookup;
  file_lookup.object = storage_folder;
  file_lookup.reply_endpoint = reply_endpoint;
  file_lookup.payload_length = 9;
  const char lookup_name[] = "boot.conf";
  for (uint32_t index = 0; index < file_lookup.payload_length; ++index)
    file_lookup.payload[index] = static_cast<uint8_t>(lookup_name[index]);
  OOOS_CHECK(EncodeFileRequest(file_lookup, file_wire, sizeof(file_wire),
                               &file_length) == FileProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(filesystem_endpoint, client, file_wire,
                            file_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FilesystemServiceProcess()) ==
             ServiceProcessStatus::kOk);
  reply_length = 0;
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFileReply(reply_wire, reply_length, &file_reply) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(file_reply.request_id == file_lookup.request_id);
  OOOS_CHECK(file_reply.status == FileStatus::kOk);
  OOOS_CHECK(file_reply.file != 0);
  OOOS_CHECK(file_reply.total_length == 5);
  const FileId created_file = file_reply.file;

  // A write to an EROFS file is rejected with kReadOnly.
  FileRequestMessage file_write{};
  file_write.version = kFileProtocolVersion;
  file_write.request_id = 10;
  file_write.request = FileRequest::kWrite;
  file_write.object = created_file;
  file_write.reply_endpoint = reply_endpoint;
  file_write.payload_length = 5;
  const uint8_t content[] = {'h', 'e', 'l', 'l', 'o'};
  for (uint32_t index = 0; index < 5; ++index)
    file_write.payload[index] = content[index];
  OOOS_CHECK(EncodeFileRequest(file_write, file_wire, sizeof(file_wire),
                               &file_length) == FileProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(filesystem_endpoint, client, file_wire,
                            file_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FilesystemServiceProcess()) ==
             ServiceProcessStatus::kOk);
  reply_length = 0;
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFileReply(reply_wire, reply_length, &file_reply) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(file_reply.request_id == file_write.request_id);
  OOOS_CHECK(file_reply.status == FileStatus::kReadOnly);

  FileRequestMessage file_read{};
  file_read.version = kFileProtocolVersion;
  file_read.request_id = 13;
  file_read.request = FileRequest::kRead;
  file_read.object = created_file;
  file_read.reply_endpoint = reply_endpoint;
  file_read.payload_length = 0;
  OOOS_CHECK(EncodeFileRequest(file_read, file_wire, sizeof(file_wire),
                               &file_length) == FileProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(filesystem_endpoint, client, file_wire,
                            file_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FilesystemServiceProcess()) ==
             ServiceProcessStatus::kOk);
  reply_length = 0;
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFileReply(reply_wire, reply_length, &file_reply) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(file_reply.request_id == file_read.request_id);
  OOOS_CHECK(file_reply.status == FileStatus::kOk);
  OOOS_CHECK(file_reply.offset == 0);
  OOOS_CHECK(file_reply.total_length == 5);
  OOOS_CHECK(file_reply.content_length == 5);
  OOOS_CHECK(file_reply.content[0] == 'h' && file_reply.content[4] == 'o');

  // Large EROFS files travel in chunks: 100 bytes in 45-byte chunks.
  uint8_t big_content[100]{};
  for (uint32_t index = 0; index < sizeof(big_content); ++index)
    big_content[index] = static_cast<uint8_t>(index * 3 + 1);
  FileRequestMessage big_lookup{};
  big_lookup.version = kFileProtocolVersion;
  big_lookup.request_id = 15;
  big_lookup.request = FileRequest::kLookup;
  big_lookup.object = storage_folder;
  big_lookup.reply_endpoint = reply_endpoint;
  big_lookup.payload_length = 7;
  const char big_name[] = "big.bin";
  for (uint32_t index = 0; index < big_lookup.payload_length; ++index)
    big_lookup.payload[index] = static_cast<uint8_t>(big_name[index]);
  OOOS_CHECK(EncodeFileRequest(big_lookup, file_wire, sizeof(file_wire),
                               &file_length) == FileProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(filesystem_endpoint, client, file_wire,
                            file_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FilesystemServiceProcess()) ==
             ServiceProcessStatus::kOk);
  reply_length = 0;
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFileReply(reply_wire, reply_length, &file_reply) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(file_reply.request_id == big_lookup.request_id);
  OOOS_CHECK(file_reply.status == FileStatus::kOk);
  OOOS_CHECK(file_reply.total_length == sizeof(big_content));
  const FileId big_file = file_reply.file;
  const uint32_t chunk_offsets[] = {0, 45, 90};
  const uint32_t chunk_sizes[] = {45, 45, 10};
  for (uint32_t chunk = 0; chunk < 3; ++chunk) {
    FileRequestMessage read_request{};
    read_request.version = kFileProtocolVersion;
    read_request.request_id = 30 + chunk;
    read_request.request = FileRequest::kRead;
    read_request.object = big_file;
    read_request.reply_endpoint = reply_endpoint;
    read_request.offset = chunk_offsets[chunk];
    OOOS_CHECK(EncodeFileRequest(read_request, file_wire, sizeof(file_wire),
                                 &file_length) == FileProtocolStatus::kOk);
    OOOS_CHECK(endpoints.Send(filesystem_endpoint, client, file_wire,
                              file_length) == MessageStatus::kOk);
    OOOS_CHECK(lifecycle.Step(manager.FilesystemServiceProcess()) ==
               ServiceProcessStatus::kOk);
    reply_length = 0;
    OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                                 sizeof(reply_wire), &reply_length, nullptr) ==
               MessageStatus::kOk);
    OOOS_CHECK(DecodeFileReply(reply_wire, reply_length, &file_reply) ==
               FileProtocolStatus::kOk);
    OOOS_CHECK(file_reply.request_id == read_request.request_id);
    OOOS_CHECK(file_reply.status == FileStatus::kOk);
    OOOS_CHECK(file_reply.offset == chunk_offsets[chunk]);
    OOOS_CHECK(file_reply.total_length == sizeof(big_content));
    OOOS_CHECK(file_reply.content_length == chunk_sizes[chunk]);
    for (uint32_t index = 0; index < chunk_sizes[chunk]; ++index)
      OOOS_CHECK(file_reply.content[index] ==
                 big_content[chunk_offsets[chunk] + index]);
  }
  // Reading at the end returns an empty chunk with the file size.
  FileRequestMessage end_request{};
  end_request.version = kFileProtocolVersion;
  end_request.request_id = 40;
  end_request.request = FileRequest::kRead;
  end_request.object = big_file;
  end_request.reply_endpoint = reply_endpoint;
  end_request.offset = sizeof(big_content);
  OOOS_CHECK(EncodeFileRequest(end_request, file_wire, sizeof(file_wire),
                               &file_length) == FileProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(filesystem_endpoint, client, file_wire,
                            file_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FilesystemServiceProcess()) ==
             ServiceProcessStatus::kOk);
  reply_length = 0;
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFileReply(reply_wire, reply_length, &file_reply) ==
             FileProtocolStatus::kOk);
  OOOS_CHECK(file_reply.status == FileStatus::kOk);
  OOOS_CHECK(file_reply.total_length == sizeof(big_content));
  OOOS_CHECK(file_reply.content_length == 0);

  // A failed ensure_alive service tears down its endpoint, registry name, and
  // mounts, wakes blocked senders, logs one bounded line, and restarts after
  // the backoff delay.
  WakeCapture wakes{};
  LogCapture log{};
  manager.SetWakeSink(ooos::ServiceWakeSink{&wakes, CaptureWake});
  manager.SetLogSink(ooos::ServiceLogSink{&log, CaptureLog});
  const EndpointId old_folder_endpoint = folder_endpoint;
  const ObjectId blocked_sender = 77;
  uint8_t* big_message =
      static_cast<uint8_t*>(std::malloc(kMaximumMessageSize));
  OOOS_CHECK(big_message != nullptr);
  std::memset(big_message, 0, kMaximumMessageSize);
  OOOS_CHECK(endpoints.Send(folder_endpoint, blocked_sender, big_message,
                            kMaximumMessageSize) == MessageStatus::kOk);
  std::free(big_message);
  const uint8_t small_message[1] = {0};
  OOOS_CHECK(endpoints.Send(folder_endpoint, blocked_sender, small_message,
                            1) == MessageStatus::kQueueFull);
  OOOS_CHECK(endpoints.WaitSend(folder_endpoint, blocked_sender,
                                small_message, 1) == MessageStatus::kOk);

  OOOS_CHECK(lifecycle.ReportFailure(manager.FolderServiceProcess()) ==
             ServiceProcessStatus::kOk);
  // The failed service process is released and removed from the process table.
  OOOS_CHECK(threads.releases == 1);
  OOOS_CHECK(threads.last_release == folder_process);
  ProcessInfo released_info{};
  OOOS_CHECK(!processes.Get(folder_process, &released_info));
  OOOS_CHECK(manager.ServiceEndpoint("folder", &folder_endpoint) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(manager.LookupService("folder", &service) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(manager.LookupMount("/system", &service) ==
             ServiceStatus::kInvalidMount);
  bool old_public = false;
  OOOS_CHECK(endpoints.Access(old_folder_endpoint, &old_public) ==
             MessageStatus::kEndpointClosed);
  OOOS_CHECK(wakes.count == 1);
  OOOS_CHECK(wakes.process == blocked_sender);
  OOOS_CHECK(wakes.status == MessageStatus::kEndpointClosed);
  OOOS_CHECK(log.count == 1);
  OOOS_CHECK(std::strcmp(log.line, "service folder failed") == 0);
  OOOS_CHECK(lifecycle.Poll() == 0);

  clock.now_ms = kInitialRestartDelayMs;
  OOOS_CHECK(lifecycle.Poll() == 1);
  OOOS_CHECK(threads.launches == 4);
  // A restart creates a fresh process and stack instead of reusing the failed
  // one.
  OOOS_CHECK(threads.last_process != folder_process);
  ProcessInfo restarted_info{};
  OOOS_CHECK(processes.Get(threads.last_process, &restarted_info));
  OOOS_CHECK(restarted_info.privilege == Privilege::kKernel);
  OOOS_CHECK(lifecycle.Get(manager.FolderServiceProcess(), &folder_lifecycle));
  OOOS_CHECK(folder_lifecycle.state == ServiceProcessState::kRunning);
  OOOS_CHECK(manager.LookupService("folder", &service) == ServiceStatus::kOk);
  ooos::ServiceId mounted_service = 0;
  OOOS_CHECK(manager.LookupMount("/system", &mounted_service) ==
                 ServiceStatus::kOk &&
             mounted_service == service);
  OOOS_CHECK(manager.ServiceEndpoint("folder", &folder_endpoint) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder_endpoint != old_folder_endpoint);
  OOOS_CHECK(endpoints.Access(folder_endpoint, &folder_public) ==
                 MessageStatus::kOk &&
             folder_public);

  // A controlled stop tears down the service, releases its process, and does
  // not restart it.
  OOOS_CHECK(lifecycle.Stop(manager.FilesystemServiceProcess()) ==
             ServiceProcessStatus::kOk);
  OOOS_CHECK(threads.releases == 2);
  OOOS_CHECK(threads.last_release == filesystem_process);
  OOOS_CHECK(!processes.Get(filesystem_process, &released_info));
  OOOS_CHECK(manager.LookupService("file", &service) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(manager.LookupMount("/erofs", &service) ==
             ServiceStatus::kInvalidMount);
  OOOS_CHECK(log.count == 2);
  OOOS_CHECK(std::strcmp(log.line, "service file stopped") == 0);
  clock.now_ms += kInitialRestartDelayMs;
  OOOS_CHECK(lifecycle.Poll() == 0);

  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int ProcessExitFanout() {
  TestAllocator allocator{0, 0};
  FakeClock clock{0};
  ProcessTable processes;
  processes.Initialize();
  EndpointTable endpoints;
  endpoints.Initialize(MessageMemory{&allocator, TestAllocate, TestFree});
  ServiceProcessManager lifecycle;
  lifecycle.Initialize(ServiceClock{&clock, ReadClock});
  BootServiceManager manager;
  manager.Initialize();
  const std::vector<uint8_t> image = TestErofsImage();
  manager.SetErofsImage(image.data(), static_cast<uint32_t>(image.size()));
  ThreadCapture threads{};
  manager.SetThreadSink(ServiceThreadSink{&threads, EnsureThread, nullptr,
                                         nullptr, ReleaseThread});
  ProcessId folder_process = 0;
  ProcessId filesystem_process = 0;
  OOOS_CHECK(manager.StartProcesses(&processes, &endpoints, &lifecycle,
                                    &folder_process, &filesystem_process) ==
             ServiceStatus::kOk);
  ProcessId exited_process = 0;
  OOOS_CHECK(processes.Create(processes.RootProcess(), Privilege::kUser,
                              &exited_process) == ProcessStatus::kOk);
  OOOS_CHECK(manager.ProcessExited(exited_process) == 0);

  const EndpointId targets[] = {manager.FolderEndpoint(),
                                manager.FilesystemEndpoint(),
                                manager.DiscoveryEndpoint()};
  for (const EndpointId target : targets) {
    ObjectId service_owner = 0;
    OOOS_CHECK(endpoints.Owner(target, &service_owner) == MessageStatus::kOk);
    uint8_t wire[ooos::module::kProcessExitEventBytes]{};
    uint32_t length = 0;
    ObjectId sender = 0;
    OOOS_CHECK(endpoints.Receive(target, service_owner, wire, sizeof(wire),
                                 &length, &sender) == MessageStatus::kOk);
    OOOS_CHECK(sender == processes.RootProcess());
    ProcessExitEvent event{};
    OOOS_CHECK(ooos::module::DecodeProcessExitEvent(wire, length, &event));
    OOOS_CHECK(event.process_id == exited_process);
  }
  endpoints.Shutdown();
  OOOS_CHECK(allocator.allocations == allocator.frees);
  return 0;
}

int ClientErrorsDoNotFailServices() {
  TestAllocator allocator{0, 0};
  FakeClock clock{0};
  ProcessTable processes;
  processes.Initialize();
  EndpointTable endpoints;
  endpoints.Initialize(MessageMemory{&allocator, TestAllocate, TestFree});
  ServiceProcessManager lifecycle;
  lifecycle.Initialize(ServiceClock{&clock, ReadClock});
  BootServiceManager manager;
  manager.Initialize();
  const std::vector<uint8_t> image = TestErofsImage();
  manager.SetErofsImage(image.data(), static_cast<uint32_t>(image.size()));
  ThreadCapture threads{};
  LogCapture log{};
  manager.SetThreadSink(ServiceThreadSink{&threads, EnsureThread, nullptr,
                                         nullptr, ReleaseThread});
  manager.SetLogSink(ooos::ServiceLogSink{&log, CaptureLog});

  ProcessId folder_process = 0;
  ProcessId filesystem_process = 0;
  OOOS_CHECK(manager.StartProcesses(&processes, &endpoints, &lifecycle,
                                    &folder_process,
                                    &filesystem_process) ==
             ServiceStatus::kOk);
  EndpointId folder_endpoint = 0;
  EndpointId filesystem_endpoint = 0;
  EndpointId discovery_endpoint = 0;
  OOOS_CHECK(manager.ServiceEndpoint("folder", &folder_endpoint) ==
             ServiceStatus::kOk);
  OOOS_CHECK(manager.ServiceEndpoint("file", &filesystem_endpoint) ==
             ServiceStatus::kOk);
  OOOS_CHECK(manager.ServiceEndpoint("discovery", &discovery_endpoint) ==
             ServiceStatus::kOk);

  const ObjectId attacker = 500;
  const ObjectId client = 501;
  EndpointId reply_endpoint = 0;
  OOOS_CHECK(endpoints.Create(client, true, &reply_endpoint) ==
             MessageStatus::kOk);

  // An oversized message from one sender does not block a fitting request
  // from another sender and does not fail or restart the folder service.
  uint8_t oversized[kMaximumFolderMessageSize + 1] = {};
  OOOS_CHECK(endpoints.Send(folder_endpoint, attacker, oversized,
                            sizeof(oversized)) == MessageStatus::kOk);
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request_id = 0x1234;
  request.request = FolderRequest::kLookup;
  request.folder = manager.FileSystem().Root();
  request.reply_endpoint = reply_endpoint;
  request.name_length = 6;
  const char name[] = "system";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = name[index];
  uint8_t request_wire[kMaximumFolderMessageSize] = {};
  uint32_t request_length = 0;
  OOOS_CHECK(EncodeFolderRequest(request, request_wire,
                                 sizeof(request_wire), &request_length) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(folder_endpoint, client, request_wire,
                            request_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FolderServiceProcess()) ==
             ServiceProcessStatus::kOk);
  uint8_t reply_wire[kMaximumFolderMessageSize] = {};
  uint32_t reply_length = 0;
  FolderReplyMessage reply{};
  OOOS_CHECK(endpoints.Receive(reply_endpoint, client, reply_wire,
                               sizeof(reply_wire), &reply_length, nullptr) ==
             MessageStatus::kOk);
  OOOS_CHECK(DecodeFolderReply(reply_wire, reply_length, &reply) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(reply.request_id == request.request_id);
  OOOS_CHECK(reply.status == ServiceStatus::kOk);
  ServiceProcessInfo info{};
  OOOS_CHECK(lifecycle.Get(manager.FolderServiceProcess(), &info) &&
             info.state == ServiceProcessState::kRunning);

  // A malformed folder request is discarded without failing the service.
  const uint8_t malformed[1] = {0};
  OOOS_CHECK(endpoints.Send(folder_endpoint, 502, malformed, 1) ==
             MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FolderServiceProcess()) ==
             ServiceProcessStatus::kOk);
  OOOS_CHECK(lifecycle.Get(manager.FolderServiceProcess(), &info) &&
             info.state == ServiceProcessState::kRunning);

  // A request whose reply endpoint is closed does not fail the service.
  EndpointId closed_reply = 0;
  OOOS_CHECK(endpoints.Create(503, true, &closed_reply) ==
             MessageStatus::kOk);
  OOOS_CHECK(endpoints.Close(closed_reply, 503) == MessageStatus::kOk);
  request.request_id = 0x1235;
  request.reply_endpoint = closed_reply;
  OOOS_CHECK(EncodeFolderRequest(request, request_wire,
                                 sizeof(request_wire), &request_length) ==
             FolderProtocolStatus::kOk);
  OOOS_CHECK(endpoints.Send(folder_endpoint, 503, request_wire,
                            request_length) == MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FolderServiceProcess()) ==
             ServiceProcessStatus::kOk);
  OOOS_CHECK(lifecycle.Get(manager.FolderServiceProcess(), &info) &&
             info.state == ServiceProcessState::kRunning);

  // The file and discovery services also stay running after malformed input.
  OOOS_CHECK(endpoints.Send(filesystem_endpoint, 504, malformed, 1) ==
             MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.FilesystemServiceProcess()) ==
             ServiceProcessStatus::kOk);
  OOOS_CHECK(lifecycle.Get(manager.FilesystemServiceProcess(), &info) &&
             info.state == ServiceProcessState::kRunning);
  OOOS_CHECK(endpoints.Send(discovery_endpoint, 505, malformed, 1) ==
             MessageStatus::kOk);
  OOOS_CHECK(lifecycle.Step(manager.DiscoveryServiceProcess()) ==
             ServiceProcessStatus::kOk);
  OOOS_CHECK(lifecycle.Get(manager.DiscoveryServiceProcess(), &info) &&
             info.state == ServiceProcessState::kRunning);

  OOOS_CHECK(log.count == 0);
  ooos::ServiceId service = 0;
  OOOS_CHECK(manager.LookupService("folder", &service) == ServiceStatus::kOk);
  OOOS_CHECK(manager.LookupService("file", &service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(manager.LookupService("discovery", &service) ==
             ServiceStatus::kOk);
  OOOS_CHECK(manager.LookupMount("/system", &service) == ServiceStatus::kOk);

  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int LegacyStartRollback() {
  TestAllocator allocator{0, 0};
  EndpointTable endpoints;
  endpoints.Initialize(MessageMemory{&allocator, TestAllocate, TestFree});
  BootServiceManager manager;
  manager.Initialize();
  const std::vector<uint8_t> image = TestErofsImage();
  manager.SetErofsImage(image.data(), static_cast<uint32_t>(image.size()));

  // One free endpoint slot: folder startup succeeds, file creation fails.
  for (uint32_t index = 0; index < 15; ++index) {
    EndpointId id = 0;
    OOOS_CHECK(endpoints.Create(99, true, &id) == MessageStatus::kOk);
    OOOS_CHECK(id == (index | (1u << 16)));
  }
  OOOS_CHECK(manager.Start(7, &endpoints) == ServiceStatus::kTableFull);
  bool public_endpoint = false;
  const EndpointId partial = 15 | (1u << 16);
  OOOS_CHECK(endpoints.Access(partial, &public_endpoint) ==
             MessageStatus::kEndpointClosed);
  ooos::ServiceId service = 0;
  OOOS_CHECK(manager.LookupService("folder", &service) ==
             ServiceStatus::kNotFound);

  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);

  // A repeated legacy start fails at registration and closes its new endpoints.
  endpoints.Initialize(MessageMemory{&allocator, TestAllocate, TestFree});
  BootServiceManager second;
  second.Initialize();
  second.SetErofsImage(image.data(), static_cast<uint32_t>(image.size()));
  OOOS_CHECK(second.Start(1, &endpoints) == ServiceStatus::kOk);
  EndpointId old_folder_endpoint = 0;
  OOOS_CHECK(second.ServiceEndpoint("folder", &old_folder_endpoint) ==
             ServiceStatus::kOk);
  OOOS_CHECK(second.Start(1, &endpoints) == ServiceStatus::kTableFull);
  const EndpointId new_folder = 2 | (1u << 16);
  const EndpointId new_filesystem = 3 | (1u << 16);
  OOOS_CHECK(endpoints.Access(new_folder, &public_endpoint) ==
             MessageStatus::kEndpointClosed);
  OOOS_CHECK(endpoints.Access(new_filesystem, &public_endpoint) ==
             MessageStatus::kEndpointClosed);
  EndpointId current_folder_endpoint = 0;
  OOOS_CHECK(second.ServiceEndpoint("folder", &current_folder_endpoint) ==
                 ServiceStatus::kOk &&
             current_folder_endpoint == old_folder_endpoint);
  OOOS_CHECK(second.LookupMount("/system", &service) == ServiceStatus::kOk);
  OOOS_CHECK(second.LookupMount("/erofs", &service) == ServiceStatus::kOk);

  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

int RollbackPartialStartup() {
  TestAllocator allocator{0, 0};
  FakeClock clock{0};
  ProcessTable processes;
  processes.Initialize();
  EndpointTable endpoints;
  endpoints.Initialize(MessageMemory{&allocator, TestAllocate, TestFree});
  ServiceProcessManager lifecycle;
  lifecycle.Initialize(ServiceClock{&clock, ReadClock});
  BootServiceManager manager;
  manager.Initialize();
  const std::vector<uint8_t> image = TestErofsImage();
  manager.SetErofsImage(image.data(), static_cast<uint32_t>(image.size()));
  ThreadCapture threads{};
  // Let the folder service start, then fail the file service thread launch.
  threads.fail_on_launch = 2;
  LogCapture log{};
  manager.SetThreadSink(ServiceThreadSink{&threads, EnsureThread, nullptr,
                                         nullptr, ReleaseThread});
  manager.SetLogSink(ooos::ServiceLogSink{&log, CaptureLog});

  ProcessId folder_process = 0;
  ProcessId filesystem_process = 0;
  OOOS_CHECK(manager.StartProcesses(&processes, &endpoints, &lifecycle,
                                    &folder_process,
                                    &filesystem_process) ==
             ServiceStatus::kTableFull);
  OOOS_CHECK(folder_process == 0 && filesystem_process == 0);
  // Both started services released their processes and the created processes
  // are gone.
  OOOS_CHECK(threads.releases == 2);
  ProcessInfo leftover{};
  for (ProcessId id = 2; id <= 4; ++id) {
    OOOS_CHECK(!processes.Get(id, &leftover));
  }
  // No lifecycle entries, registry names, or mounts remain.
  ServiceProcessId lifecycle_service = 0;
  OOOS_CHECK(!lifecycle.LookupName("folder", &lifecycle_service));
  OOOS_CHECK(!lifecycle.LookupName("file", &lifecycle_service));
  OOOS_CHECK(!lifecycle.LookupName("discovery", &lifecycle_service));
  ooos::ServiceId service = 0;
  OOOS_CHECK(manager.LookupService("folder", &service) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(manager.LookupService("file", &service) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(manager.LookupMount("/system", &service) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(manager.LookupMount("/erofs", &service) ==
             ServiceStatus::kNotFound);
  OOOS_CHECK(manager.DiscoveryEndpoint() == static_cast<EndpointId>(-1));

  // A later complete startup succeeds from the rolled-back state.
  threads.fail_on_launch = 0;
  OOOS_CHECK(manager.StartProcesses(&processes, &endpoints, &lifecycle,
                                    &folder_process,
                                    &filesystem_process) ==
             ServiceStatus::kOk);
  OOOS_CHECK(folder_process != 0 && filesystem_process != 0);
  OOOS_CHECK(manager.LookupService("folder", &service) == ServiceStatus::kOk);
  OOOS_CHECK(manager.LookupMount("/system", &service) == ServiceStatus::kOk);
  OOOS_CHECK(manager.DiscoveryEndpoint() != 0);

  endpoints.Shutdown();
  OOOS_CHECK(allocator.frees == allocator.allocations);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"boot_service_process.start_and_route_requests",
       StartAndRouteRequests},
      {"boot_service_process.client_errors_do_not_fail_services",
       ClientErrorsDoNotFailServices},
      {"boot_service_process.legacy_start_rollback", LegacyStartRollback},
      {"boot_service_process.rollback_partial_startup",
       RollbackPartialStartup},
      {"boot_service_process.process_exit_fanout", ProcessExitFanout},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
