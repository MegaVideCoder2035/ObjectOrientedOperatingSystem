#include "ooos/object.h"

namespace ooos {

bool CanReadField(const ObjectRecord& object, ObjectId requester,
                 Privilege requester_privilege, const FieldPolicy& field) {
  return field.visibility == FieldVisibility::kPublic ||
         requester == object.id || requester_privilege == Privilege::kKernel;
}

bool CanWriteField(const ObjectRecord& object, ObjectId requester,
                  bool requester_is_parent, const FieldPolicy& field) {
  if (field.immutable) return false;
  return requester == object.id || requester_is_parent;
}

}  // namespace ooos
