#include "ooos/oofs_journal.h"

#include "ooos/wire.h"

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

namespace {

void ClearBlock(uint8_t* block) {
  for (uint32_t index = 0; index < kOofsBlockBytes; ++index) block[index] = 0;
}

}  // namespace

OofsJournalStatus OofsJournalStore::Initialize(
    OofsJournalReadBlock read_block, OofsJournalWriteBlock write_block,
    OofsJournalFlush flush, void* context, uint64_t volume_block_count) {
  read_block_ = read_block;
  write_block_ = write_block;
  flush_ = flush;
  context_ = context;
  volume_block_count_ = volume_block_count;
  if (read_block == nullptr || write_block == nullptr || flush == nullptr ||
      volume_block_count <= kOofsFirstAllocatableBlock) {
    read_block_ = nullptr;
    write_block_ = nullptr;
    flush_ = nullptr;
    context_ = nullptr;
    volume_block_count_ = 0;
    return OofsJournalStatus::kInvalidArgument;
  }
  return OofsJournalStatus::kOk;
}

OofsJournalStatus OofsJournalStore::ReadJournal(
    OofsV2JournalView* journal, uint8_t* header, uint8_t* marker) {
  if (read_block_ == nullptr || journal == nullptr || header == nullptr ||
      marker == nullptr) {
    return OofsJournalStatus::kInvalidArgument;
  }
  if (!read_block_(context_, 2, header) ||
      !read_block_(context_, 17, marker)) {
    return OofsJournalStatus::kIoError;
  }
  return DecodeOofsV2Journal(header, marker, volume_block_count_, journal) ==
                 OofsDiskStatus::kOk
             ? OofsJournalStatus::kOk
             : OofsJournalStatus::kMalformed;
}

OofsJournalStatus OofsJournalStore::Recover() {
  if (read_block_ == nullptr || write_block_ == nullptr || flush_ == nullptr ||
      scratch_ == nullptr)
    return OofsJournalStatus::kInvalidArgument;
  OofsV2JournalView journal{};
  OofsJournalStatus status =
      ReadJournal(&journal, scratch_->header, scratch_->marker);
  if (status != OofsJournalStatus::kOk) return status;
  if (!journal.committed) return OofsJournalStatus::kOk;

  for (uint32_t index = 0; index < journal.image_count; ++index) {
    if (!read_block_(context_, 3 + index, scratch_->image) ||
        !write_block_(context_, journal.home_blocks[index], scratch_->image)) {
      return OofsJournalStatus::kOutcomeUnknown;
    }
  }
  if (!flush_(context_)) return OofsJournalStatus::kOutcomeUnknown;
  ClearBlock(scratch_->marker);
  if (!write_block_(context_, 17, scratch_->marker) || !flush_(context_))
    return OofsJournalStatus::kOutcomeUnknown;
  return OofsJournalStatus::kOk;
}

OofsJournalStatus OofsJournalStore::Commit(const OofsMetadataPlan& plan) {
  if (read_block_ == nullptr || write_block_ == nullptr || flush_ == nullptr ||
      scratch_ == nullptr || plan.volume_block_count() != volume_block_count_ ||
      plan.count() == 0) {
    return OofsJournalStatus::kInvalidArgument;
  }
  if (plan.count() > kOofsJournalMaximumMetadataBlocks)
    return OofsJournalStatus::kTransactionTooLarge;
  OofsJournalStatus recovered = Recover();
  if (recovered != OofsJournalStatus::kOk) return recovered;

  uint8_t* const header = scratch_->header;
  uint8_t* const marker = scratch_->marker;
  if (!read_block_(context_, 2, header)) return OofsJournalStatus::kIoError;
  const uint64_t previous_sequence =
      header[0] == 'O' && header[1] == 'O' && header[2] == 'J' &&
              header[3] == 'H' && ooos::wire::Read16(header + 4) == 1
          ? ooos::wire::Read64(header + 8)
          : 0;
  if (previous_sequence == UINT64_MAX)
    return OofsJournalStatus::kTransactionTooLarge;
  const uint64_t sequence = previous_sequence + 1;

  // Establish a durable empty marker before overwriting any journal image.
  ClearBlock(marker);
  if (!write_block_(context_, 17, marker) || !flush_(context_))
    return OofsJournalStatus::kOutcomeUnknown;

  ClearBlock(header);
  header[0] = 'O'; header[1] = 'O'; header[2] = 'J'; header[3] = 'H';
  ooos::wire::Write16(header + 4, kOofsV2FormatVersion);
  ooos::wire::Write16(header + 6, static_cast<uint16_t>(plan.count()));
  ooos::wire::Write64(header + 8, sequence);
  for (uint32_t index = 0; index < plan.count(); ++index) {
    OofsMetadataReplacement replacement{};
    if (plan.Get(index, &replacement) != OofsMetadataPlanStatus::kOk ||
        replacement.image == nullptr ||
        !write_block_(context_, 3 + index, replacement.image)) {
      return OofsJournalStatus::kIoError;
    }
    ooos::wire::Write64(header + 16 + index * 8, replacement.home_block);
  }
  if (!write_block_(context_, 2, header) || !flush_(context_))
    return OofsJournalStatus::kIoError;

  ClearBlock(marker);
  marker[0] = 'O'; marker[1] = 'O'; marker[2] = 'O'; marker[3] = 'C';
  ooos::wire::Write16(marker + 4, kOofsV2FormatVersion);
  ooos::wire::Write64(marker + 8, sequence);
  if (!write_block_(context_, 17, marker) || !flush_(context_))
    return OofsJournalStatus::kOutcomeUnknown;

  for (uint32_t index = 0; index < plan.count(); ++index) {
    OofsMetadataReplacement replacement{};
    if (plan.Get(index, &replacement) != OofsMetadataPlanStatus::kOk ||
        !write_block_(context_, replacement.home_block, replacement.image)) {
      return OofsJournalStatus::kOutcomeUnknown;
    }
  }
  if (!flush_(context_)) return OofsJournalStatus::kOutcomeUnknown;
  ClearBlock(marker);
  if (!write_block_(context_, 17, marker) || !flush_(context_))
    return OofsJournalStatus::kOutcomeUnknown;
  return OofsJournalStatus::kOk;
}

}  // namespace ooos::module
