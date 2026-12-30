#include <cstdint>

#include "ooos/oofs_journal.h"
#include "test_harness.h"

namespace {

using namespace ooos::module;

constexpr uint64_t kVolumeBlocks = 64;
uint8_t g_blocks[kVolumeBlocks][kOofsBlockBytes]{};
uint32_t g_write_count = 0;
uint32_t g_fail_write_number = 0;
uint32_t g_flush_count = 0;
OofsJournalScratch g_scratch{};

bool ReadBlock(void*, uint64_t block, uint8_t* output) {
  if (block >= kVolumeBlocks || output == nullptr) return false;
  for (uint32_t byte = 0; byte < kOofsBlockBytes; ++byte)
    output[byte] = g_blocks[block][byte];
  return true;
}

bool WriteBlock(void*, uint64_t block, const uint8_t* input) {
  ++g_write_count;
  if (g_write_count == g_fail_write_number || block >= kVolumeBlocks ||
      input == nullptr) {
    return false;
  }
  for (uint32_t byte = 0; byte < kOofsBlockBytes; ++byte)
    g_blocks[block][byte] = input[byte];
  return true;
}

bool Flush(void*) {
  ++g_flush_count;
  return true;
}

void ResetDevice() {
  for (uint64_t block = 0; block < kVolumeBlocks; ++block)
    for (uint32_t byte = 0; byte < kOofsBlockBytes; ++byte)
      g_blocks[block][byte] = 0;
  g_write_count = 0;
  g_fail_write_number = 0;
  g_flush_count = 0;
}

OofsMetadataPlan MakePlan(uint8_t* replacement) {
  OofsMetadataPlan plan;
  (void)plan.Initialize(kVolumeBlocks);
  (void)plan.AddReplacement(18, replacement);
  return plan;
}

int CommitInstallsMetadataAndClearsMarker() {
  ResetDevice();
  OofsJournalStore store;
  OOOS_CHECK(store.Initialize(ReadBlock, WriteBlock, Flush, nullptr,
                              kVolumeBlocks) == OofsJournalStatus::kOk);
  store.SetScratch(&g_scratch);
  uint8_t replacement[kOofsBlockBytes]{};
  replacement[0] = 0xA5;
  OofsMetadataPlan plan = MakePlan(replacement);
  OOOS_CHECK(store.Commit(plan) == OofsJournalStatus::kOk);
  OOOS_CHECK(g_blocks[18][0] == 0xA5);
  OOOS_CHECK(g_blocks[17][0] == 0);
  OOOS_CHECK(g_flush_count == 5);
  return 0;
}

int MetadataAdmissionStopsAtJournalCapacity() {
  uint8_t replacements[kOofsJournalMaximumMetadataBlocks][kOofsBlockBytes]{};
  OofsMetadataPlan plan;
  OOOS_CHECK(plan.Initialize(kVolumeBlocks) == OofsMetadataPlanStatus::kOk);
  for (uint32_t index = 0; index < kOofsJournalMaximumMetadataBlocks; ++index) {
    OOOS_CHECK(plan.AddReplacement(kOofsFirstAllocatableBlock + index,
                                   replacements[index]) ==
               OofsMetadataPlanStatus::kOk);
  }
  OOOS_CHECK(plan.count() == kOofsJournalMaximumMetadataBlocks);
  OOOS_CHECK(plan.AddReplacement(kOofsFirstAllocatableBlock +
                                     kOofsJournalMaximumMetadataBlocks,
                                 replacements[0]) ==
             OofsMetadataPlanStatus::kTransactionTooLarge);
  return 0;
}

int RecoversAfterDurableMarkerBeforeHomeInstall() {
  ResetDevice();
  OofsJournalStore store;
  OOOS_CHECK(store.Initialize(ReadBlock, WriteBlock, Flush, nullptr,
                              kVolumeBlocks) == OofsJournalStatus::kOk);
  store.SetScratch(&g_scratch);
  uint8_t replacement[kOofsBlockBytes]{};
  replacement[17] = 0x5A;
  OofsMetadataPlan plan = MakePlan(replacement);
  // Writes are: clear marker, image, header, commit marker, home block.
  g_fail_write_number = 5;
  OOOS_CHECK(store.Commit(plan) == OofsJournalStatus::kOutcomeUnknown);
  OOOS_CHECK(g_blocks[18][17] == 0);
  OOOS_CHECK(g_blocks[17][0] == 'O');

  g_fail_write_number = 0;
  OofsJournalStore restarted;
  OOOS_CHECK(restarted.Initialize(ReadBlock, WriteBlock, Flush, nullptr,
                                  kVolumeBlocks) == OofsJournalStatus::kOk);
  restarted.SetScratch(&g_scratch);
  OOOS_CHECK(restarted.Recover() == OofsJournalStatus::kOk);
  OOOS_CHECK(g_blocks[18][17] == 0x5A);
  OOOS_CHECK(g_blocks[17][0] == 0);
  OOOS_CHECK(restarted.Recover() == OofsJournalStatus::kOk);
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"oofs.journal_commit_installs_and_clears",
       CommitInstallsMetadataAndClearsMarker},
      {"oofs.journal_metadata_admission_is_bounded",
       MetadataAdmissionStopsAtJournalCapacity},
      {"oofs.journal_recovers_committed_redo",
       RecoversAfterDurableMarkerBeforeHomeInstall},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
