#include "ooos/object.h"
#include "test_harness.h"

namespace {

using ooos::CanReadField;
using ooos::CanWriteField;
using ooos::FieldPolicy;
using ooos::FieldVisibility;
using ooos::ObjectRecord;
using ooos::Privilege;

constexpr ooos::ObjectId kOwner = 10;
constexpr ooos::ObjectId kOther = 20;
constexpr ooos::ObjectId kParent = 30;

int PublicRead() {
  const ObjectRecord object{kOwner, kParent, Privilege::kUser};
  const FieldPolicy field{FieldVisibility::kPublic, false};
  OOOS_CHECK(CanReadField(object, kOther, Privilege::kUser, field));
  OOOS_CHECK(CanReadField(object, kOwner, Privilege::kUser, field));
  OOOS_CHECK(CanReadField(object, kOther, Privilege::kKernel, field));
  return 0;
}

int PrivateRead() {
  const ObjectRecord object{kOwner, kParent, Privilege::kUser};
  const FieldPolicy field{FieldVisibility::kPrivate, false};
  OOOS_CHECK(CanReadField(object, kOwner, Privilege::kUser, field));
  OOOS_CHECK(CanReadField(object, kOther, Privilege::kKernel, field));
  OOOS_CHECK(CanReadField(object, kParent, Privilege::kKernel, field));
  OOOS_CHECK(!CanReadField(object, kOther, Privilege::kUser, field));
  OOOS_CHECK(!CanReadField(object, kParent, Privilege::kUser, field));
  return 0;
}

int MutableWrite() {
  const ObjectRecord object{kOwner, kParent, Privilege::kUser};
  const FieldPolicy field{FieldVisibility::kPublic, false};
  OOOS_CHECK(CanWriteField(object, kOwner, false, field));
  OOOS_CHECK(CanWriteField(object, kParent, true, field));
  OOOS_CHECK(!CanWriteField(object, kOther, false, field));
  return 0;
}

int ImmutableWrite() {
  const ObjectRecord object{kOwner, kParent, Privilege::kKernel};
  const FieldPolicy field{FieldVisibility::kPublic, true};
  OOOS_CHECK(!CanWriteField(object, kOwner, false, field));
  OOOS_CHECK(!CanWriteField(object, kParent, true, field));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"object.public_read", PublicRead},
      {"object.private_read", PrivateRead},
      {"object.mutable_write", MutableWrite},
      {"object.immutable_write", ImmutableWrite},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
