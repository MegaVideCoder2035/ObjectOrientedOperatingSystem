#ifndef OOOS_USERSPACE_FILE_DESCRIPTOR_H_
#define OOOS_USERSPACE_FILE_DESCRIPTOR_H_

#include <stdint.h>

namespace ooos::userspace {

enum class ObjectSaveOutcome : uint8_t {
  kCommitted = 1,
  kAborted = 2,
};

void InitializeFileDescriptors(uint32_t discovery_endpoint);
bool ResolveDirectoryPath(const char* path, uint32_t* folder_id);
int RemovePath(const char* path, bool require_directory,
               bool require_file);
int SetObjectPermissions(int descriptor, const uint8_t* encoded_value,
                         uint16_t encoded_value_length);
// Sends one VFS v5 range write with the caller's revision, without refreshing
// it. Returns -1 with EAGAIN when another writer has advanced the object.
int WriteObjectRangeAtRevision(int descriptor, const void* bytes,
                               uint32_t length, uint64_t offset,
                               uint64_t expected_revision);
bool ListDirectoryPage(uint32_t folder_id, uint64_t cursor,
                       uint16_t maximum_entries, uint8_t* result,
                       uint32_t result_capacity, uint32_t* result_length);
bool CloseDirectoryList(uint64_t cursor);
bool BeginObjectTransaction(uint32_t folder_id, const uint8_t save_id[16],
                            uint64_t* token);
bool QueryObjectSave(uint32_t folder_id, const uint8_t save_id[16],
                     uint8_t fingerprint[16], ObjectSaveOutcome* outcome);
bool CommitObjectTransaction(uint64_t token);
bool AbortObjectTransaction(uint64_t token);

}  // namespace ooos::userspace

#endif  // OOOS_USERSPACE_FILE_DESCRIPTOR_H_
