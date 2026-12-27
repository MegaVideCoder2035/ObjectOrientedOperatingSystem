#ifndef OOOS_USERSPACE_FILE_DESCRIPTOR_H_
#define OOOS_USERSPACE_FILE_DESCRIPTOR_H_

#include <stdint.h>

namespace ooos::userspace {

void InitializeFileDescriptors(uint32_t discovery_endpoint);

}  // namespace ooos::userspace

#endif  // OOOS_USERSPACE_FILE_DESCRIPTOR_H_
