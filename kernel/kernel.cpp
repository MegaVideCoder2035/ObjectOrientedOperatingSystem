#include "ooos/boot_info.h"
#include "ooos/compat_fs.h"
#include "ooos/cpu.h"
#include "ooos/filesystem.h"
#include "ooos/file_service.h"
#include "ooos/folder_protocol.h"
#include "core/runtime.h"
#include "ooos/folder_service.h"
#include "ooos/kernel_allocator.h"
#include "ooos/memory.h"
#include "ooos/message.h"
#include "ooos/object.h"
#include "ooos/process.h"
#include "ooos/serialization.h"
#include "ooos/service.h"
#include "ooos/service_manager.h"
#include "ooos/serial.h"
#include "ooos/syscall.h"
#include "ooos/timer.h"
#include "ooos/vfs.h"

#include <stdint.h>

namespace ooos {

ProcessTable g_processes;
Scheduler g_scheduler;
EndpointTable g_endpoints;
ProcessId g_current_process = 0;

namespace {

constexpr uint32_t kVgaWidth = 80;
constexpr uint32_t kVgaHeight = 25;
constexpr uintptr_t kVgaMemory = 0xB8000;

volatile uint16_t* const kVga =
    reinterpret_cast<volatile uint16_t*>(kVgaMemory);

[[noreturn]] void Halt() {
  for (;;) {
    __asm__ volatile("cli; hlt");
  }
}

[[noreturn]] void Panic(const char* reason) {
  WriteSerialLine("OOOS: PANIC");
  WriteSerialLine(reason);
  Halt();
}

BootInfo ValidateBootInfo(uint32_t multiboot_magic,
                          uint32_t multiboot_info_address) {
  const MultibootInfo* info = multiboot_info_address == 0
                                  ? nullptr
                                  : reinterpret_cast<const MultibootInfo*>(
                                        static_cast<uintptr_t>(
                                            multiboot_info_address));
  const BootValidationStatus status =
      ValidateBootInfoData(multiboot_magic, info);
  if (status != BootValidationStatus::kOk) {
    Panic(BootValidationFailureReason(status));
  }

  return BootInfo{multiboot_magic, info};
}

void ClearVga() {
  for (uint32_t index = 0; index < kVgaWidth * kVgaHeight; ++index) {
    kVga[index] = static_cast<uint16_t>(' ') |
                  (static_cast<uint16_t>(0x07) << 8);
  }
}

void WriteVga(const char* message) {
  for (uint32_t index = 0; message[index] != '\0'; ++index) {
    kVga[index] = static_cast<uint16_t>(message[index]) |
                  (static_cast<uint16_t>(0x0F) << 8);
  }
}

void WriteSerialHex(uint64_t value) {
  static constexpr char kHex[] = "0123456789abcdef";
  char buffer[19] = "0x0000000000000000";
  for (uint32_t index = 0; index < 16; ++index) {
    buffer[2 + index] = kHex[(value >> (60 - index * 4)) & 0xF];
  }
  WriteSerialLine(buffer);
}

bool RunMemorySmokeTest() {
  constexpr uint64_t kTestVirtualAddress = 0x100000000ULL;
  const uint64_t page = AllocatePage();
  if (page == 0) {
    WriteSerialLine("OOOS: smoke failure: page allocation");
    return false;
  }
  if (MapPage(kTestVirtualAddress, page, kPageWritable) !=
      MemoryStatus::kOk) {
    WriteSerialLine("OOOS: smoke failure: map");
    return false;
  }
  uint64_t translated = 0;
  const bool translated_ok =
      TranslatePage(kTestVirtualAddress + 17, &translated) &&
      translated == page + 17;
  if (!translated_ok) WriteSerialLine("OOOS: smoke failure: translate");
  const bool unmapped = UnmapPage(kTestVirtualAddress) == MemoryStatus::kOk;
  if (!unmapped) WriteSerialLine("OOOS: smoke failure: unmap");
  const bool freed = FreePage(page) == MemoryStatus::kOk;
  if (!freed) {
    WriteSerialLine("OOOS: smoke failure: free");
    WriteSerialHex(page);
  }
  return translated_ok && unmapped && freed;
}

bool RunAddressSpaceSmokeTest() {
  constexpr uint64_t kTestAddress = 0x8000000000ULL;
  const uint64_t before = AvailablePageCount();
  const uint64_t root = AllocateAddressSpace();
  if (root == 0) return false;
  const uint64_t page = AllocatePage();
  if (page == 0) return false;
  if (MapPageInAddressSpace(root, kTestAddress, page,
                            kPageWritable | kPageUser) != MemoryStatus::kOk) {
    return false;
  }
  if (FreePage(page) != MemoryStatus::kPageInUse) return false;
  // Non-canonical and invalid-root mappings must be rejected.
  if (MapPageInAddressSpace(root, 0x0000800000000000ULL, page,
                            kPageWritable | kPageUser) !=
          MemoryStatus::kInvalidAddress ||
      MapPageInAddressSpace(0x1000, kTestAddress, page, kPageWritable) !=
          MemoryStatus::kInvalidAddress ||
      MapPageInAddressSpace(root, 0x100000000ULL, page, kPageWritable) !=
          MemoryStatus::kInvalidAddress) {
    return false;
  }
  if (UnmapPageInAddressSpace(root, kTestAddress) != MemoryStatus::kOk ||
      FreePage(page) != MemoryStatus::kOk) {
    return false;
  }
  if (DestroyAddressSpace(root) != MemoryStatus::kOk ||
      DestroyAddressSpace(root) != MemoryStatus::kInvalidAddress ||
      AvailablePageCount() != before) {
    return false;
  }
  return true;
}

bool RunCoreRuntimeSmokeTest() {
  const char source[] = "ab\0cd";
  char buffer[16];
  for (uint32_t index = 0; index < sizeof(buffer); ++index) buffer[index] = 'x';
  if (memcpy(buffer, source, sizeof(source)) != buffer ||
      buffer[0] != 'a' || buffer[2] != '\0' || buffer[4] != 'd') {
    return false;
  }
  if (memset(buffer, 'z', 4) != buffer || buffer[3] != 'z' ||
      buffer[4] != 'd') {
    return false;
  }
  char overlap[8] = "abcdefg";
  if (memmove(overlap + 2, overlap, 5) != overlap + 2 ||
      memcmp(overlap, "ababcde", 8) != 0) {
    return false;
  }
  if (memcmp("abc", "abd", 3) >= 0 || memchr("hello", 'l', 5) == nullptr ||
      memchr("hello", 'x', 5) != nullptr) {
    return false;
  }
  if (strlen("hello") != 5 || strnlen("hello", 3) != 3 ||
      strcmp("abc", "abd") >= 0 || strncmp("abc", "abd", 2) != 0) {
    return false;
  }
  char text[16];
  if (strcpy(text, "hi") != text || strcmp(text, "hi") != 0) return false;
  if (strncpy(text, "abc", 4) != text || text[3] != '\0') return false;
  if (strcat(text, "de") != text || strcmp(text, "abcde") != 0) return false;
  if (strncat(text, "fg", 1) != text || strcmp(text, "abcdef") != 0)
    return false;
  if (strchr(text, 'c') != text + 2 || strrchr(text, 'z') != nullptr ||
      strstr(text, "cd") != text + 2 || strstr(text, "zz") != nullptr) {
    return false;
  }
  return true;
}

bool RunKernelAllocatorSmokeTest() {
  core::Allocator& allocator = KernelAllocator();
  const uint64_t initial_free = allocator.FreeBytes();
  if (initial_free == 0) return false;

  // Medium requests use KiB chunks and restore free space when freed.
  void* medium = KernelAllocate(10 * core::kKiB);
  if (medium == nullptr || allocator.FreeBytes() != initial_free - 10 * core::kKiB)
    return false;
  static_cast<uint8_t*>(medium)[10 * core::kKiB - 1] = 0x5A;
  if (KernelFree(medium, 10 * core::kKiB) != core::AllocatorStatus::kOk ||
      allocator.FreeBytes() != initial_free) {
    return false;
  }
  void* boundary = KernelAllocate(core::kKiBAllocationLimit - 1);
  if (boundary == nullptr ||
      KernelFree(boundary, core::kKiBAllocationLimit - 1) !=
          core::AllocatorStatus::kOk ||
      allocator.FreeBytes() != initial_free) {
    return false;
  }

  // Large requests use MiB chunks.
  void* large = KernelAllocate(core::kMiB);
  if (large == nullptr ||
      allocator.FreeBytes() != initial_free - core::kMiB) {
    return false;
  }
  static_cast<uint8_t*>(large)[core::kMiB - 1] = 0xA5;
  if (KernelFree(large, core::kMiB) != core::AllocatorStatus::kOk ||
      allocator.FreeBytes() != initial_free ||
      KernelAllocate(100 * core::kMiB) != nullptr) {
    return false;
  }

  // Small requests use the ledger without rounding to chunk sizes.
  void* small = KernelAllocate(100);
  void* second = KernelAllocate(200);
  if (small == nullptr || second == nullptr) return false;
  memset(small, 0x11, 100);
  memset(second, 0x22, 200);
  if (KernelFree(small, 100) != core::AllocatorStatus::kOk ||
      KernelFree(small, 100) != core::AllocatorStatus::kInvalidPointer ||
      KernelFree(second, 200) != core::AllocatorStatus::kOk) {
    return false;
  }
  void* blocks[8];
  for (uint32_t index = 0; index < 8; ++index) {
    blocks[index] = KernelAllocate(800);
    if (blocks[index] == nullptr) return false;
  }
  if (allocator.DefragmentationCount() == 0) return false;
  for (uint32_t index = 0; index < 8; ++index) {
    if (KernelFree(blocks[index], 800) != core::AllocatorStatus::kOk)
      return false;
  }
  return true;
}

bool RunMessageSmokeTest() {
  EndpointTable endpoints;
  endpoints.Initialize();
  EndpointId endpoint = 0;
  if (endpoints.Create(1, &endpoint) != MessageStatus::kOk) return false;
  const uint8_t payload[] = {0x10, 0x20, 0x30};
  for (uint32_t index = 0; index < kMessageQueueCapacity; ++index) {
    if (endpoints.Send(endpoint, 2, payload, sizeof(payload)) !=
        MessageStatus::kOk) {
      return false;
    }
  }
  if (endpoints.Send(endpoint, 2, payload, sizeof(payload)) !=
      MessageStatus::kQueueFull) {
    return false;
  }
  bool ready = false;
  if (endpoints.Poll(endpoint, &ready) != MessageStatus::kOk || !ready)
    return false;
  Message message{};
  if (endpoints.Receive(endpoint, 2, &message) !=
          MessageStatus::kPermissionDenied ||
      endpoints.Receive(endpoint, 1, &message) != MessageStatus::kOk ||
      message.sender != 2 || message.length != sizeof(payload) ||
      message.bytes[1] != payload[1]) {
    return false;
  }
  if (endpoints.Wait(endpoint, &ready) != MessageStatus::kOk || !ready)
    return false;

  EndpointId pending_endpoint = 0;
  if (endpoints.Create(1, &pending_endpoint) != MessageStatus::kOk ||
      endpoints.Send(pending_endpoint, 2, payload, sizeof(payload)) !=
          MessageStatus::kOk ||
      endpoints.Close(pending_endpoint, 2) != MessageStatus::kPermissionDenied ||
      endpoints.Close(pending_endpoint, 1) != MessageStatus::kOk ||
      endpoints.Poll(pending_endpoint, &ready) !=
          MessageStatus::kInvalidEndpoint) {
    return false;
  }
  return true;
}

bool RunSerializationSmokeTest() {
  uint8_t encoded[kMaximumSerializedValueSize]{};
  uint32_t encoded_length = 0;
  Value original{};
  original.type = ValueType::kInteger;
  original.integer = -123456789;
  if (SerializeValue(original, encoded, sizeof(encoded), &encoded_length) !=
          SerializationStatus::kOk ||
      encoded_length != 13) {
    return false;
  }
  ValueArena arena;
  Value decoded{};
  if (DeserializeValue(encoded, encoded_length, &arena, &decoded) !=
          SerializationStatus::kOk ||
      decoded.type != ValueType::kInteger || decoded.integer != original.integer) {
    return false;
  }

  original = Value{};
  original.type = ValueType::kString;
  original.length = 5;
  const uint8_t text[] = {'h', 'e', 'l', 'l', 'o'};
  for (uint32_t index = 0; index < original.length; ++index)
    original.bytes[index] = text[index];
  if (SerializeValue(original, encoded, sizeof(encoded), &encoded_length) !=
          SerializationStatus::kOk ||
      DeserializeValue(encoded, encoded_length, &arena, &decoded) !=
          SerializationStatus::kOk ||
      decoded.type != ValueType::kString || decoded.length != 5 ||
      decoded.bytes[4] != 'o') {
    return false;
  }

  if (DeserializeValue(encoded, encoded_length - 1, &arena, &decoded) !=
          SerializationStatus::kMalformed ||
      SerializeValue(original, encoded, 4, &encoded_length) !=
          SerializationStatus::kBufferTooSmall) {
    return false;
  }

  // Bounded list round trip.
  Value list_values[2];
  list_values[0].type = ValueType::kInteger;
  list_values[0].integer = 7;
  list_values[1].type = ValueType::kString;
  list_values[1].length = 2;
  list_values[1].bytes[0] = 'h';
  list_values[1].bytes[1] = 'i';
  Value list{};
  list.type = ValueType::kList;
  list.elements = list_values;
  list.element_count = 2;
  if (SerializeValue(list, encoded, sizeof(encoded), &encoded_length) !=
          SerializationStatus::kOk ||
      encoded_length != 25 ||
      DeserializeValue(encoded, encoded_length, &arena, &decoded) !=
          SerializationStatus::kOk ||
      decoded.type != ValueType::kList || decoded.element_count != 2 ||
      decoded.elements[0].integer != 7 ||
      decoded.elements[1].type != ValueType::kString ||
      decoded.elements[1].bytes[1] != 'i' ||
      DeserializeValue(encoded, encoded_length - 1, &arena, &decoded) !=
          SerializationStatus::kMalformed) {
    return false;
  }

  // String-keyed map round trip and key-length rejection.
  Value map_value{};
  map_value.type = ValueType::kInteger;
  map_value.integer = 42;
  ValueMapEntry entry{};
  entry.key_length = 3;
  entry.key[0] = 'k';
  entry.key[1] = 'e';
  entry.key[2] = 'y';
  entry.value = &map_value;
  Value map{};
  map.type = ValueType::kMap;
  map.entries = &entry;
  map.entry_count = 1;
  if (SerializeValue(map, encoded, sizeof(encoded), &encoded_length) !=
          SerializationStatus::kOk ||
      DeserializeValue(encoded, encoded_length, &arena, &decoded) !=
          SerializationStatus::kOk ||
      decoded.type != ValueType::kMap || decoded.entry_count != 1 ||
      decoded.entries[0].key_length != 3 || decoded.entries[0].key[0] != 'k' ||
      decoded.entries[0].value->integer != 42) {
    return false;
  }
  uint8_t malformed_map[kMaximumSerializedValueSize]{};
  for (uint32_t index = 0; index < encoded_length; ++index)
    malformed_map[index] = encoded[index];
  malformed_map[5] = kMaximumKeyLength + 1;
  if (DeserializeValue(malformed_map, encoded_length, &arena, &decoded) !=
          SerializationStatus::kMalformed) {
    return false;
  }
  entry.key_length = kMaximumKeyLength + 1;
  if (SerializeValue(map, encoded, sizeof(encoded), &encoded_length) !=
          SerializationStatus::kInvalidValue) {
    return false;
  }

  // Limit checks: element count, nesting depth, and total size.
  Value many[9];
  list.elements = many;
  list.element_count = kMaximumListElements + 1;
  if (SerializeValue(list, encoded, sizeof(encoded), &encoded_length) !=
          SerializationStatus::kInvalidValue) {
    return false;
  }
  Value deep[kMaximumValueDepth + 1];
  for (uint32_t index = 0; index < kMaximumValueDepth + 1; ++index) {
    deep[index].type = ValueType::kList;
    deep[index].element_count = index + 1 < kMaximumValueDepth + 1 ? 1 : 0;
    deep[index].elements =
        index + 1 < kMaximumValueDepth + 1 ? &deep[index + 1] : nullptr;
  }
  if (SerializeValue(deep[0], encoded, sizeof(encoded), &encoded_length) !=
          SerializationStatus::kInvalidValue) {
    return false;
  }
  Value integers[5];
  for (uint32_t index = 0; index < 5; ++index) {
    integers[index].type = ValueType::kInteger;
    integers[index].integer = 0;
  }
  list.elements = integers;
  list.element_count = 5;
  if (SerializeValue(list, encoded, sizeof(encoded), &encoded_length) !=
          SerializationStatus::kBufferTooSmall) {
    return false;
  }
  return true;
}

bool RunServiceSmokeTest() {
  ServiceRegistry services;
  services.Initialize();
  ServiceId service = 0;
  if (services.Register("folder", 2, 3, &service) != ServiceStatus::kOk ||
      services.Register("folder", 4, 5, &service) !=
          ServiceStatus::kAlreadyRegistered) {
    return false;
  }
  ServiceId looked_up = 0;
  ObjectId owner = 0;
  EndpointId endpoint = 0;
  if (services.Lookup("folder", &looked_up) != ServiceStatus::kOk ||
      looked_up != service ||
      services.Get(service, 4, &owner, &endpoint) !=
          ServiceStatus::kPermissionDenied ||
      services.Get(service, 2, &owner, &endpoint) != ServiceStatus::kOk ||
      owner != 2 || endpoint != 3 ||
      services.Unregister(service, 4) != ServiceStatus::kPermissionDenied ||
      services.Unregister(service, 2) != ServiceStatus::kOk ||
      services.Lookup("folder", &looked_up) != ServiceStatus::kNotFound) {
    return false;
  }

  FolderTree folders;
  folders.Initialize();
  FolderId system = 0;
  FolderId child = 0;
  if (folders.Create(folders.Root(), "system", &system) != ServiceStatus::kOk ||
      folders.Create(system, "services", &child) != ServiceStatus::kOk ||
      folders.Lookup(folders.Root(), "system", &looked_up) !=
          ServiceStatus::kOk ||
      looked_up != system ||
      folders.Create(folders.Root(), "system", &child) !=
          ServiceStatus::kAlreadyRegistered ||
      folders.Lookup(system, "missing", &child) != ServiceStatus::kNotFound) {
    return false;
  }
  if (folders.LookupPath(folders.Root(), "/system/services", &child) !=
          ServiceStatus::kOk ||
      child == system ||
      folders.LookupPath(folders.Root(), "system/missing", &child) !=
          ServiceStatus::kNotFound ||
      folders.LookupPath(folders.Root(), "system//services", &child) !=
          ServiceStatus::kInvalidName ||
      folders.LookupPath(folders.Root(), "/", &child) != ServiceStatus::kOk ||
      child != folders.Root()) {
    return false;
  }
  ServiceId mounted = 0;
  if (folders.Mount(system, service) != ServiceStatus::kOk ||
      folders.Mount(system, service) != ServiceStatus::kAlreadyMounted ||
      folders.GetMount(system, &mounted) != ServiceStatus::kOk ||
      mounted != service || folders.Unmount(system) != ServiceStatus::kOk ||
      folders.GetMount(system, &mounted) != ServiceStatus::kNotFound ||
      folders.Mount(99, service) != ServiceStatus::kInvalidMount) {
    return false;
  }
  uint8_t wire[kMaximumFolderMessageSize]{};
  uint32_t wire_length = 0;
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request_id = 1;
  request.request = FolderRequest::kCreate;
  request.folder = folders.Root();
  request.name_length = 6;
  request.reply_endpoint = 0;
  const char protocol_name[] = "config";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = protocol_name[index];
  if (EncodeFolderRequest(request, wire, sizeof(wire), &wire_length) !=
          FolderProtocolStatus::kOk ||
      DecodeFolderRequest(wire, wire_length, &request) !=
          FolderProtocolStatus::kOk ||
      folders.Create(folders.Root(), request.name, &child) !=
          ServiceStatus::kOk) {
    return false;
  }
  FolderReplyMessage reply{};
  reply.version = kFolderProtocolVersion;
  reply.request_id = request.request_id;
  reply.status = ServiceStatus::kOk;
  reply.folder = child;
  FolderReplyMessage decoded_reply{};
  if (EncodeFolderReply(reply, wire, sizeof(wire), &wire_length) !=
          FolderProtocolStatus::kOk ||
      DecodeFolderReply(wire, wire_length, &decoded_reply) !=
          FolderProtocolStatus::kOk ||
      decoded_reply.version != kFolderProtocolVersion ||
      decoded_reply.request_id != request.request_id ||
      decoded_reply.status != ServiceStatus::kOk ||
      decoded_reply.folder != child ||
      DecodeFolderRequest(wire, 2, &request) !=
          FolderProtocolStatus::kMalformed) {
    return false;
  }
  return true;
}

bool RunFolderServiceSmokeTest() {
  VirtualFileSystem filesystem;
  filesystem.Initialize();
  FolderService service;
  service.Initialize(&filesystem);
  uint8_t request_wire[kMaximumFolderMessageSize]{};
  uint8_t reply_wire[kMaximumFolderMessageSize]{};
  uint32_t request_length = 0;
  uint32_t reply_length = 0;
  FolderRequestMessage request{};
  request.version = kFolderProtocolVersion;
  request.request_id = 11;
  request.request = FolderRequest::kCreate;
  request.folder = filesystem.Root();
  request.reply_endpoint = 0;
  request.name_length = 6;
  const char name[] = "system";
  for (uint32_t index = 0; index < request.name_length; ++index)
    request.name[index] = name[index];
  if (EncodeFolderRequest(request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      service.Handle(request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FolderProtocolStatus::kOk) {
    return false;
  }
  FolderReplyMessage reply{};
  if (DecodeFolderReply(reply_wire, reply_length, &reply) !=
          FolderProtocolStatus::kOk ||
      reply.version != kFolderProtocolVersion ||
      reply.request_id != request.request_id ||
      reply.status != ServiceStatus::kOk) {
    return false;
  }
  const FolderId created = reply.folder;
  request.request = FolderRequest::kLookup;
  request.folder = filesystem.Root();
  if (EncodeFolderRequest(request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      service.Handle(request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FolderProtocolStatus::kOk ||
      DecodeFolderReply(reply_wire, reply_length, &reply) !=
          FolderProtocolStatus::kOk ||
      reply.status != ServiceStatus::kOk || reply.folder != created) {
    return false;
  }
  request.request = FolderRequest::kMount;
  request.folder = reply.folder;
  request.service = 4;
  if (EncodeFolderRequest(request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      service.Handle(request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FolderProtocolStatus::kOk ||
      filesystem.MountedService("/system", &request.service) !=
          ServiceStatus::kOk ||
      request.service != 4) {
    return false;
  }

  // Endpoint-dispatch path: request is queued and service sends a reply.
  EndpointTable endpoints;
  endpoints.Initialize();
  EndpointId service_endpoint = 0;
  EndpointId reply_endpoint = 0;
  if (endpoints.Create(1, &service_endpoint) != MessageStatus::kOk ||
      endpoints.Create(7, &reply_endpoint) != MessageStatus::kOk) {
    return false;
  }
  FolderRequestMessage dispatch_request{};
  dispatch_request.version = kFolderProtocolVersion;
  dispatch_request.request_id = 22;
  dispatch_request.request = FolderRequest::kLookup;
  dispatch_request.folder = filesystem.Root();
  dispatch_request.reply_endpoint = reply_endpoint;
  dispatch_request.name_length = 6;
  for (uint32_t index = 0; index < dispatch_request.name_length; ++index)
    dispatch_request.name[index] = name[index];
  if (EncodeFolderRequest(dispatch_request, request_wire, sizeof(request_wire),
                          &request_length) != FolderProtocolStatus::kOk ||
      endpoints.Send(service_endpoint, 7, request_wire, request_length) !=
          MessageStatus::kOk ||
      service.Dispatch(&endpoints, service_endpoint, 1) !=
          FolderProtocolStatus::kOk) {
    return false;
  }
  Message dispatch_reply{};
  FolderReplyMessage decoded_dispatch_reply{};
  if (endpoints.Receive(reply_endpoint, 7, &dispatch_reply) !=
          MessageStatus::kOk ||
      DecodeFolderReply(dispatch_reply.bytes, dispatch_reply.length,
                        &decoded_dispatch_reply) != FolderProtocolStatus::kOk ||
      decoded_dispatch_reply.request_id != dispatch_request.request_id ||
      decoded_dispatch_reply.status != ServiceStatus::kOk ||
      decoded_dispatch_reply.folder != created) {
    return false;
  }
  return true;
}

bool RunFileServiceSmokeTest() {
  VirtualFileSystem filesystem;
  filesystem.Initialize();
  FolderId system = 0;
  FolderId storage = 0;
  if (filesystem.CreateFolder(filesystem.Root(), "system", &system) !=
          ServiceStatus::kOk ||
      filesystem.CreateFolder(system, "storage", &storage) !=
          ServiceStatus::kOk) {
    return false;
  }
  FileService service;
  service.Initialize(&filesystem);
  uint8_t request_wire[kMaximumFileMessageSize]{};
  uint8_t reply_wire[kMaximumFileMessageSize]{};
  uint32_t request_length = 0;
  uint32_t reply_length = 0;
  FileRequestMessage request{};
  request.version = kFileProtocolVersion;
  request.request_id = 31;
  request.request = FileRequest::kCreate;
  const char name[] = "boot.log";
  request.payload_length = 8;
  for (uint32_t index = 0; index < request.payload_length; ++index)
    request.payload[index] = static_cast<uint8_t>(name[index]);
  if (EncodeFileRequest(request, request_wire, sizeof(request_wire),
                        &request_length) != FileProtocolStatus::kOk ||
      service.Handle(31, request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FileProtocolStatus::kOk) {
    return false;
  }
  FileReplyMessage reply{};
  if (DecodeFileReply(reply_wire, reply_length, &reply) !=
          FileProtocolStatus::kOk ||
      reply.version != kFileProtocolVersion ||
      reply.request_id != request.request_id ||
      reply.status != FileStatus::kOk) {
    return false;
  }
  const FileId file = reply.file;
  request = FileRequestMessage{};
  request.version = kFileProtocolVersion;
  request.request_id = 32;
  request.request = FileRequest::kWrite;
  request.object = file;
  request.payload_length = 5;
  const uint8_t content[] = {'h', 'e', 'l', 'l', 'o'};
  for (uint32_t index = 0; index < request.payload_length; ++index)
    request.payload[index] = content[index];
  if (EncodeFileRequest(request, request_wire, sizeof(request_wire),
                        &request_length) != FileProtocolStatus::kOk ||
      service.Handle(31, request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FileProtocolStatus::kOk ||
      DecodeFileReply(reply_wire, reply_length, &reply) !=
          FileProtocolStatus::kOk ||
      reply.request_id != request.request_id ||
      reply.status != FileStatus::kOk) {
    return false;
  }
  request = FileRequestMessage{};
  request.version = kFileProtocolVersion;
  request.request_id = 33;
  request.request = FileRequest::kRead;
  request.object = file;
  if (EncodeFileRequest(request, request_wire, sizeof(request_wire),
                        &request_length) != FileProtocolStatus::kOk ||
      service.Handle(32, request_wire, request_length, reply_wire,
                     sizeof(reply_wire), &reply_length) !=
          FileProtocolStatus::kOk ||
      DecodeFileReply(reply_wire, reply_length, &reply) !=
          FileProtocolStatus::kOk ||
      reply.request_id != request.request_id ||
      reply.status != FileStatus::kOk || reply.content_length != 5 ||
      reply.content[4] != 'o' ||
      DecodeFileRequest(request_wire, 2, &request) !=
          FileProtocolStatus::kMalformed) {
    return false;
  }
  return true;
}

bool RunFileSystemSmokeTest() {
  DictionaryFileSystem filesystem;
  filesystem.Initialize();
  FileId file = 0;
  if (filesystem.Create(2, "notes", 7, &file) != FileStatus::kOk ||
      filesystem.Create(2, "notes", 7, &file) != FileStatus::kAlreadyExists ||
      filesystem.Lookup(2, "notes", &file) != FileStatus::kOk) {
    return false;
  }
  const uint8_t content[] = {'o', 'o', 'o', 's'};
  if (filesystem.Write(file, 8, content, sizeof(content)) !=
          FileStatus::kPermissionDenied ||
      filesystem.Write(file, 7, content, sizeof(content)) != FileStatus::kOk) {
    return false;
  }
  uint32_t size = 0;
  uint8_t output[sizeof(content)]{};
  if (filesystem.Size(file, &size) != FileStatus::kOk || size != sizeof(content) ||
      filesystem.Read(file, 8, output, 2, &size) !=
          FileStatus::kBufferTooSmall ||
      size != sizeof(content) ||
      filesystem.Read(file, 8, output, sizeof(output), &size) != FileStatus::kOk ||
      size != sizeof(content) || output[3] != 's' ||
      filesystem.Read(file, 0, output, sizeof(output), &size) !=
          FileStatus::kPermissionDenied) {
    return false;
  }
  return true;
}

bool RunCompatibilityFileSystemSmokeTest() {
  ByteStringFileSystem filesystem;
  filesystem.Initialize();
  CompatibilityFileId file = 0;
  if (filesystem.Attach("legacy.bin", 11, &file) != CompatibilityStatus::kOk ||
      filesystem.Attach("legacy.bin", 11, &file) !=
          CompatibilityStatus::kAlreadyExists ||
      filesystem.Lookup("legacy.bin", &file) != CompatibilityStatus::kOk) {
    return false;
  }
  const uint8_t content[] = {0x00, 0xFF, 0x42};
  if (filesystem.Write(file, 12, content, sizeof(content)) !=
          CompatibilityStatus::kPermissionDenied ||
      filesystem.Write(file, 11, content, sizeof(content)) !=
          CompatibilityStatus::kOk) {
    return false;
  }
  uint8_t output[sizeof(content)]{};
  uint32_t length = 0;
  return filesystem.Size(file, &length) == CompatibilityStatus::kOk &&
         length == sizeof(content) &&
         filesystem.Read(file, 12, output, sizeof(output), &length) ==
             CompatibilityStatus::kOk &&
         length == sizeof(content) && output[1] == 0xFF &&
         filesystem.Read(file, 12, output, 2, &length) ==
             CompatibilityStatus::kBufferTooSmall;
}

bool RunVfsSmokeTest() {
  VirtualFileSystem vfs;
  vfs.Initialize();
  FolderId system = 0;
  FolderId services = 0;
  if (vfs.CreateFolder(vfs.Root(), "system", &system) != ServiceStatus::kOk ||
      vfs.CreateFolder(system, "services", &services) != ServiceStatus::kOk ||
      vfs.Mount("/system", 1) != ServiceStatus::kOk) {
    return false;
  }
  FileId file = 0;
  if (vfs.CreateFile("/system/services", "boot.log", 21, &file) !=
          FileStatus::kOk ||
      vfs.LookupFile("/system/services", "boot.log", &file) !=
          FileStatus::kOk) {
    return false;
  }
  const uint8_t content[] = {'o', 'n', 'l', 'i', 'n', 'e'};
  uint8_t output[sizeof(content)]{};
  uint32_t length = 0;
  return vfs.WriteFile(file, 21, content, sizeof(content)) == FileStatus::kOk &&
         vfs.ReadFile(file, 22, output, sizeof(output), &length) ==
             FileStatus::kOk &&
         length == sizeof(content) && output[5] == 'e';
}

bool RunBootInfoSmokeTest() {
  MultibootInfo valid_info{};
  valid_info.flags = kMultibootFlagMemoryInfo;
  valid_info.memory_upper_kib = 64 * 1024;

  if (ValidateBootInfoData(0, &valid_info) !=
      BootValidationStatus::kInvalidMagic) {
    return false;
  }
  if (ValidateBootInfoData(kMultibootBootloaderMagic, nullptr) !=
      BootValidationStatus::kMissingInfo) {
    return false;
  }

  MultibootInfo missing_memory_flag = valid_info;
  missing_memory_flag.flags = 0;
  if (ValidateBootInfoData(kMultibootBootloaderMagic, &missing_memory_flag) !=
      BootValidationStatus::kMissingMemoryInfo) {
    return false;
  }

  MultibootInfo malformed_memory = valid_info;
  malformed_memory.memory_upper_kib = 0;
  if (ValidateBootInfoData(kMultibootBootloaderMagic, &malformed_memory) !=
      BootValidationStatus::kMissingMemoryInfo) {
    return false;
  }

  return ValidateBootInfoData(kMultibootBootloaderMagic, &valid_info) ==
         BootValidationStatus::kOk;
}

bool RunBootServiceSmokeTest() {
  BootServiceManager manager;
  manager.Initialize();
  if (manager.Start(0, 10, 11) != ServiceStatus::kPermissionDenied ||
      manager.Start(1, 10, 11) != ServiceStatus::kOk) {
    return false;
  }
  ServiceId folder_service = 0;
  ServiceId filesystem_service = 0;
  ServiceId mounted = 0;
  return manager.LookupService("folder", &folder_service) == ServiceStatus::kOk &&
         manager.LookupService("native-fs", &filesystem_service) ==
             ServiceStatus::kOk &&
         manager.LookupMount("/system", &mounted) == ServiceStatus::kOk &&
         mounted == folder_service &&
         manager.LookupMount("/system/storage", &mounted) ==
             ServiceStatus::kOk &&
         mounted == filesystem_service &&
         manager.LookupMount("/missing", &mounted) == ServiceStatus::kNotFound;
}

bool RunProcessSmokeTest() {
  ProcessTable processes;
  processes.Initialize();
  Scheduler scheduler;
  scheduler.Initialize(&processes);

  ProcessId kernel_process = 0;
  ProcessId first_user = 0;
  ProcessId second_user = 0;
  if (processes.Create(processes.RootProcess(), Privilege::kKernel,
                       &kernel_process) != ProcessStatus::kOk ||
      processes.Create(processes.RootProcess(), Privilege::kUser, &first_user) !=
          ProcessStatus::kOk ||
      processes.Create(processes.RootProcess(), Privilege::kUser,
                       &second_user) != ProcessStatus::kOk) {
    return false;
  }
  ProcessId invalid_kernel_process = 0;
  if (processes.Create(first_user, Privilege::kKernel,
                       &invalid_kernel_process) !=
      ProcessStatus::kPrivilegeViolation) {
    return false;
  }

  const ObjectRecord object{first_user, processes.RootProcess(), Privilege::kUser};
  const FieldPolicy public_field{FieldVisibility::kPublic, false};
  const FieldPolicy private_field{FieldVisibility::kPrivate, false};
  const FieldPolicy immutable_field{FieldVisibility::kPublic, true};
  if (!CanReadField(object, second_user, Privilege::kUser, public_field) ||
      CanReadField(object, second_user, Privilege::kUser, private_field) ||
      !CanReadField(object, processes.RootProcess(), Privilege::kKernel,
                    private_field) ||
      CanWriteField(object, second_user, false, private_field) ||
      !CanWriteField(object, first_user, false, private_field) ||
      CanWriteField(object, processes.RootProcess(), true, immutable_field)) {
    return false;
  }

  if (scheduler.Enqueue(first_user) != ProcessStatus::kOk ||
      scheduler.Enqueue(second_user) != ProcessStatus::kOk) {
    return false;
  }
  const ProcessId scheduled_first = scheduler.ScheduleNext();
  if (scheduled_first == 0 ||
      processes.SetState(scheduled_first, ProcessState::kRunnable) !=
          ProcessStatus::kOk) {
    return false;
  }
  const ProcessId scheduled_second = scheduler.ScheduleNext();
  if (scheduled_second == 0 || scheduled_second == scheduled_first)
    return false;

  // Exited process teardown releases the address space, mappings, and slot.
  const uint64_t pages_before = AvailablePageCount();
  ProcessId temporary = 0;
  ProcessInfo temporary_info{};
  if (processes.Create(processes.RootProcess(), Privilege::kUser,
                       &temporary) != ProcessStatus::kOk ||
      !processes.Get(temporary, &temporary_info)) {
    return false;
  }
  const uint64_t page = AllocatePage();
  if (page == 0 ||
      MapPageInAddressSpace(temporary_info.address_space_root,
                            0x8000000000ULL, page,
                            kPageWritable | kPageUser) != MemoryStatus::kOk ||
      processes.SetState(temporary, ProcessState::kBlocked) !=
          ProcessStatus::kOk ||
      processes.SetState(temporary, ProcessState::kRunning) !=
          ProcessStatus::kInvalidState ||
      processes.SetState(temporary, ProcessState::kRunnable) !=
          ProcessStatus::kOk ||
      scheduler.Exit(temporary) != ProcessStatus::kOk ||
      processes.SetState(temporary, ProcessState::kRunnable) !=
          ProcessStatus::kInvalidState ||
      processes.Destroy(temporary) != ProcessStatus::kOk ||
      processes.Get(temporary, &temporary_info) ||
      processes.Destroy(processes.RootProcess()) !=
          ProcessStatus::kPrivilegeViolation ||
      AvailablePageCount() != pages_before) {
    return false;
  }
  return true;
}

[[noreturn]] void RunUserModeSmokeTest() {
  constexpr uint64_t kUserEntry = 0x8000000000ULL;
  constexpr uint64_t kFirstStackTop = 0x8000002000ULL;
  constexpr uint64_t kSecondStackTop = 0x8000004000ULL;
  constexpr uint64_t kSendBuffer = 0x8000006000ULL;
  constexpr uint64_t kReceiveBuffer = 0x8000007000ULL;
  g_processes.Initialize();
  g_scheduler.Initialize(&g_processes);
  ProcessId first_user = 0;
  ProcessId second_user = 0;
  if (g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &first_user) != ProcessStatus::kOk ||
      g_processes.Create(g_processes.RootProcess(), Privilege::kUser,
                         &second_user) != ProcessStatus::kOk) {
    Panic("user process creation failed");
  }

  g_endpoints.Initialize();
  EndpointId endpoint = 0;
  if (g_endpoints.Create(first_user, &endpoint) != MessageStatus::kOk ||
      endpoint != 0) {
    Panic("user endpoint creation failed");
  }

  // The first process waits on an empty endpoint, then polls and receives
  // after the second process sends. This exercises the scheduler wakeup path.
  uint8_t first_user_code[] = {
      0xB8, 0x05, 0x00, 0x00, 0x00,  // rax = wait
      0x31, 0xFF,                    // rdi = endpoint 0
      0xCD, 0x80,
      0xB8, 0x04, 0x00, 0x00, 0x00,  // rax = poll
      0x31, 0xFF,
      0xCD, 0x80,
      0xB8, 0x03, 0x00, 0x00, 0x00,  // rax = receive
      0x31, 0xFF,
      0x48, 0xBE,                    // rsi = receive buffer
      0, 0, 0, 0, 0, 0, 0, 0,
      0xCD, 0x80,
      0xB8, 0x06, 0x00, 0x00, 0x00,  // rax = close endpoint
      0x31, 0xFF,
      0xCD, 0x80,
      0xB8, 0x07, 0x00, 0x00, 0x00,  // rax = exit
      0xCD, 0x80,
      0xEB, 0xFE};
  uint8_t second_user_code[] = {
      0xB8, 0x02, 0x00, 0x00, 0x00,  // rax = send
      0x31, 0xFF,
      0x48, 0xBE,                    // rsi = send buffer
      0, 0, 0, 0, 0, 0, 0, 0,
      0xBA, 0x03, 0x00, 0x00, 0x00,  // rdx = message length
      0xCD, 0x80,
      0xB8, 0x01, 0x00, 0x00, 0x00,  // rax = yield
      0xCD, 0x80,
      0xEB, 0xFE};
  for (uint32_t index = 0; index < 8; ++index) {
    first_user_code[27 + index] =
        static_cast<uint8_t>(kReceiveBuffer >> (index * 8));
    second_user_code[9 + index] =
        static_cast<uint8_t>(kSendBuffer >> (index * 8));
  }
  const ProcessId processes[] = {first_user, second_user};
  const uint64_t stack_tops[] = {kFirstStackTop, kSecondStackTop};
  const uint8_t* user_codes[] = {first_user_code, second_user_code};
  const uint32_t user_code_sizes[] = {sizeof(first_user_code),
                                      sizeof(second_user_code)};
  for (uint32_t process_index = 0; process_index < 2; ++process_index) {
    ProcessInfo info{};
    if (!g_processes.Get(processes[process_index], &info))
      Panic("user process lookup failed");
    const uint64_t code_page = AllocatePage();
    const uint64_t stack_page = AllocatePage();
    const uint64_t send_page = AllocatePage();
    const uint64_t receive_page = AllocatePage();
    if (code_page == 0 || stack_page == 0 || send_page == 0 ||
        receive_page == 0)
      Panic("user process pages unavailable");
    reinterpret_cast<uint8_t*>(send_page)[0] = 0x10;
    reinterpret_cast<uint8_t*>(send_page)[1] = 0x20;
    reinterpret_cast<uint8_t*>(send_page)[2] = 0x30;
    for (uint32_t index = 0; index < user_code_sizes[process_index]; ++index)
      reinterpret_cast<uint8_t*>(code_page)[index] = user_codes[process_index][index];
    if (MapPageInAddressSpace(info.address_space_root, kUserEntry, code_page,
                              kPageWritable | kPageUser) != MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root,
                              stack_tops[process_index] - kPageSize,
                              stack_page, kPageWritable | kPageUser) !=
            MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root, kSendBuffer, send_page,
                              kPageWritable | kPageUser) != MemoryStatus::kOk ||
        MapPageInAddressSpace(info.address_space_root, kReceiveBuffer,
                              receive_page, kPageWritable | kPageUser) !=
            MemoryStatus::kOk) {
      Panic("user process mapping failed");
    }
    const ProcessInfo::UserContext context{
        kUserEntry, 0x23, 0x202, stack_tops[process_index], 0x2B, true};
    if (g_processes.SetUserContext(processes[process_index], context) !=
        ProcessStatus::kOk ||
        g_scheduler.Enqueue(processes[process_index]) != ProcessStatus::kOk) {
      Panic("user process scheduling failed");
    }
  }

  g_current_process = g_scheduler.ScheduleNext();
  ProcessInfo first_info{};
  if (g_current_process == 0 ||
      !g_processes.Get(g_current_process, &first_info)) {
    Panic("initial user process scheduling failed");
  }
  WriteSerialLine("OOOS: entering user-mode process");
  EnterUserMode(first_info.address_space_root, kUserEntry,
                first_info.user_context.rsp);
}

}  // namespace

bool UserRangeMapped(ProcessId process_id, uint64_t address, uint64_t length) {
  ProcessInfo info{};
  if (!g_processes.Get(process_id, &info)) return false;
  if (length == 0) return true;
  const uint64_t last = address + length - 1;
  if (last < address || last >= (1ULL << 47)) return false;
  for (uint64_t page = address & ~(kPageSize - 1); page <= last;
       page += kPageSize) {
    uint64_t physical = 0;
    uint64_t flags = 0;
    if (!TranslatePageInAddressSpace(info.address_space_root, page, &physical,
                                     &flags)) {
      return false;
    }
    if ((flags & kPageUser) == 0) {
      return false;
    }
    if (page > UINT64_MAX - kPageSize) break;
  }
  return true;
}

uint64_t MessageStatusValue(MessageStatus status) {
  return static_cast<uint64_t>(status);
}

void SaveUserContext(uint64_t* frame, ProcessId process_id) {
  const ProcessInfo::UserContext context{frame[0], frame[1], frame[2],
                                         frame[3], frame[4], true};
  if (g_processes.SetUserContext(process_id, context) != ProcessStatus::kOk ||
      g_processes.SetState(process_id, ProcessState::kRunnable) !=
          ProcessStatus::kOk) {
    Panic("unable to save user process context");
  }
}

void SwitchUserProcess(uint64_t* frame, ProcessId previous_process) {
  SaveUserContext(frame, previous_process);
  const ProcessId next_process = g_scheduler.ScheduleNext();
  ProcessInfo next_info{};
  ProcessInfo::UserContext next_context{};
  if (next_process == 0 || !g_processes.Get(next_process, &next_info) ||
      !g_processes.GetUserContext(next_process, &next_context)) {
    Panic("scheduler found no resumable process");
  }
  frame[0] = next_context.rip;
  frame[1] = next_context.cs;
  frame[2] = next_context.rflags;
  frame[3] = next_context.rsp;
  frame[4] = next_context.ss;
  g_current_process = next_process;
  ActivateAddressSpace(next_info.address_space_root);
  WriteSerialLine("OOOS: user syscall returned to process");
  WriteSerialLine("OOOS: user process context switched");
}

void BlockAndSwitchUserProcess(uint64_t* frame, ProcessId previous_process) {
  SaveUserContext(frame, previous_process);
  if (g_scheduler.Block(previous_process) != ProcessStatus::kOk)
    Panic("unable to block waiting user process");
  const ProcessId next_process = g_scheduler.ScheduleNext();
  ProcessInfo next_info{};
  ProcessInfo::UserContext next_context{};
  if (next_process == 0 || !g_processes.Get(next_process, &next_info) ||
      !g_processes.GetUserContext(next_process, &next_context)) {
    Panic("scheduler found no process after wait");
  }
  frame[0] = next_context.rip;
  frame[1] = next_context.cs;
  frame[2] = next_context.rflags;
  frame[3] = next_context.rsp;
  frame[4] = next_context.ss;
  g_current_process = next_process;
  ActivateAddressSpace(next_info.address_space_root);
  WriteSerialLine("OOOS: user process blocked in message wait");
}

void ExitUserProcess(uint64_t* frame, ProcessId process_id) {
  g_endpoints.CloseOwned(process_id);
  if (g_scheduler.Exit(process_id) != ProcessStatus::kOk)
    Panic("unable to exit user process");
  const ProcessId next_process = g_scheduler.ScheduleNext();
  ProcessInfo next_info{};
  ProcessInfo::UserContext next_context{};
  if (next_process == 0 || !g_processes.Get(next_process, &next_info) ||
      !g_processes.GetUserContext(next_process, &next_context)) {
    Panic("scheduler found no process after exit");
  }
  frame[0] = next_context.rip;
  frame[1] = next_context.cs;
  frame[2] = next_context.rflags;
  frame[3] = next_context.rsp;
  frame[4] = next_context.ss;
  g_current_process = next_process;
  ActivateAddressSpace(next_info.address_space_root);
  // Destroy the old address space only after switching away from it.
  if (g_processes.Destroy(process_id) != ProcessStatus::kOk)
    Panic("unable to destroy user process");
  WriteSerialLine("OOOS: user process exited");
}

extern "C" void SyscallDispatch(uint64_t* registers, uint64_t* frame) {
  if (registers == nullptr || frame == nullptr || (frame[1] & 3) != 3 ||
      g_current_process == 0) {
    Panic("invalid user syscall frame");
  }
  WriteSerialLine("OOOS: user syscall dispatched");
  // Push order in user_syscall_stub makes rax registers[14], rdi [8],
  // rsi registers[9], and rdx registers[12].
  const NativeSyscall call = static_cast<NativeSyscall>(registers[14]);
  const ProcessId caller = g_current_process;
  switch (call) {
    case NativeSyscall::kSend: {
      const uint64_t endpoint = registers[8];
      const uint64_t bytes = registers[9];
      const uint32_t length = static_cast<uint32_t>(registers[12]);
      const EndpointId target = static_cast<EndpointId>(endpoint);
      const MessageStatus status =
          UserRangeMapped(caller, bytes, length)
              ? g_endpoints.Send(target, caller,
                                 reinterpret_cast<const uint8_t*>(bytes), length)
              : MessageStatus::kPermissionDenied;
      registers[14] = MessageStatusValue(status);
      if (status == MessageStatus::kOk)
        WriteSerialLine("OOOS: native message send completed");
      if (status == MessageStatus::kOk) {
        ObjectId waiter = 0;
        if (g_endpoints.TakeWaiter(target, &waiter)) {
          if (g_scheduler.Wake(waiter) != ProcessStatus::kOk)
            Panic("unable to wake message waiter");
          WriteSerialLine("OOOS: native message waiter awakened");
        }
      }
      return;
    }
    case NativeSyscall::kReceive: {
      const uint64_t endpoint = registers[8];
      const uint64_t output = registers[9];
      if (!UserRangeMapped(caller, output, sizeof(Message))) {
        registers[14] = MessageStatusValue(MessageStatus::kPermissionDenied);
        return;
      }
      Message message{};
      const MessageStatus status = g_endpoints.Receive(
          static_cast<EndpointId>(endpoint), caller, &message);
      if (status == MessageStatus::kOk)
        *reinterpret_cast<Message*>(output) = message;
      registers[14] = MessageStatusValue(status);
      if (status == MessageStatus::kOk)
        WriteSerialLine("OOOS: native message receive completed");
      return;
    }
    case NativeSyscall::kPoll:
    case NativeSyscall::kWait: {
      bool ready = false;
      const EndpointId endpoint = static_cast<EndpointId>(registers[8]);
      const MessageStatus status = call == NativeSyscall::kPoll
                                       ? g_endpoints.Poll(endpoint, &ready)
                                       : g_endpoints.Wait(endpoint, caller, &ready);
      if (call == NativeSyscall::kWait && status == MessageStatus::kOk &&
          !ready) {
        BlockAndSwitchUserProcess(frame, caller);
        return;
      }
      registers[14] = status == MessageStatus::kOk && ready ? 1 : 0;
      if (status != MessageStatus::kOk)
        registers[14] = MessageStatusValue(status);
      if (call == NativeSyscall::kPoll)
        WriteSerialLine("OOOS: native message poll dispatched");
      return;
    }
    case NativeSyscall::kYield:
      SwitchUserProcess(frame, caller);
      return;
    case NativeSyscall::kClose:
      registers[14] = MessageStatusValue(
          g_endpoints.Close(static_cast<EndpointId>(registers[8]), caller));
      return;
    case NativeSyscall::kExit:
      ExitUserProcess(frame, caller);
      return;
  }
  registers[14] = MessageStatusValue(MessageStatus::kInvalidMessage);
}

extern "C" void TimerInterrupt(uint64_t* frame) {
  __asm__ volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0x20)),
                   "Nd"(static_cast<uint16_t>(0x20)));
  if (frame == nullptr || (frame[1] & 3) != 3 || g_current_process == 0) {
    return;
  }
  const ProcessId previous_process = g_current_process;
  const ProcessInfo::UserContext context{frame[0], frame[1], frame[2],
                                         frame[3], frame[4], true};
  if (g_processes.SetUserContext(previous_process, context) !=
          ProcessStatus::kOk ||
      g_processes.SetState(previous_process, ProcessState::kRunnable) !=
          ProcessStatus::kOk) {
    Panic("unable to save timer-preempted context");
  }
  const ProcessId next_process = g_scheduler.ScheduleNext();
  ProcessInfo next_info{};
  ProcessInfo::UserContext next_context{};
  if (next_process == 0 || !g_processes.Get(next_process, &next_info) ||
      !g_processes.GetUserContext(next_process, &next_context)) {
    Panic("timer found no resumable process");
  }
  frame[0] = next_context.rip;
  frame[1] = next_context.cs;
  frame[2] = next_context.rflags;
  frame[3] = next_context.rsp;
  frame[4] = next_context.ss;
  g_current_process = next_process;
  ActivateAddressSpace(next_info.address_space_root);
  static uint32_t preemption_count = 0;
  if (preemption_count++ < 2) {
    WriteSerialLine("OOOS: timer preempted user process");
  }
}

extern "C" void kmain(uint32_t multiboot_magic,
                       uint32_t multiboot_info_address) {
  InitializeSerial();
  const BootInfo boot_info =
      ValidateBootInfo(multiboot_magic, multiboot_info_address);

  WriteSerialLine("OOOS: C++20 kernel entry reached");
  WriteSerialLine("OOOS: Multiboot information validated");
  if ((boot_info.multiboot_info->flags & kMultibootFlagMemoryInfo) != 0) {
    WriteSerialLine("OOOS: conventional memory information available");
  }
  if (!RunBootInfoSmokeTest()) {
    Panic("boot information smoke test failed");
  }
  WriteSerialLine("OOOS: boot information smoke test passed");
  InitializeCpuTables();
  InitializeMemory(boot_info);
  WriteSerialLine("OOOS: physical memory allocator initialized");
  if (!InitializeKernelAllocator()) {
    Panic("kernel allocator initialization failed");
  }
  WriteSerialLine("OOOS: kernel allocator initialized");
  if (!RunMemorySmokeTest()) {
    Panic("memory mapping smoke test failed");
  }
  WriteSerialLine("OOOS: memory mapping smoke test passed");
  if (!RunAddressSpaceSmokeTest()) {
    Panic("address space teardown smoke test failed");
  }
  WriteSerialLine("OOOS: address space teardown smoke test passed");
  if (!RunCoreRuntimeSmokeTest()) {
    Panic("core runtime smoke test failed");
  }
  WriteSerialLine("OOOS: core runtime smoke test passed");
  if (!RunKernelAllocatorSmokeTest()) {
    Panic("kernel allocator smoke test failed");
  }
  WriteSerialLine("OOOS: kernel allocator smoke test passed");
  if (!RunMessageSmokeTest()) {
    Panic("message queue smoke test failed");
  }
  WriteSerialLine("OOOS: message queue smoke test passed");
  if (!RunSerializationSmokeTest()) {
    Panic("serialization smoke test failed");
  }
  WriteSerialLine("OOOS: serialization smoke test passed");
  if (!RunServiceSmokeTest()) {
    Panic("service and folder smoke test failed");
  }
  WriteSerialLine("OOOS: service and folder smoke test passed");
  WriteSerialLine("OOOS: folder protocol smoke test passed");
  if (!RunFolderServiceSmokeTest()) {
    Panic("folder service smoke test failed");
  }
  WriteSerialLine("OOOS: folder service smoke test passed");
  if (!RunFileServiceSmokeTest()) {
    Panic("file service smoke test failed");
  }
  WriteSerialLine("OOOS: file service smoke test passed");
  if (!RunFileSystemSmokeTest()) {
    Panic("dictionary filesystem smoke test failed");
  }
  WriteSerialLine("OOOS: dictionary filesystem smoke test passed");
  if (!RunCompatibilityFileSystemSmokeTest()) {
    Panic("compatibility filesystem smoke test failed");
  }
  WriteSerialLine("OOOS: compatibility filesystem smoke test passed");
  if (!RunVfsSmokeTest()) {
    Panic("VFS smoke test failed");
  }
  WriteSerialLine("OOOS: VFS smoke test passed");
  if (!RunBootServiceSmokeTest()) {
    Panic("boot service smoke test failed");
  }
  WriteSerialLine("OOOS: boot service smoke test passed");
  if (!RunProcessSmokeTest()) {
    Panic("process and object smoke test failed");
  }
  WriteSerialLine("OOOS: process and object smoke test passed");
  InitializeTimer();
  WriteSerialLine("OOOS: kernel online");
  RunUserModeSmokeTest();

  ClearVga();
  WriteVga("Object Oriented Operating System - 64-bit kernel online");
  Halt();
}

}  // namespace ooos
