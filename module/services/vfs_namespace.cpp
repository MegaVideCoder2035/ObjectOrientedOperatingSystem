#include "ooos/vfs_namespace.h"

namespace ooos {
namespace {

bool ValidName(const char* name, uint32_t maximum) {
  if (name == nullptr || name[0] == '\0') return false;
  if (name[0] == '.' &&
      (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
    return false;
  }
  for (uint32_t index = 0; index < maximum; ++index) {
    const unsigned char character = static_cast<unsigned char>(name[index]);
    if (character == '\0') return true;
    if (character == '/' || character == '\\' || character < 0x20 ||
        character == 0x7F) {
      return false;
    }
  }
  return false;
}

bool SameName(const char* left, const char* right) {
  for (uint32_t index = 0;; ++index) {
    if (left[index] != right[index]) return false;
    if (left[index] == '\0') return true;
  }
}

void CopyName(char* destination, const char* source, uint32_t maximum) {
  uint32_t index = 0;
  for (; index < maximum && source[index] != '\0'; ++index)
    destination[index] = source[index];
  destination[index] = '\0';
}

}  // namespace

void FolderTree::Initialize() {
  for (uint32_t index = 0; index < kMaximumFolders; ++index) {
    folders_[index].occupied = false;
    folders_[index].id = 0;
    folders_[index].parent = 0;
    for (uint32_t child = 0; child < kMaximumChildren; ++child) {
      folders_[index].children[child].occupied = false;
      folders_[index].children[child].id = 0;
      folders_[index].children[child].name[0] = '\0';
    }
  }
  folders_[0].occupied = true;
  folders_[0].id = 1;
  folders_[0].parent = 1;
  next_id_ = 2;
}

bool FolderTree::IsValid(FolderId folder) const {
  return folder >= 1 && folder <= kMaximumFolders &&
         folders_[folder - 1].occupied;
}

ServiceStatus FolderTree::Create(FolderId parent, const char* name,
                                 FolderId* folder) {
  if (!ValidName(name, kMaximumFolderName + 1) || folder == nullptr)
    return ServiceStatus::kInvalidName;
  if (!IsValid(parent)) return ServiceStatus::kNotFound;
  Folder& target = folders_[parent - 1];
  for (uint32_t index = 0; index < kMaximumChildren; ++index) {
    if (target.children[index].occupied &&
        SameName(target.children[index].name, name))
      return ServiceStatus::kAlreadyRegistered;
  }
  if (next_id_ > kMaximumFolders) return ServiceStatus::kTableFull;
  uint32_t child_slot = kMaximumChildren;
  for (uint32_t index = 0; index < kMaximumChildren; ++index) {
    if (!target.children[index].occupied) {
      child_slot = index;
      break;
    }
  }
  if (child_slot == kMaximumChildren) return ServiceStatus::kTableFull;
  const FolderId id = next_id_++;
  Folder& created = folders_[id - 1];
  created.occupied = true;
  created.id = id;
  created.parent = parent;
  target.children[child_slot].occupied = true;
  target.children[child_slot].id = id;
  CopyName(target.children[child_slot].name, name, kMaximumFolderName);
  *folder = id;
  return ServiceStatus::kOk;
}

ServiceStatus FolderTree::Move(FolderId folder, FolderId destination_parent,
                               const char* name) {
  if (!ValidName(name, kMaximumFolderName + 1))
    return ServiceStatus::kInvalidName;
  if (!IsValid(folder) || !IsValid(destination_parent))
    return ServiceStatus::kNotFound;
  if (folder == Root()) return ServiceStatus::kPermissionDenied;

  FolderId ancestor = destination_parent;
  bool reached_root = false;
  for (uint32_t depth = 0; depth < kMaximumFolders; ++depth) {
    if (ancestor == folder) return ServiceStatus::kPermissionDenied;
    FolderId parent = 0;
    if (!IsValid(ancestor) || Parent(ancestor, &parent) != ServiceStatus::kOk)
      return ServiceStatus::kNotFound;
    if (parent == ancestor) {
      reached_root = true;
      break;
    }
    ancestor = parent;
  }
  if (!reached_root) return ServiceStatus::kNotFound;

  Folder& source = folders_[folder - 1];
  if (!IsValid(source.parent)) return ServiceStatus::kNotFound;
  Folder& old_parent = folders_[source.parent - 1];
  uint32_t old_slot = kMaximumChildren;
  for (uint32_t index = 0; index < kMaximumChildren; ++index) {
    if (old_parent.children[index].occupied &&
        old_parent.children[index].id == folder) {
      old_slot = index;
      break;
    }
  }
  if (old_slot == kMaximumChildren) return ServiceStatus::kNotFound;

  Folder& target = folders_[destination_parent - 1];
  for (uint32_t index = 0; index < kMaximumChildren; ++index) {
    const Child& child = target.children[index];
    if (child.occupied && child.id != folder && SameName(child.name, name))
      return ServiceStatus::kAlreadyRegistered;
  }
  uint32_t target_slot = old_slot;
  if (source.parent != destination_parent) {
    target_slot = kMaximumChildren;
    for (uint32_t index = 0; index < kMaximumChildren; ++index) {
      if (!target.children[index].occupied) {
        target_slot = index;
        break;
      }
    }
    if (target_slot == kMaximumChildren) return ServiceStatus::kTableFull;
    old_parent.children[old_slot] = Child{};
  }

  Child& entry = target.children[target_slot];
  entry.occupied = true;
  entry.id = folder;
  CopyName(entry.name, name, kMaximumFolderName);
  source.parent = destination_parent;
  return ServiceStatus::kOk;
}

ServiceStatus FolderTree::Remove(FolderId folder) {
  if (!IsValid(folder)) return ServiceStatus::kNotFound;
  if (folder == Root()) return ServiceStatus::kPermissionDenied;
  Folder& target = folders_[folder - 1];
  for (const Child& child : target.children) {
    if (child.occupied) return ServiceStatus::kDirectoryNotEmpty;
  }
  if (!IsValid(target.parent)) return ServiceStatus::kNotFound;
  Folder& parent = folders_[target.parent - 1];
  for (Child& child : parent.children) {
    if (child.occupied && child.id == folder) {
      child = Child{};
      target = Folder{};
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus FolderTree::Lookup(FolderId parent, const char* name,
                                  FolderId* folder) const {
  if (!ValidName(name, kMaximumFolderName + 1) || folder == nullptr)
    return ServiceStatus::kInvalidName;
  if (!IsValid(parent)) return ServiceStatus::kNotFound;
  const Folder& source = folders_[parent - 1];
  for (uint32_t index = 0; index < kMaximumChildren; ++index) {
    if (source.children[index].occupied &&
        SameName(source.children[index].name, name)) {
      *folder = source.children[index].id;
      return ServiceStatus::kOk;
    }
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus FolderTree::ChildAt(FolderId parent, uint32_t index,
                                  FolderId* folder, char* name,
                                  uint32_t name_capacity,
                                  uint32_t* name_length) const {
  if (!IsValid(parent) || folder == nullptr || name == nullptr ||
      name_length == nullptr || name_capacity == 0) {
    return ServiceStatus::kNotFound;
  }
  const Folder& source = folders_[parent - 1];
  uint32_t current = 0;
  for (uint32_t slot = 0; slot < kMaximumChildren; ++slot) {
    if (!source.children[slot].occupied) continue;
    if (current++ != index) continue;
    uint32_t length = 0;
    while (source.children[slot].name[length] != '\0') ++length;
    if (name_capacity <= length) return ServiceStatus::kTableFull;
    *folder = source.children[slot].id;
    *name_length = length;
    for (uint32_t offset = 0; offset < length; ++offset)
      name[offset] = source.children[slot].name[offset];
    name[length] = '\0';
    return ServiceStatus::kOk;
  }
  return ServiceStatus::kNotFound;
}

ServiceStatus FolderTree::Parent(FolderId folder, FolderId* parent) const {
  if (!IsValid(folder) || parent == nullptr)
    return ServiceStatus::kNotFound;
  *parent = folders_[folder - 1].parent;
  return ServiceStatus::kOk;
}

ServiceStatus FolderTree::RelativePath(FolderId ancestor, FolderId folder,
                                       char* output, uint32_t capacity,
                                       uint32_t* length) const {
  if (!IsValid(ancestor) || !IsValid(folder) || output == nullptr ||
      length == nullptr || capacity == 0) {
    return ServiceStatus::kNotFound;
  }
  char components[kMaximumFolders][kMaximumFolderName + 1]{};
  uint32_t component_count = 0;
  FolderId current = folder;
  while (current != ancestor) {
    if (component_count >= kMaximumFolders) return ServiceStatus::kNotFound;
    const Folder& child = folders_[current - 1];
    const FolderId parent_id = child.parent;
    if (!IsValid(parent_id) || parent_id == current)
      return ServiceStatus::kNotFound;
    const Folder& parent = folders_[parent_id - 1];
    bool found = false;
    for (uint32_t index = 0; index < kMaximumChildren; ++index) {
      if (parent.children[index].occupied &&
          parent.children[index].id == current) {
        CopyName(components[component_count], parent.children[index].name,
                 kMaximumFolderName);
        found = true;
        break;
      }
    }
    if (!found) return ServiceStatus::kNotFound;
    ++component_count;
    current = parent_id;
  }

  uint32_t required = 1;
  for (uint32_t index = 0; index < component_count; ++index) {
    const char* component = components[index];
    uint32_t component_length = 0;
    while (component[component_length] != '\0') ++component_length;
    required += component_length + (index == 0 ? 0 : 1);
  }
  if (capacity < required) return ServiceStatus::kTableFull;
  uint32_t cursor = 0;
  for (uint32_t index = component_count; index > 0; --index) {
    if (cursor != 0) output[cursor++] = '/';
    const char* component = components[index - 1];
    for (uint32_t offset = 0; component[offset] != '\0'; ++offset)
      output[cursor++] = component[offset];
  }
  output[cursor] = '\0';
  *length = cursor;
  return ServiceStatus::kOk;
}

}  // namespace ooos
