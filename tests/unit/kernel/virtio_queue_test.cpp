#include "ooos/virtio_queue.h"

#include "test_harness.h"

namespace {

using ooos::ObjectId;
using ooos::VirtioQueueAddresses;
using ooos::VirtioQueueStatus;

struct DmaFixture {
  ObjectId owner = 0x100;
  uint32_t capability = 7;
  uint64_t pages[3] = {0x200000, 0x201000, 0x202000};
  bool deny_used = false;
  uint32_t checks = 0;
};

bool OwnsRange(void* context, ObjectId process, uint32_t capability,
               uint64_t iova, uint64_t length) {
  auto* fixture = static_cast<DmaFixture*>(context);
  ++fixture->checks;
  if (process != fixture->owner || capability != fixture->capability ||
      length == 0) {
    return false;
  }
  if (fixture->deny_used && iova == fixture->pages[2]) return false;
  for (uint64_t page : fixture->pages) {
    if (iova >= page && iova - page < 4096 &&
        length <= 4096 - (iova - page)) {
      return true;
    }
  }
  return false;
}

int AcceptsOwnedSplitQueue() {
  DmaFixture fixture{};
  const VirtioQueueAddresses addresses{fixture.pages[0], fixture.pages[1],
                                        fixture.pages[2]};
  OOOS_CHECK(ooos::ValidateVirtioQueue(
                 fixture.owner, fixture.capability, 0, 1, 256, 256,
                 addresses, OwnsRange, &fixture) == VirtioQueueStatus::kOk);
  OOOS_CHECK(fixture.checks == 3);
  return 0;
}

int RejectsInvalidQueueAndSize() {
  DmaFixture fixture{};
  const VirtioQueueAddresses addresses{fixture.pages[0], fixture.pages[1],
                                        fixture.pages[2]};
  OOOS_CHECK(ooos::ValidateVirtioQueue(
                 fixture.owner, fixture.capability, 1, 1, 16, 128,
                 addresses, OwnsRange, &fixture) ==
             VirtioQueueStatus::kInvalidQueue);
  OOOS_CHECK(ooos::ValidateVirtioQueue(
                 fixture.owner, fixture.capability, 0, 1, 3, 128,
                 addresses, OwnsRange, &fixture) ==
             VirtioQueueStatus::kInvalidSize);
  OOOS_CHECK(ooos::ValidateVirtioQueue(
                 fixture.owner, fixture.capability, 0, 1, 256, 128,
                 addresses, OwnsRange, &fixture) ==
             VirtioQueueStatus::kInvalidSize);
  return 0;
}

int RejectsMisalignedOrUnownedRanges() {
  DmaFixture fixture{};
  VirtioQueueAddresses addresses{fixture.pages[0] + 1, fixture.pages[1],
                                  fixture.pages[2]};
  OOOS_CHECK(ooos::ValidateVirtioQueue(
                 fixture.owner, fixture.capability, 0, 1, 16, 128,
                 addresses, OwnsRange, &fixture) ==
             VirtioQueueStatus::kMisaligned);
  addresses.descriptors = fixture.pages[0];
  fixture.deny_used = true;
  OOOS_CHECK(ooos::ValidateVirtioQueue(
                 fixture.owner, fixture.capability, 0, 1, 16, 128,
                 addresses, OwnsRange, &fixture) ==
             VirtioQueueStatus::kDmaRangeDenied);
  OOOS_CHECK(fixture.checks == 3);
  addresses.descriptors = UINT64_MAX - 15;
  fixture.deny_used = false;
  fixture.checks = 0;
  OOOS_CHECK(ooos::ValidateVirtioQueue(
                 fixture.owner, fixture.capability, 0, 1, 16, 128,
                 addresses, OwnsRange, &fixture) ==
             VirtioQueueStatus::kDmaRangeDenied);
  OOOS_CHECK(fixture.checks == 0);
  return 0;
}

int RejectsOverlappingRings() {
  DmaFixture fixture{};
  const VirtioQueueAddresses addresses{fixture.pages[0], fixture.pages[0],
                                        fixture.pages[2]};
  OOOS_CHECK(ooos::ValidateVirtioQueue(
                 fixture.owner, fixture.capability, 0, 1, 16, 128,
                 addresses, OwnsRange, &fixture) ==
             VirtioQueueStatus::kOverlappingRanges);
  OOOS_CHECK(fixture.checks == 0);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"virtio_queue.accepts_owned_split_queue", AcceptsOwnedSplitQueue},
      {"virtio_queue.rejects_invalid_queue_and_size", RejectsInvalidQueueAndSize},
      {"virtio_queue.rejects_misaligned_or_unowned_ranges",
       RejectsMisalignedOrUnownedRanges},
      {"virtio_queue.rejects_overlapping_rings", RejectsOverlappingRings},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
