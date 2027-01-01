#include "ooos/object.h"
#include "ooos/serialization.h"
#include "test_harness.h"

namespace {

using ooos::CanReadField;
using ooos::CanAccessObject;
using ooos::CanWriteField;
using ooos::FieldPolicy;
using ooos::FieldVisibility;
using ooos::ObjectPermissionPolicy;
using ooos::ObjectRecord;
using ooos::PermissionKind;
using ooos::PermissionTokenId;
using ooos::PermissionTokenOrder;
using ooos::Privilege;
using ooos::Value;
using ooos::ValueMapEntry;
using ooos::ValueType;

constexpr ooos::ObjectId kOwner = 10;
constexpr ooos::ObjectId kOther = 20;
constexpr ooos::ObjectId kParent = 30;

constexpr PermissionTokenId kPermissionTokens[] = {1, 2, 3, 4};
constexpr uint8_t kPermissionOrder[] = {
    1, 0, 0, 0,
    1, 1, 0, 0,
    1, 0, 1, 0,
    1, 1, 1, 1,
};

bool InitializePermissionOrder(PermissionTokenOrder* order) {
  return order->Initialize(kPermissionTokens, 4, kPermissionOrder,
                           sizeof(kPermissionOrder), 1, 4);
}

Value IntegerValue(int64_t number) {
  Value value{};
  value.type = ValueType::kInteger;
  value.integer = number;
  return value;
}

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

int ObjectPermissionGrants() {
  PermissionTokenOrder order;
  OOOS_CHECK(InitializePermissionOrder(&order));
  ObjectRecord object{kOwner, kParent, Privilege::kUser};
  object.permissions.read.tokens[0] = 2;
  object.permissions.read.count = 1;
  object.permissions.write.tokens[0] = 3;
  object.permissions.write.count = 1;
  object.permissions.execute.tokens[0] = 4;
  object.permissions.execute.count = 1;
  OOOS_CHECK(ooos::ValidateObjectPermissionPolicy(order,
                                                  object.permissions));

  const PermissionTokenId admin[] = {4};
  const PermissionTokenId read[] = {2};
  const PermissionTokenId write[] = {3};
  OOOS_CHECK(CanAccessObject(order, object, admin, 1, read, 1,
                             PermissionKind::kRead));
  OOOS_CHECK(CanAccessObject(order, object, write, 1, write, 1,
                             PermissionKind::kWrite));
  OOOS_CHECK(CanAccessObject(order, object, admin, 1, admin, 1,
                             PermissionKind::kExecute));
  // Each subject must satisfy a write grant independently.
  OOOS_CHECK(!CanAccessObject(order, object, read, 1, admin, 1,
                              PermissionKind::kWrite));
  OOOS_CHECK(!CanAccessObject(order, object, admin, 1, read, 1,
                              PermissionKind::kWrite));
  OOOS_CHECK(!CanAccessObject(order, object, admin, 1, admin, 1,
                              static_cast<PermissionKind>(99)));

  ObjectRecord denied{kOwner, kParent, Privilege::kUser};
  OOOS_CHECK(ooos::ValidateObjectPermissionPolicy(order, denied.permissions));
  OOOS_CHECK(!CanAccessObject(order, denied, admin, 1, admin, 1,
                              PermissionKind::kRead));
  denied.permissions.read.tokens[0] = 99;
  denied.permissions.read.count = 1;
  OOOS_CHECK(!ooos::ValidateObjectPermissionPolicy(order, denied.permissions));
  denied.permissions.read.count = PermissionTokenOrder::kMaximumTokens + 1;
  OOOS_CHECK(!ooos::ValidateObjectPermissionPolicy(order, denied.permissions));
  return 0;
}

int DecodeObjectPermissions() {
  PermissionTokenOrder order;
  OOOS_CHECK(InitializePermissionOrder(&order));
  ObjectPermissionPolicy policy{};
  OOOS_CHECK(ooos::DecodeObjectPermissionPolicy(order, nullptr, &policy));
  OOOS_CHECK(policy.read.count == 1 && policy.read.tokens[0] == 1);
  OOOS_CHECK(policy.write.count == 1 && policy.write.tokens[0] == 1);
  OOOS_CHECK(policy.execute.count == 1 && policy.execute.tokens[0] == 1);

  const Value read_tokens[] = {IntegerValue(2), IntegerValue(3)};
  const Value write_tokens[] = {IntegerValue(4)};
  const Value execute_tokens[] = {IntegerValue(1)};
  Value read{};
  read.type = ValueType::kList;
  read.elements = read_tokens;
  read.element_count = 2;
  Value write{};
  write.type = ValueType::kList;
  write.elements = write_tokens;
  write.element_count = 1;
  Value execute{};
  execute.type = ValueType::kList;
  execute.elements = execute_tokens;
  execute.element_count = 1;
  const uint8_t read_key[] = "read";
  const uint8_t write_key[] = "write";
  const uint8_t execute_key[] = "execute";
  ValueMapEntry fields[] = {{4, read_key, &read},
                            {5, write_key, &write},
                            {7, execute_key, &execute}};
  Value map{};
  map.type = ValueType::kMap;
  map.entries = fields;
  map.entry_count = 3;
  OOOS_CHECK(ooos::DecodeObjectPermissionPolicy(order, &map, &policy));
  OOOS_CHECK(policy.read.count == 2 && policy.read.tokens[0] == 2 &&
             policy.read.tokens[1] == 3);
  OOOS_CHECK(policy.write.count == 1 && policy.write.tokens[0] == 4);
  OOOS_CHECK(policy.execute.count == 1 && policy.execute.tokens[0] == 1);

  const Value invalid_tokens[] = {IntegerValue(99)};
  write.elements = invalid_tokens;
  write.element_count = 1;
  OOOS_CHECK(!ooos::DecodeObjectPermissionPolicy(order, &map, &policy));
  write.elements = write_tokens;
  const uint8_t extra_key[] = "extra";
  fields[2] = {5, extra_key, &execute};
  OOOS_CHECK(!ooos::DecodeObjectPermissionPolicy(order, &map, &policy));
  fields[2] = {7, execute_key, &execute};
  fields[2] = fields[0];
  OOOS_CHECK(!ooos::DecodeObjectPermissionPolicy(order, &map, &policy));
  fields[2] = {7, execute_key, &execute};
  write.type = ValueType::kInteger;
  OOOS_CHECK(!ooos::DecodeObjectPermissionPolicy(order, &map, &policy));
  OOOS_CHECK(!ooos::DecodeObjectPermissionPolicy(order, &map, nullptr));
  return 0;
}

int PermissionOwnerOrSuperuserCanManageGrants() {
  OOOS_CHECK(ooos::CanManageObjectPermissions(7, 7, false));
  OOOS_CHECK(ooos::CanManageObjectPermissions(1, 7, true));
  OOOS_CHECK(!ooos::CanManageObjectPermissions(1, 7, false));
  OOOS_CHECK(!ooos::CanManageObjectPermissions(0, 7, true));
  OOOS_CHECK(!ooos::CanManageObjectPermissions(7, 0, false));
  return 0;
}

}  // namespace

int main() {
  const TestCase tests[] = {
      {"object.public_read", PublicRead},
      {"object.private_read", PrivateRead},
      {"object.mutable_write", MutableWrite},
      {"object.immutable_write", ImmutableWrite},
      {"object.permission_grants", ObjectPermissionGrants},
      {"object.decode_permissions", DecodeObjectPermissions},
      {"object.permission_owner_or_superuser",
       PermissionOwnerOrSuperuserCanManageGrants},
  };
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
