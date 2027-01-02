#include "ooos/oosh_runtime.h"

#include <stddef.h>

namespace ooos::oosh {
namespace {
constexpr uint32_t kMaximumSteps = 100000;
bool Equal(const uint8_t* a, uint32_t an, const uint8_t* b, uint32_t bn) {
  if (an != bn) return false;
  for (uint32_t i = 0; i < an; ++i) if (a[i] != b[i]) return false;
  return true;
}
RuntimeStatus Bind(Runtime* runtime, const uint8_t* name, uint32_t length,
                   const Value& value, NativeFunction function) {
  if (runtime == nullptr || runtime->allocator == nullptr ||
      runtime->allocator->allocate == nullptr || runtime->allocator->release == nullptr ||
      name == nullptr || length == 0 ||
      (value.kind != ValueKind::kNull && function != nullptr)) return RuntimeStatus::kTypeError;
  for (uint32_t i = 0; i < runtime->binding_count; ++i) {
    Binding& binding = runtime->bindings[i];
    if (Equal(binding.name, binding.length, name, length)) {
      binding.value = value; binding.function = function; return RuntimeStatus::kOk;
    }
  }
  if (runtime->binding_count == runtime->binding_capacity) {
    uint32_t capacity = runtime->binding_capacity == 0 ? 8 : runtime->binding_capacity * 2;
    if (capacity < runtime->binding_capacity) return RuntimeStatus::kLimitExceeded;
    auto* entries = static_cast<Binding*>(runtime->allocator->allocate(
        runtime->allocator->context, capacity * sizeof(Binding), alignof(Binding)));
    if (entries == nullptr) return RuntimeStatus::kOutOfMemory;
    for (uint32_t i = 0; i < runtime->binding_count; ++i) entries[i] = runtime->bindings[i];
    if (runtime->bindings != nullptr)
      runtime->allocator->release(runtime->allocator->context, runtime->bindings,
          runtime->binding_capacity * sizeof(Binding), alignof(Binding));
    runtime->bindings = entries; runtime->binding_capacity = capacity;
  }
  auto* copied = static_cast<uint8_t*>(runtime->allocator->allocate(
      runtime->allocator->context, length, alignof(uint8_t)));
  if (copied == nullptr) return RuntimeStatus::kOutOfMemory;
  for (uint32_t i = 0; i < length; ++i) copied[i] = name[i];
  runtime->bindings[runtime->binding_count++] = {copied, length, value, function};
  return RuntimeStatus::kOk;
}
RuntimeStatus EvalNode(Runtime* runtime, const Node* node, Value* output) {
  if (node == nullptr || output == nullptr) return RuntimeStatus::kTypeError;
  if (++runtime->evaluation_steps > kMaximumSteps) return RuntimeStatus::kLimitExceeded;
  *output = {};
  switch (node->kind) {
    case Node::Kind::kInteger: output->kind = ValueKind::kInteger; output->integer = node->integer; return RuntimeStatus::kOk;
    case Node::Kind::kString: output->kind = ValueKind::kString; output->bytes = node->text; output->length = node->length; return RuntimeStatus::kOk;
    case Node::Kind::kVariable:
      for (uint32_t i = 0; i < runtime->binding_count; ++i) if (Equal(runtime->bindings[i].name, runtime->bindings[i].length, node->text, node->length)) { *output = runtime->bindings[i].value; return RuntimeStatus::kOk; }
      return RuntimeStatus::kUndefinedName;
    case Node::Kind::kLet: {
      if (node->children.count != 1 || node->children.items == nullptr)
        return RuntimeStatus::kTypeError;
      Value value{}; RuntimeStatus status = EvalNode(runtime, node->children.items[0], &value);
      return status == RuntimeStatus::kOk ? Bind(runtime, node->text, node->length, value, nullptr) : status;
    }
    case Node::Kind::kCall: {
      if (node->children.count != 0 && node->children.items == nullptr)
        return RuntimeStatus::kTypeError;
      Binding* target = nullptr;
      for (uint32_t i = 0; i < runtime->binding_count; ++i) if (Equal(runtime->bindings[i].name, runtime->bindings[i].length, node->text, node->length)) { target = &runtime->bindings[i]; break; }
      if (target == nullptr) return RuntimeStatus::kUndefinedName;
      if (target->function == nullptr) return RuntimeStatus::kNotCallable;
      const uint32_t count = node->children.count;
      if (count > UINT32_MAX / sizeof(Value)) return RuntimeStatus::kLimitExceeded;
      Value* args = nullptr;
      if (count != 0) {
        args = static_cast<Value*>(runtime->allocator->allocate(runtime->allocator->context, count * sizeof(Value), alignof(Value)));
        if (args == nullptr) return RuntimeStatus::kOutOfMemory;
        for (uint32_t i = 0; i < count; ++i) {
          RuntimeStatus status = EvalNode(runtime, node->children.items[i], &args[i]);
          if (status != RuntimeStatus::kOk) { runtime->allocator->release(runtime->allocator->context, args, count * sizeof(Value), alignof(Value)); return status; }
        }
      }
      RuntimeStatus status = target->function(runtime, args, count, output);
      if (args != nullptr) runtime->allocator->release(runtime->allocator->context, args, count * sizeof(Value), alignof(Value));
      return status;
    }
    case Node::Kind::kPipeline: {
      if (node->children.count == 0 || node->children.items == nullptr)
        return RuntimeStatus::kTypeError;
      Value current{};
      for (uint32_t i = 0; i < node->children.count; ++i) {
        const Node* stage = node->children.items[i];
        if (stage->kind != Node::Kind::kCall) return RuntimeStatus::kTypeError;
        Binding* target = nullptr;
        for (uint32_t j = 0; j < runtime->binding_count; ++j) if (Equal(runtime->bindings[j].name, runtime->bindings[j].length, stage->text, stage->length)) { target = &runtime->bindings[j]; break; }
        if (target == nullptr) return RuntimeStatus::kUndefinedName;
        if (target->function == nullptr) return RuntimeStatus::kNotCallable;
        if (stage->children.count != 0 && stage->children.items == nullptr)
          return RuntimeStatus::kTypeError;
        if (stage->children.count == UINT32_MAX ||
            stage->children.count + (i == 0 ? 0 : 1) > UINT32_MAX / sizeof(Value))
          return RuntimeStatus::kLimitExceeded;
        uint32_t count = stage->children.count + (i == 0 ? 0 : 1);
        auto* args = static_cast<Value*>(runtime->allocator->allocate(runtime->allocator->context, count * sizeof(Value), alignof(Value)));
        if (count != 0 && args == nullptr) return RuntimeStatus::kOutOfMemory;
        uint32_t offset = i == 0 ? 0 : 1;
        if (offset) args[0] = current;
        RuntimeStatus status = RuntimeStatus::kOk;
        for (uint32_t j = 0; j < stage->children.count; ++j) if ((status = EvalNode(runtime, stage->children.items[j], &args[j + offset])) != RuntimeStatus::kOk) break;
        if (status == RuntimeStatus::kOk) status = target->function(runtime, args, count, &current);
        if (args) runtime->allocator->release(runtime->allocator->context, args, count * sizeof(Value), alignof(Value));
        if (status != RuntimeStatus::kOk) return status;
      }
      *output = current; return RuntimeStatus::kOk;
    }
  }
  return RuntimeStatus::kTypeError;
}
}
void InitializeRuntime(Runtime* runtime, const Allocator* allocator, void* context) {
  if (runtime != nullptr) *runtime = {allocator, nullptr, 0, 0, 0, context};
}
void DestroyRuntime(Runtime* runtime) {
  if (runtime == nullptr || runtime->allocator == nullptr) return;
  for (uint32_t i = 0; i < runtime->binding_count; ++i) runtime->allocator->release(runtime->allocator->context, const_cast<uint8_t*>(runtime->bindings[i].name), runtime->bindings[i].length, alignof(uint8_t));
  if (runtime->bindings) runtime->allocator->release(runtime->allocator->context, runtime->bindings, runtime->binding_capacity * sizeof(Binding), alignof(Binding));
  *runtime = {};
}
RuntimeStatus DefineValue(Runtime* r, const uint8_t* n, uint32_t l, const Value& v) { return Bind(r,n,l,v,nullptr); }
RuntimeStatus DefineFunction(Runtime* r, const uint8_t* n, uint32_t l, NativeFunction f) { Value value{}; return f ? Bind(r,n,l,value,f) : RuntimeStatus::kTypeError; }
RuntimeStatus Evaluate(Runtime* runtime, const Program& program, Value* result) {
  if (runtime == nullptr || runtime->allocator == nullptr || result == nullptr) return RuntimeStatus::kTypeError;
  runtime->evaluation_steps = 0; *result = {};
  for (uint32_t i = 0; i < program.forms.count; ++i) { RuntimeStatus status = EvalNode(runtime, program.forms.items[i], result); if (status != RuntimeStatus::kOk) return status; }
  return RuntimeStatus::kOk;
}
}
