#ifndef OOOS_MODULE_OOFS_JOURNAL_H_
#define OOOS_MODULE_OOFS_JOURNAL_H_

#include <stdint.h>

#include "ooos/oofs_disk_format.h"

namespace ooos::module {

constexpr uint32_t kOofsBlockBytes = 4096;
constexpr uint32_t kOofsJournalMaximumMetadataBlocks = 14;
constexpr uint64_t kOofsFirstAllocatableBlock = 18;

struct OofsJournalScratch {
  uint8_t header[kOofsBlockBytes];
  uint8_t marker[kOofsBlockBytes];
  uint8_t image[kOofsBlockBytes];
};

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

using OofsJournalReadBlock = bool (*)(void* context, uint64_t block,
                                      uint8_t* output);
using OofsJournalWriteBlock = bool (*)(void* context, uint64_t block,
                                       const uint8_t* input);
using OofsJournalFlush = bool (*)(void* context);

enum class OofsJournalStatus {
  kOk,
  kInvalidArgument,
  kMalformed,
  kIoError,
  kOutcomeUnknown,
  kTransactionTooLarge,
};

// Implements the fixed OOFS v2 redo area. A successful Commit includes home
// installation and marker cleanup. kOutcomeUnknown means the commit marker
// may be durable and Recover must run before another write is attempted.
class OofsJournalStore {
 public:
  OofsJournalStatus Initialize(OofsJournalReadBlock read_block,
                               OofsJournalWriteBlock write_block,
                               OofsJournalFlush flush, void* context,
                               uint64_t volume_block_count);
  void SetScratch(OofsJournalScratch* scratch) { scratch_ = scratch; }
  OofsJournalStatus Recover();
  OofsJournalStatus Commit(const OofsMetadataPlan& plan);

 private:
  OofsJournalStatus ReadJournal(OofsV2JournalView* journal,
                                uint8_t* header, uint8_t* marker);
  OofsJournalReadBlock read_block_ = nullptr;
  OofsJournalWriteBlock write_block_ = nullptr;
  OofsJournalFlush flush_ = nullptr;
  void* context_ = nullptr;
  uint64_t volume_block_count_ = 0;
  OofsJournalScratch* scratch_ = nullptr;
};

}  // namespace ooos::module

#endif  // OOOS_MODULE_OOFS_JOURNAL_H_
