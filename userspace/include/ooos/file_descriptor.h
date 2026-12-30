#ifndef OOOS_USERSPACE_FILE_DESCRIPTOR_H_
#define OOOS_USERSPACE_FILE_DESCRIPTOR_H_

#include <stdint.h>

namespace ooos::userspace {

void InitializeFileDescriptors(uint32_t discovery_endpoint);
bool ResolveDirectoryPath(const char* path, uint32_t* folder_id);
int RemovePath(const char* path, bool require_directory,
               bool require_file);
bool ListDirectoryPage(uint32_t folder_id, uint64_t cursor,
                       uint16_t maximum_entries, uint8_t* result,
                       uint32_t result_capacity, uint32_t* result_length);
bool CloseDirectoryList(uint64_t cursor);

}  // namespace ooos::userspace

#endif  // OOOS_USERSPACE_FILE_DESCRIPTOR_H_
