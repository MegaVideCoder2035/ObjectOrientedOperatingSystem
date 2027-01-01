#include "ooos/mount_table.h"

#include "ooos/filesystem_v2_protocol.h"

namespace ooos {
namespace {

struct MountBlockRange {
  uint64_t first;
  uint64_t count;
};

uint64_t ReadLittleEndianU64(const uint8_t* bytes) {
  uint64_t value = 0;
  for (uint32_t index = 0; index < sizeof(value); ++index)
    value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
  return value;
}

bool DecodeMountBlockRange(const uint8_t* parameters, uint32_t length,
                           MountBlockRange* range) {
  if (parameters == nullptr || range == nullptr ||
      length != module::kOofsV2MountParameterBytes) {
    return false;
  }
  constexpr uint32_t kRangeStartOffset = sizeof(uint32_t);
  constexpr uint32_t kRangeCountOffset = kRangeStartOffset + sizeof(uint64_t);
  range->first = ReadLittleEndianU64(parameters + kRangeStartOffset);
  range->count = ReadLittleEndianU64(parameters + kRangeCountOffset);
  return range->count != 0 && range->count <= UINT64_MAX - range->first;
}

}  // namespace

void MountTable::Initialize() {
  for (uint32_t index = 0; index < FolderTree::kMaximumFolders; ++index) {
    entries_[index] = Entry{};
  }
  count_ = 0;
  next_instance_id_ = 1;
}

ServiceStatus MountTable::Mount(FolderId folder, ServiceId service,
                                const uint8_t* parameters,
                                uint32_t parameter_length,
                                uint32_t* instance_id,
                                uint16_t protocol_version,
                                uint64_t device_identity) {
  if (folder == 0 || folder > FolderTree::kMaximumFolders || service == 0 ||
      (protocol_version != 1 && protocol_version != 2) ||
      parameter_length > kMaximumMountParameterBytes ||
      (parameter_length != 0 && parameters == nullptr) ||
      count_ >= FolderTree::kMaximumFolders || next_instance_id_ == 0) {
    return ServiceStatus::kInvalidMount;
  }
  MountBlockRange requested_range{};
  if (protocol_version == kFilesystemProtocolVersion2 &&
      (device_identity == 0 ||
       !DecodeMountBlockRange(parameters, parameter_length, &requested_range))) {
    return ServiceStatus::kInvalidMount;
  }
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].folder == folder)
      return ServiceStatus::kAlreadyMounted;
    if (protocol_version != kFilesystemProtocolVersion2 ||
        entries_[index].protocol_version != kFilesystemProtocolVersion2 ||
        entries_[index].device_identity != device_identity) {
      continue;
    }
    MountBlockRange mounted_range{};
    if (!DecodeMountBlockRange(entries_[index].parameters,
                               entries_[index].parameter_length,
                               &mounted_range)) {
      return ServiceStatus::kInvalidMount;
    }
    const uint64_t requested_end = requested_range.first + requested_range.count;
    const uint64_t mounted_end = mounted_range.first + mounted_range.count;
    if (requested_range.first < mounted_end &&
        mounted_range.first < requested_end) {
      return ServiceStatus::kInvalidMount;
    }
  }
  Entry& entry = entries_[count_];
  entry = Entry{};
  entry.folder = folder;
  entry.service = service;
  entry.protocol_version = protocol_version;
  entry.instance_id = next_instance_id_++;
  entry.device_identity = device_identity;
  entry.parameter_length = parameter_length;
  for (uint32_t index = 0; index < parameter_length; ++index)
    entry.parameters[index] = parameters[index];
  entry.available = true;
  ++count_;
  if (instance_id != nullptr) *instance_id = entry.instance_id;
  return ServiceStatus::kOk;
}

ServiceStatus MountTable::GetMount(FolderId folder, ServiceId* service) const {
  if (service == nullptr) return ServiceStatus::kInvalidMount;
  MountInfo info{};
  const ServiceStatus status = GetMountInfo(folder, &info);
  if (status != ServiceStatus::kOk) return status;
  *service = info.filesystem_service;
  return ServiceStatus::kOk;
}

ServiceStatus MountTable::GetMountInfo(FolderId folder,
                                       MountInfo* info) const {
  if (info == nullptr || folder == 0 || folder > FolderTree::kMaximumFolders)
    return ServiceStatus::kInvalidMount;
  *info = MountInfo{};
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].folder == folder) {
      if (!entries_[index].available) return ServiceStatus::kInvalidMount;
      info->folder = entries_[index].folder;
      info->filesystem_service = entries_[index].service;
      info->protocol_version = entries_[index].protocol_version;
      info->instance_id = entries_[index].instance_id;
      info->device_identity = entries_[index].device_identity;
      info->parameter_length = entries_[index].parameter_length;
      for (uint32_t parameter = 0;
           parameter < entries_[index].parameter_length; ++parameter) {
        info->parameters[parameter] = entries_[index].parameters[parameter];
      }
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus MountTable::Unmount(FolderId folder) {
  if (folder == 0 || folder > FolderTree::kMaximumFolders)
    return ServiceStatus::kInvalidMount;
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].folder == folder) {
      for (uint32_t move = index + 1; move < count_; ++move)
        entries_[move - 1] = entries_[move];
      --count_;
      entries_[count_] = Entry{};
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus MountTable::SetMountAvailable(ServiceId service,
                                            bool available) {
  if (service == 0) return ServiceStatus::kInvalidMount;
  bool found = false;
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].service == service) {
      entries_[index].available = available;
      found = true;
    }
  }
  return found ? ServiceStatus::kOk : ServiceStatus::kNotFound;
}

ServiceStatus MountTable::SetBlockServiceAvailable(ServiceId block_service,
                                                   bool available) {
  if (block_service == 0) return ServiceStatus::kInvalidMount;
  bool found = false;
  for (uint32_t index = 0; index < count_; ++index) {
    Entry& entry = entries_[index];
    if (entry.protocol_version != kFilesystemProtocolVersion2 ||
        entry.parameter_length < 4) {
      continue;
    }
    const uint32_t endpoint = static_cast<uint32_t>(entry.parameters[0]) |
                              (static_cast<uint32_t>(entry.parameters[1]) << 8) |
                              (static_cast<uint32_t>(entry.parameters[2]) << 16) |
                              (static_cast<uint32_t>(entry.parameters[3]) << 24);
    if (endpoint == block_service) {
      entry.available = available;
      found = true;
    }
  }
  return found ? ServiceStatus::kOk : ServiceStatus::kNotFound;
}

ServiceStatus MountTable::RebindMount(ServiceId previous_service,
                                      ServiceId new_service) {
  if (previous_service == 0 || new_service == 0)
    return ServiceStatus::kInvalidMount;
  bool found = false;
  for (uint32_t index = 0; index < count_; ++index) {
    if (entries_[index].service == previous_service) {
      entries_[index].service = new_service;
      found = true;
    }
  }
  return found ? ServiceStatus::kOk : ServiceStatus::kNotFound;
}

}  // namespace ooos
