#ifndef OOOS_USERSPACE_OOSH_RUNTIME_H_
#define OOOS_USERSPACE_OOSH_RUNTIME_H_

#include "ooos/oosh_syntax.h"

namespace ooos::oosh {
enum class ValueKind : uint8_t { kNull, kBoolean, kInteger, kString, kList };
struct Value { ValueKind kind; bool boolean; int64_t integer; const uint8_t* bytes; uint32_t length; const Value* items; uint32_t count; };
enum class RuntimeStatus : uint8_t { kOk, kUndefinedName, kNotCallable, kOutOfMemory, kTypeError, kCallbackError, kLimitExceeded };
struct Runtime;
using NativeFunction = RuntimeStatus (*)(Runtime*, const Value*, uint32_t, Value*);
struct Binding { const uint8_t* name; uint32_t length; Value value; NativeFunction function; };
struct Runtime {
  const Allocator* allocator;
  Binding* bindings;
  uint32_t binding_count;
  uint32_t binding_capacity;
  uint32_t evaluation_steps;
  void* context;
};

void InitializeRuntime(Runtime* runtime, const Allocator* allocator,
                       void* context = nullptr);
void DestroyRuntime(Runtime* runtime);
RuntimeStatus DefineValue(Runtime* runtime, const uint8_t* name,
                          uint32_t length, const Value& value);
RuntimeStatus DefineFunction(Runtime* runtime, const uint8_t* name,
                             uint32_t length, NativeFunction function);
RuntimeStatus Evaluate(Runtime* runtime, const Program& program, Value* result);
}
#endif
