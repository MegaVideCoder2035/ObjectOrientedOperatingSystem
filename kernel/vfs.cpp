#include "ooos/vfs.h"

namespace ooos {
namespace {

FileStatus DriverCreate(void* context, FolderId parent, const char* name,
                        ObjectId owner, FileId* file) {
  return static_cast<ErofsFileSystem*>(context)->Create(parent, name, owner,
                                                        file);
}

FileStatus DriverLookup(void* context, FolderId parent, const char* name,
                        FileId* file) {
  return static_cast<ErofsFileSystem*>(context)->Lookup(parent, name, file);
}

FileStatus DriverRead(void* context, FileId file, ObjectId requester,
                      uint32_t offset, uint8_t* output, uint32_t capacity,
                      uint32_t* length) {
  return static_cast<ErofsFileSystem*>(context)->Read(
      file, requester, offset, output, capacity, length);
}

FileStatus DriverWrite(void* context, FileId file, ObjectId requester,
                       uint32_t offset, const uint8_t* input,
                       uint32_t length) {
  return static_cast<ErofsFileSystem*>(context)->Write(
      file, requester, offset, input, length);
}

FileStatus DriverSize(void* context, FileId file, uint32_t* length) {
  return static_cast<ErofsFileSystem*>(context)->Size(file, length);
}

}  // namespace

void VirtualFileSystem::Initialize() {
  folders_.Initialize();
  mounts_.Initialize();
  erofs_image_ = ErofsImage{};
  erofs_.Initialize();
  driver_.Initialize(&erofs_, DriverCreate, DriverLookup, DriverRead,
                     DriverWrite, DriverSize);
}

ServiceStatus VirtualFileSystem::CreateFolder(FolderId parent, const char* name,
                                               FolderId* folder) {
  return folders_.Create(parent, name, folder);
}

ServiceStatus VirtualFileSystem::LookupChild(FolderId parent, const char* name,
                                              FolderId* folder) const {
  return folders_.Lookup(parent, name, folder);
}

ServiceStatus VirtualFileSystem::ResolvePath(FolderId start, const char* path,
                                              FolderId* folder,
                                              ServiceId* service) const {
  if (path == nullptr || path[0] == '\0' || folder == nullptr)
    return ServiceStatus::kInvalidName;
  uint32_t path_length = 0;
  while (path[path_length] != '\0') {
    if (path_length >= kMaximumFolderPath) return ServiceStatus::kInvalidName;
    ++path_length;
  }
  if (!folders_.IsValid(start)) return ServiceStatus::kNotFound;

  FolderId current = path[0] == '/' ? folders_.Root() : start;
  uint32_t index = 0;
  if (path[0] == '/') ++index;
  while (path[index] != '\0') {
    while (path[index] == '/') ++index;
    if (path[index] == '\0') break;
    const uint32_t component_start = index;
    while (path[index] != '\0' && path[index] != '/') ++index;
    const uint32_t component_length = index - component_start;
    if (component_length > kMaximumFolderName)
      return ServiceStatus::kInvalidName;

    if (component_length == 1 && path[component_start] == '.') {
      ServiceId mounted = 0;
      const ServiceStatus mount_status = mounts_.GetMount(current, &mounted);
      if (mount_status == ServiceStatus::kInvalidMount)
        return mount_status;
      continue;
    }
    if (component_length == 2 && path[component_start] == '.' &&
        path[component_start + 1] == '.') {
      FolderId parent = current;
      if (folders_.Parent(current, &parent) != ServiceStatus::kOk)
        return ServiceStatus::kNotFound;
      current = parent;
      continue;
    }

    ServiceId mounted = 0;
    const ServiceStatus mount_status = mounts_.GetMount(current, &mounted);
    if (mount_status == ServiceStatus::kInvalidMount) return mount_status;

    char component[kMaximumFolderName + 1]{};
    for (uint32_t position = 0; position < component_length; ++position)
      component[position] = path[component_start + position];
    FolderId next = 0;
    const ServiceStatus lookup = folders_.Lookup(current, component, &next);
    if (lookup != ServiceStatus::kOk) return lookup;
    current = next;
  }

  ServiceId final_mount = 0;
  const ServiceStatus final_status = mounts_.GetMount(current, &final_mount);
  if (final_status == ServiceStatus::kInvalidMount) return final_status;

  *folder = current;
  if (service != nullptr) {
    ServiceId mounted = 0;
    const ServiceStatus result = FolderService(current, &mounted);
    if (result == ServiceStatus::kOk) {
      *service = mounted;
    } else if (result == ServiceStatus::kNotFound) {
      *service = 0;
    } else {
      return result;
    }
  }
  return ServiceStatus::kOk;
}

ServiceStatus VirtualFileSystem::Mount(const char* path, ServiceId service) {
  FolderId folder = 0;
  const ServiceStatus status = LookupFolder(path, &folder);
  if (status != ServiceStatus::kOk) return status;
  return MountFolder(folder, service);
}

ServiceStatus VirtualFileSystem::MountFolder(FolderId folder,
                                              ServiceId service) {
  if (!folders_.IsValid(folder)) return ServiceStatus::kInvalidMount;
  return mounts_.Mount(folder, service, nullptr, 0, nullptr,
                       kFilesystemProtocolVersion1);
}

ServiceStatus VirtualFileSystem::MountFolder(
    FolderId folder, ServiceId filesystem_service, const uint8_t* parameters,
    uint32_t parameter_length, uint32_t* instance_id) {
  if (!folders_.IsValid(folder)) return ServiceStatus::kInvalidMount;
  return mounts_.Mount(folder, filesystem_service, parameters,
                       parameter_length, instance_id,
                       kFilesystemProtocolVersion1);
}

ServiceStatus VirtualFileSystem::MountErofs(FolderId folder,
                                             const uint8_t* image_data,
                                             uint32_t image_size,
                                             ServiceId service) {
  if (!folders_.IsValid(folder) || image_data == nullptr || image_size == 0 ||
      service == 0) {
    return ServiceStatus::kInvalidMount;
  }
  if (erofs_image_.IsInitialized()) return ServiceStatus::kAlreadyMounted;
  if (erofs_image_.Initialize(image_data, image_size) != ErofsStatus::kOk)
    return ServiceStatus::kInvalidMount;
  if (!erofs_.Mount(&erofs_image_, &folders_, folder)) {
    erofs_.Initialize();
    erofs_image_ = ErofsImage{};
    return ServiceStatus::kInvalidMount;
  }
  const ServiceStatus status = mounts_.Mount(
      folder, service, nullptr, 0, nullptr, kFilesystemProtocolVersion1);
  if (status != ServiceStatus::kOk) {
    erofs_.Initialize();
    erofs_image_ = ErofsImage{};
  }
  return status;
}

ServiceStatus VirtualFileSystem::MountedService(const char* path,
                                                 ServiceId* service) const {
  FolderId folder = 0;
  const ServiceStatus status = LookupFolder(path, &folder);
  if (status != ServiceStatus::kOk) return status;
  return mounts_.GetMount(folder, service);
}

ServiceStatus VirtualFileSystem::SetMountAvailable(ServiceId service,
                                                   bool available) {
  return mounts_.SetMountAvailable(service, available);
}

ServiceStatus VirtualFileSystem::RebindMount(ServiceId previous_service,
                                             ServiceId new_service) {
  return mounts_.RebindMount(previous_service, new_service);
}

ServiceStatus VirtualFileSystem::FolderService(FolderId folder,
                                                ServiceId* service) const {
  if (service == nullptr || !folders_.IsValid(folder))
    return ServiceStatus::kInvalidMount;
  FolderId current = folder;
  while (true) {
    ServiceId mounted = 0;
    const ServiceStatus status = mounts_.GetMount(current, &mounted);
    if (status == ServiceStatus::kOk) {
      *service = mounted;
      return ServiceStatus::kOk;
    }
    if (status == ServiceStatus::kInvalidMount) return status;
    FolderId parent = current;
    if (folders_.Parent(current, &parent) != ServiceStatus::kOk ||
        parent == current) {
      return ServiceStatus::kNotFound;
    }
    current = parent;
  }
}

FileStatus VirtualFileSystem::CreateFileAt(FolderId folder, const char* name,
                                           ObjectId owner, FileId* file) {
  if (!folders_.IsValid(folder)) return FileStatus::kNotFound;
  return driver_.Create(folder, name, owner, file);
}

FileStatus VirtualFileSystem::LookupFileAt(FolderId folder, const char* name,
                                           FileId* file) const {
  if (!folders_.IsValid(folder)) return FileStatus::kNotFound;
  return driver_.Lookup(folder, name, file);
}

FileStatus VirtualFileSystem::CreateFile(const char* folder_path,
                                         const char* name, ObjectId owner,
                                         FileId* file) {
  FolderId folder = 0;
  if (LookupFolder(folder_path, &folder) != ServiceStatus::kOk)
    return FileStatus::kNotFound;
  return CreateFileAt(folder, name, owner, file);
}

FileStatus VirtualFileSystem::LookupFile(const char* folder_path,
                                         const char* name, FileId* file) const {
  FolderId folder = 0;
  if (LookupFolder(folder_path, &folder) != ServiceStatus::kOk)
    return FileStatus::kNotFound;
  return LookupFileAt(folder, name, file);
}

FileStatus VirtualFileSystem::ReadFile(FileId file, ObjectId requester,
                                       uint32_t offset, uint8_t* output,
                                       uint32_t capacity,
                                       uint32_t* length) const {
  return driver_.Read(file, requester, offset, output, capacity, length);
}

FileStatus VirtualFileSystem::WriteFile(FileId file, ObjectId requester,
                                        uint32_t offset,
                                        const uint8_t* input,
                                        uint32_t length) {
  return driver_.Write(file, requester, offset, input, length);
}

FileStatus VirtualFileSystem::FileSize(FileId file, uint32_t* length) const {
  return driver_.Size(file, length);
}

}  // namespace ooos
