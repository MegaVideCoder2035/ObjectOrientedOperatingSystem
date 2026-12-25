#ifndef OOOS_KERNEL_VIRTIO_QUEUE_H_
#define OOOS_KERNEL_VIRTIO_QUEUE_H_

#include <stdint.h>

#include "ooos/object.h"

namespace ooos {

struct VirtioQueueAddresses {
  uint64_t descriptors;
  uint64_t available;
  uint64_t used;
};

enum class VirtioQueueStatus : uint8_t {
  kOk,
  kInvalidArgument,
  kInvalidQueue,
  kInvalidSize,
  kMisaligned,
  kOverlappingRanges,
  kDmaRangeDenied,
};

using VirtioDmaRangeCheck = bool (*)(void* context, ObjectId process,
                                     uint32_t capability_id, uint64_t iova,
                                     uint64_t length);

// Validates one split virtqueue before the device's queue_enable register is
// written. Every ring range must be contained in DMA pages assigned to the
// process and device capability.
VirtioQueueStatus ValidateVirtioQueue(
    ObjectId process, uint32_t capability_id, uint16_t queue_index,
    uint16_t queue_count, uint16_t queue_size, uint16_t maximum_queue_size,
    const VirtioQueueAddresses& addresses, VirtioDmaRangeCheck range_check,
    void* context);

}  // namespace ooos

#endif  // OOOS_KERNEL_VIRTIO_QUEUE_H_
