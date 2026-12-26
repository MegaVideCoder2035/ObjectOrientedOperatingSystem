#ifndef OOOS_MODULE_OOFS_JOURNAL_H_
#define OOOS_MODULE_OOFS_JOURNAL_H_

#include <stdint.h>

namespace ooos::module {

constexpr uint32_t kOofsBlockBytes = 4096;
constexpr uint32_t kOofsJournalMaximumMetadataBlocks = 14;
constexpr uint64_t kOofsFirstAllocatableBlock = 18;

enum class OofsMetadataPlanStatus {
  kOk,
  kNotInitialized,
  kInvalidArgument,
  kInvalidHomeBlock,
  kTransactionTooLarge,
  kInvalidIndex,
};

struct OofsMetadataReplacement {
  uint64_t home_block;
  const uint8_t* image;
};

// Reserves a complete bounded set of metadata replacements before an OOFS
// journal commit. Images are borrowed and must stay valid until Reset().
class OofsMetadataPlan {
 public:
  OofsMetadataPlanStatus Initialize(uint64_t volume_block_count);
  OofsMetadataPlanStatus AddReplacement(uint64_t home_block,
                                        const uint8_t* block_image);
  OofsMetadataPlanStatus Get(uint32_t index,
                             OofsMetadataReplacement* replacement) const;
  void Reset();

  uint32_t count() const { return count_; }
  uint64_t volume_block_count() const { return volume_block_count_; }

 private:
  OofsMetadataReplacement replacements_[kOofsJournalMaximumMetadataBlocks]{};
  uint64_t volume_block_count_ = 0;
  uint32_t count_ = 0;
};

}  // namespace ooos::module

#endif  // OOOS_MODULE_OOFS_JOURNAL_H_
