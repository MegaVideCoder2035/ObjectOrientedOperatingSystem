#include <stddef.h>

#include "errno.h"
#include "fcntl.h"
#include "ooos/file_descriptor.h"
#include "ooos/oofs_volume.h"
#include "ooos/sleep.h"
#include "ooos/vfs_object_operations.h"
#include "stdio.h"
#include "sys/stat.h"
#include "unistd.h"

namespace {

constexpr uint32_t kInitialReceiptCount = 2;
constexpr uint32_t kReceiptsToEvict =
    ooos::module::kOofsV2MaximumSaveReceipts + 1 - kInitialReceiptCount;

void MakeBulkSaveId(uint32_t index, uint8_t save_id[16]) {
  constexpr uint8_t kPrefix[12] = {0x52, 0x45, 0x43, 0x45, 0x49, 0x50,
                                   0x54, 0x2D, 0x54, 0x45, 0x53, 0x54};
  for (size_t byte = 0; byte < sizeof(kPrefix); ++byte)
    save_id[byte] = kPrefix[byte];
  save_id[12] = static_cast<uint8_t>(index);
  save_id[13] = static_cast<uint8_t>(index >> 8);
  save_id[14] = static_cast<uint8_t>(index >> 16);
  save_id[15] = static_cast<uint8_t>(index >> 24);
}

int RevisionConflictSmoke() {
  constexpr char kPath[] = "/storage/revision-probe.txt";
  constexpr char kInitial = 'A';
  constexpr char kCommitted = 'B';
  constexpr char kStale = 'C';
  int descriptor = open(kPath, O_CREAT | O_TRUNC | O_RDWR, 0600);
  if (descriptor < 0) return 1;
  const bool initialized =
      write(descriptor, &kInitial, sizeof(kInitial)) == sizeof(kInitial);
  const bool initialization_closed = close(descriptor) == 0;
  if (!initialized || !initialization_closed) return 2;

  const int current = open(kPath, O_RDWR);
  const int stale = open(kPath, O_RDWR);
  if (current < 0 || stale < 0) {
    if (current >= 0) (void)close(current);
    if (stale >= 0) (void)close(stale);
    return 3;
  }
  struct stat stale_information {};
  const bool have_revision = fstat(stale, &stale_information) == 0;
  const bool updated = have_revision &&
                       pwrite(current, &kCommitted, sizeof(kCommitted), 0) ==
                           sizeof(kCommitted);
  errno = 0;
  const bool rejected =
      updated &&
      ooos::userspace::WriteObjectRangeAtRevision(
          stale, &kStale, sizeof(kStale), 0,
          stale_information.st_revision) == -1 &&
      errno == EAGAIN;
  char actual = 0;
  const bool preserved = rejected &&
                         pread(stale, &actual, sizeof(actual), 0) ==
                             sizeof(actual) &&
                         actual == kCommitted;
  const bool current_closed = close(current) == 0;
  const bool stale_closed = close(stale) == 0;
  return preserved && current_closed && stale_closed ? 0 : 4;
}

int TransactionSmoke() {
  uint32_t root = 0;
  if (!ooos::userspace::ResolveDirectoryPath("/storage", &root)) return 10;
  constexpr uint8_t commit_save_id[16] = {
      0x31, 0x42, 0x53, 0x64, 0x75, 0x86, 0x97, 0xA8,
      0xB9, 0xCA, 0xDB, 0xEC, 0xFD, 0x0E, 0x1F, 0x20};
  constexpr uint8_t abort_save_id[16] = {
      0x21, 0x1F, 0x0E, 0xFD, 0xEC, 0xDB, 0xCA, 0xB9,
      0xA8, 0x97, 0x86, 0x75, 0x64, 0x53, 0x42, 0x31};
  constexpr char expected[] = "journal transaction committed";
  uint8_t saved_fingerprint[
      ooos::module::kVfsObjectSaveFingerprintBytes]{};
  ooos::userspace::ObjectSaveOutcome saved_outcome{};
  const bool has_commit_receipt = ooos::userspace::QueryObjectSave(
      root, commit_save_id, saved_fingerprint, &saved_outcome);
  const int commit_query_error = errno;
  if (!has_commit_receipt) {
    const bool has_abort_receipt = ooos::userspace::QueryObjectSave(
        root, abort_save_id, saved_fingerprint, &saved_outcome);
    if (has_abort_receipt) {
      uint8_t latest_save_id[16]{};
      MakeBulkSaveId(kReceiptsToEvict - 1, latest_save_id);
      if (commit_query_error != EIO ||
          saved_outcome != ooos::userspace::ObjectSaveOutcome::kAborted ||
          !ooos::userspace::QueryObjectSave(root, latest_save_id,
                                            saved_fingerprint,
                                            &saved_outcome) ||
          saved_outcome != ooos::userspace::ObjectSaveOutcome::kCommitted) {
        return 17;
      }
      return 0;
    }
  }
  if (has_commit_receipt) {
    if (saved_outcome != ooos::userspace::ObjectSaveOutcome::kCommitted)
      return 11;
    uint8_t first_fingerprint[
        ooos::module::kVfsObjectSaveFingerprintBytes]{};
    for (size_t index = 0; index < sizeof(first_fingerprint); ++index)
      first_fingerprint[index] = saved_fingerprint[index];
    if (!ooos::userspace::QueryObjectSave(root, commit_save_id,
                                          saved_fingerprint, &saved_outcome) ||
        saved_outcome != ooos::userspace::ObjectSaveOutcome::kCommitted) {
      return 12;
    }
    for (size_t index = 0; index < sizeof(first_fingerprint); ++index) {
      if (saved_fingerprint[index] != first_fingerprint[index]) return 13;
    }
    if (!ooos::userspace::QueryObjectSave(root, abort_save_id,
                                          saved_fingerprint, &saved_outcome) ||
        saved_outcome != ooos::userspace::ObjectSaveOutcome::kAborted) {
      return 14;
    }
    uint64_t duplicate_token = 0;
    errno = 0;
    if (ooos::userspace::BeginObjectTransaction(root, commit_save_id,
                                                &duplicate_token) ||
        errno != EAGAIN) {
      return 15;
    }
    const int persisted = open("/storage/transaction-commit.txt", O_RDONLY);
    char contents[sizeof(expected)]{};
    const bool read_ok = persisted >= 0 &&
                         read(persisted, contents, sizeof(expected) - 1) ==
                             static_cast<ssize_t>(sizeof(expected) - 1);
    bool matches = read_ok;
    for (size_t index = 0; matches && index < sizeof(expected); ++index)
      matches = contents[index] == expected[index];
    if (persisted >= 0 && close(persisted) != 0) matches = false;
    if (!matches) return 16;
    const int revision_status = RevisionConflictSmoke();
    if (revision_status != 0) return 20 + revision_status;
    for (uint32_t index = 0; index < kReceiptsToEvict; ++index) {
      uint8_t save_id[16]{};
      MakeBulkSaveId(index, save_id);
      uint64_t bulk_transaction = 0;
      if (!ooos::userspace::BeginObjectTransaction(root, save_id,
                                                  &bulk_transaction) ||
          !ooos::userspace::CommitObjectTransaction(bulk_transaction)) {
        return 18 + errno;
      }
    }
    return 0;
  }

  uint64_t transaction = 0;
  if (!ooos::userspace::BeginObjectTransaction(root, commit_save_id,
                                                &transaction)) {
    return 100 + errno;
  }
  const int descriptor = open("/storage/transaction-commit.txt",
                              O_CREAT | O_TRUNC | O_RDWR, 0600);
  if (descriptor < 0) {
    (void)ooos::userspace::AbortObjectTransaction(transaction);
    return 20 + errno;
  }
  if (write(descriptor, expected, sizeof(expected) - 1) !=
      static_cast<ssize_t>(sizeof(expected) - 1)) {
    const int error = errno;
    (void)close(descriptor);
    (void)ooos::userspace::AbortObjectTransaction(transaction);
    return 30 + error;
  }
  char staged[sizeof(expected)]{};
  if (lseek(descriptor, 0, SEEK_SET) != 0 ||
      read(descriptor, staged, sizeof(expected) - 1) !=
          static_cast<ssize_t>(sizeof(expected) - 1)) {
    const int error = errno;
    (void)close(descriptor);
    (void)ooos::userspace::AbortObjectTransaction(transaction);
    return 40 + error;
  }
  for (size_t index = 0; index < sizeof(expected); ++index) {
    if (staged[index] != expected[index]) {
      (void)close(descriptor);
      (void)ooos::userspace::AbortObjectTransaction(transaction);
      return 50;
    }
  }
  if (close(descriptor) != 0) {
    const int error = errno;
    (void)ooos::userspace::AbortObjectTransaction(transaction);
    return 60 + error;
  }
  if (!ooos::userspace::CommitObjectTransaction(transaction)) return 14;
  uint8_t commit_fingerprint[
      ooos::module::kVfsObjectSaveFingerprintBytes]{};
  ooos::userspace::ObjectSaveOutcome save_outcome{};
  if (!ooos::userspace::QueryObjectSave(root, commit_save_id,
                                        commit_fingerprint, &save_outcome) ||
      save_outcome != ooos::userspace::ObjectSaveOutcome::kCommitted) {
    return 140 + errno;
  }

  const int committed = open("/storage/transaction-commit.txt", O_RDONLY);
  char persisted[sizeof(expected)]{};
  bool valid = committed >= 0 &&
               read(committed, persisted, sizeof(expected) - 1) ==
                   static_cast<ssize_t>(sizeof(expected) - 1);
  for (size_t index = 0; valid && index < sizeof(expected); ++index)
    valid = persisted[index] == expected[index];
  if (committed >= 0 && close(committed) != 0) valid = false;
  if (!valid) return 15;

  if (!ooos::userspace::BeginObjectTransaction(root, abort_save_id,
                                                &transaction)) {
    return 16;
  }
  const int discarded = open("/storage/transaction-commit.txt", O_RDWR);
  constexpr char replacement[] = "discarded transaction contents";
  if (discarded < 0 || lseek(discarded, 0, SEEK_SET) != 0 ||
      write(discarded, replacement, sizeof(replacement) - 1) !=
          static_cast<ssize_t>(sizeof(replacement) - 1)) {
    if (discarded >= 0) (void)close(discarded);
    (void)ooos::userspace::AbortObjectTransaction(transaction);
    return 17;
  }
  (void)close(discarded);
  if (!ooos::userspace::AbortObjectTransaction(transaction)) return 18;
  uint8_t abort_fingerprint[
      ooos::module::kVfsObjectSaveFingerprintBytes]{};
  if (!ooos::userspace::QueryObjectSave(root, abort_save_id,
                                        abort_fingerprint, &save_outcome) ||
      save_outcome != ooos::userspace::ObjectSaveOutcome::kAborted) {
    return 180 + errno;
  }
  const int unchanged = open("/storage/transaction-commit.txt", O_RDONLY);
  char after_abort[sizeof(expected)]{};
  valid = unchanged >= 0 &&
          read(unchanged, after_abort, sizeof(expected) - 1) ==
              static_cast<ssize_t>(sizeof(expected) - 1);
  if (!valid) {
    if (unchanged >= 0) (void)close(unchanged);
    return 190;
  }
  for (size_t index = 0; valid && index < sizeof(expected); ++index)
    valid = after_abort[index] == expected[index];
  if (unchanged >= 0 && close(unchanged) != 0) valid = false;
  if (!valid) return 191;
  return 0;
}

}  // namespace

extern "C" int main(int, char**) {
  const int transaction_status = TransactionSmoke();
  if (transaction_status != 0) return transaction_status;
  constexpr char message[] = "Hello from an OOOS program on virtio-blk!\n";
  const int written = printf("%s", message);
  if (written != static_cast<int>(sizeof(message) - 1)) return 1;
  return ooos::userspace::SleepForMilliseconds(3000) ? 0 : 1;
}
