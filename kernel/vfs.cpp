#include "ooos/vfs.h"

namespace ooos {

void VirtualFileSystem::Initialize() {
  folders_.Initialize();
  files_.Initialize();
}

ServiceStatus VirtualFileSystem::CreateFolder(FolderId parent, const char* name,
                                               FolderId* folder) {
  return folders_.Create(parent, name, folder);
}

ServiceStatus VirtualFileSystem::LookupChild(FolderId parent, const char* name,
                                              FolderId* folder) const {
  return folders_.Lookup(parent, name, folder);
}

ServiceStatus VirtualFileSystem::LookupFolder(const char* path,
                                              FolderId* folder) const {
  return folders_.LookupPath(folders_.Root(), path, folder);
}

ServiceStatus VirtualFileSystem::Mount(const char* path, ServiceId service) {
  FolderId folder = 0;
  const ServiceStatus status = LookupFolder(path, &folder);
  if (status != ServiceStatus::kOk) return status;
  return folders_.Mount(folder, service);
}

ServiceStatus VirtualFileSystem::MountFolder(FolderId folder,
                                              ServiceId service) {
  return folders_.Mount(folder, service);
}

ServiceStatus VirtualFileSystem::MountedService(const char* path,
                                                 ServiceId* service) const {
  FolderId folder = 0;
  const ServiceStatus status = LookupFolder(path, &folder);
  if (status != ServiceStatus::kOk) return status;
  return folders_.GetMount(folder, service);
}

FileStatus VirtualFileSystem::CreateFile(const char* folder_path,
                                         const char* name, ObjectId owner,
                                         FileId* file) {
  FolderId folder = 0;
  if (LookupFolder(folder_path, &folder) != ServiceStatus::kOk)
    return FileStatus::kNotFound;
  return files_.Create(folder, name, owner, file);
}

FileStatus VirtualFileSystem::LookupFile(const char* folder_path,
                                         const char* name, FileId* file) const {
  FolderId folder = 0;
  if (LookupFolder(folder_path, &folder) != ServiceStatus::kOk)
    return FileStatus::kNotFound;
  return files_.Lookup(folder, name, file);
}

FileStatus VirtualFileSystem::ReadFile(FileId file, ObjectId requester,
                                       uint8_t* output, uint32_t capacity,
                                       uint32_t* length) const {
  return files_.Read(file, requester, output, capacity, length);
}

FileStatus VirtualFileSystem::WriteFile(FileId file, ObjectId requester,
                                        const uint8_t* input, uint32_t length) {
  return files_.Write(file, requester, input, length);
}

}  // namespace ooos
