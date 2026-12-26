#include "ooos/oofs_journal.h"

namespace ooos::module {

OofsMetadataPlanStatus OofsMetadataPlan::Initialize(
    uint64_t volume_block_count) {
  Reset();
  if (volume_block_count <= kOofsFirstAllocatableBlock)
    return OofsMetadataPlanStatus::kInvalidHomeBlock;
  volume_block_count_ = volume_block_count;
  return OofsMetadataPlanStatus::kOk;
}

OofsMetadataPlanStatus OofsMetadataPlan::AddReplacement(
    uint64_t home_block, const uint8_t* block_image) {
  if (volume_block_count_ == 0) return OofsMetadataPlanStatus::kNotInitialized;
  if (block_image == nullptr) return OofsMetadataPlanStatus::kInvalidArgument;
  if (home_block < kOofsFirstAllocatableBlock ||
      home_block >= volume_block_count_) {
    return OofsMetadataPlanStatus::kInvalidHomeBlock;
  }
  for (uint32_t index = 0; index < count_; ++index) {
    if (replacements_[index].home_block != home_block) continue;
    replacements_[index].image = block_image;
    return OofsMetadataPlanStatus::kOk;
  }
  if (count_ >= kOofsJournalMaximumMetadataBlocks)
    return OofsMetadataPlanStatus::kTransactionTooLarge;
  replacements_[count_++] = OofsMetadataReplacement{home_block, block_image};
  return OofsMetadataPlanStatus::kOk;
}

OofsMetadataPlanStatus OofsMetadataPlan::Get(
    uint32_t index, OofsMetadataReplacement* replacement) const {
  if (replacement == nullptr || index >= count_)
    return OofsMetadataPlanStatus::kInvalidIndex;
  *replacement = replacements_[index];
  return OofsMetadataPlanStatus::kOk;
}

void OofsMetadataPlan::Reset() {
  for (uint32_t index = 0; index < kOofsJournalMaximumMetadataBlocks;
       ++index) {
    replacements_[index] = OofsMetadataReplacement{};
  }
  volume_block_count_ = 0;
  count_ = 0;
}

}  // namespace ooos::module
