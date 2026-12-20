#ifndef OOOS_KERNEL_COMPAT_FS_H_
#define OOOS_KERNEL_COMPAT_FS_H_

#include <stdint.h>

#include "ooos/object.h"

namespace ooos {

using CompatibilityFileId = uint32_t;

constexpr uint32_t kMaximumCompatibilityName = 31;
constexpr uint32_t kMaximumCompatibilityContent = 128;

enum class CompatibilityStatus {
  kOk,
  kInvalidName,
  kNotFound,
  kAlreadyExists,
  kTableFull,
  kPermissionDenied,
  kBufferTooSmall,
  kInvalidContent,
};

// Compatibility files deliberately expose one byte-string content field.
class ByteStringFileSystem {
 public:
  static constexpr uint32_t kMaximumFiles = 8;

  void Initialize();
  CompatibilityStatus Attach(const char* name, ObjectId owner,
                             CompatibilityFileId* file);
  CompatibilityStatus Lookup(const char* name, CompatibilityFileId* file) const;
  CompatibilityStatus Read(CompatibilityFileId file, ObjectId requester,
                           uint8_t* output, uint32_t capacity,
                           uint32_t* length) const;
  CompatibilityStatus Write(CompatibilityFileId file, ObjectId requester,
                            const uint8_t* input, uint32_t length);
  CompatibilityStatus Size(CompatibilityFileId file, uint32_t* length) const;

 private:
  struct Entry {
    bool occupied;
    CompatibilityFileId id;
    ObjectId owner;
    uint32_t content_length;
    char name[kMaximumCompatibilityName + 1];
    uint8_t content[kMaximumCompatibilityContent];
  };

  Entry entries_[kMaximumFiles];
};

}  // namespace ooos

#endif  // OOOS_KERNEL_COMPAT_FS_H_
