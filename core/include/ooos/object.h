#ifndef OOOS_KERNEL_OBJECT_H_
#define OOOS_KERNEL_OBJECT_H_

#include <stdint.h>

namespace ooos {

using ObjectId = uint64_t;

enum class Privilege { kUser, kKernel };
enum class FieldVisibility { kPublic, kPrivate };

struct FieldPolicy {
  FieldVisibility visibility;
  bool immutable;
};

struct ObjectRecord {
  ObjectId id;
  ObjectId parent_id;
  Privilege owner_privilege;
};

bool CanReadField(const ObjectRecord& object, ObjectId requester,
                 Privilege requester_privilege, const FieldPolicy& field);
bool CanWriteField(const ObjectRecord& object, ObjectId requester,
                  bool requester_is_parent, const FieldPolicy& field);

}  // namespace ooos

#endif  // OOOS_KERNEL_OBJECT_H_
