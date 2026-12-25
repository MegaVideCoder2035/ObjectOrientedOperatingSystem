#include "ooos/virtio_queue.h"

namespace ooos {
namespace {

constexpr uint16_t kMaximumQueueSize = 256;

bool PowerOfTwo(uint16_t value) {
  return value != 0 && (value & (value - 1)) == 0;
}

bool Overlaps(uint64_t first, uint64_t first_length, uint64_t second,
              uint64_t second_length) {
  return first < second + second_length && second < first + first_length;
}

}  // namespace

VirtioQueueStatus ValidateVirtioQueue(
    ObjectId process, uint32_t capability_id, uint16_t queue_index,
    uint16_t queue_count, uint16_t queue_size, uint16_t maximum_queue_size,
    const VirtioQueueAddresses& addresses, VirtioDmaRangeCheck range_check,
    void* context) {
  if (process == 0 || capability_id == 0 ||
      range_check == nullptr) {
    return VirtioQueueStatus::kInvalidArgument;
  }
  if (queue_count == 0 || queue_index >= queue_count) {
    return VirtioQueueStatus::kInvalidQueue;
  }
  if (!PowerOfTwo(queue_size) || queue_size > maximum_queue_size ||
      queue_size > kMaximumQueueSize) {
    return VirtioQueueStatus::kInvalidSize;
  }
  if ((addresses.descriptors & 15u) != 0 || (addresses.available & 1u) != 0 ||
      (addresses.used & 3u) != 0) {
    return VirtioQueueStatus::kMisaligned;
  }

  const uint64_t descriptor_bytes = static_cast<uint64_t>(queue_size) * 16;
  const uint64_t available_bytes = 6 + static_cast<uint64_t>(queue_size) * 2;
  const uint64_t used_bytes = 6 + static_cast<uint64_t>(queue_size) * 8;
  if (addresses.descriptors > UINT64_MAX - descriptor_bytes ||
      addresses.available > UINT64_MAX - available_bytes ||
      addresses.used > UINT64_MAX - used_bytes) {
    return VirtioQueueStatus::kDmaRangeDenied;
  }
  if (Overlaps(addresses.descriptors, descriptor_bytes, addresses.available,
               available_bytes) ||
      Overlaps(addresses.descriptors, descriptor_bytes, addresses.used,
               used_bytes) ||
      Overlaps(addresses.available, available_bytes, addresses.used,
               used_bytes)) {
    return VirtioQueueStatus::kOverlappingRanges;
  }
  if (!range_check(context, process, capability_id, addresses.descriptors,
                   descriptor_bytes) ||
      !range_check(context, process, capability_id, addresses.available,
                   available_bytes) ||
      !range_check(context, process, capability_id, addresses.used,
                   used_bytes)) {
    return VirtioQueueStatus::kDmaRangeDenied;
  }
  return VirtioQueueStatus::kOk;
}

}  // namespace ooos
