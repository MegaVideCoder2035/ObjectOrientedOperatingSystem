#include "ooos/oosh_syntax.h"
#include "ooos/oosh_runtime.h"
#include "test_harness.h"

#include <cstdlib>

namespace {
void* Allocate(void*, uint64_t size, uint64_t) { return std::malloc(size); }
void Release(void*, void* ptr, uint64_t, uint64_t) { std::free(ptr); }
struct FailingAllocator { uint32_t calls; uint32_t fail_at; };
void* AllocateSometimes(void* context, uint64_t size, uint64_t) {
  auto* state = static_cast<FailingAllocator*>(context);
  if (++state->calls == state->fail_at) return nullptr;
  return std::malloc(size);
}
void ReleaseSometimes(void*, void* ptr, uint64_t, uint64_t) { std::free(ptr); }
using ooos::oosh::Allocator;
using ooos::oosh::Node;
using ooos::oosh::Program;
using ooos::oosh::SyntaxStatus;

int ParseForms() {
  const uint8_t source[] = "let files = ls(\"/boot\")\nls /boot | names | sort";
  Allocator allocator{nullptr, Allocate, Release}; Program program{};
  OOOS_CHECK(ooos::oosh::Parse(source, sizeof(source) - 1, allocator, &program) == SyntaxStatus::kOk);
  OOOS_CHECK(program.forms.count == 2);
  OOOS_CHECK(program.forms.items[0]->kind == Node::Kind::kLet);
  OOOS_CHECK(program.forms.items[0]->children.items[0]->kind == Node::Kind::kCall);
  OOOS_CHECK(program.forms.items[1]->kind == Node::Kind::kPipeline);
  OOOS_CHECK(program.forms.items[1]->children.count == 3);
  ooos::oosh::ReleaseProgram(allocator, &program);
  OOOS_CHECK(program.allocation == nullptr);
  return 0;
}
int RejectMalformed() {
  Allocator allocator{nullptr, Allocate, Release}; Program program{};
  const uint8_t source[] = "let x = \"unfinished";
  OOOS_CHECK(ooos::oosh::Parse(source, sizeof(source) - 1, allocator, &program) == SyntaxStatus::kUnterminatedString);
  OOOS_CHECK(program.allocation == nullptr);
  const uint8_t bad_call[] = "f(1 2)";
  OOOS_CHECK(ooos::oosh::Parse(bad_call, sizeof(bad_call) - 1, allocator, &program) == SyntaxStatus::kUnexpectedToken);
  return 0;
}
int EmptyProgram() {
  const uint8_t source[] = "# comment\n";
  Allocator allocator{nullptr, Allocate, Release}; Program program{};
  OOOS_CHECK(ooos::oosh::Parse(source, sizeof(source) - 1, allocator, &program) == SyntaxStatus::kOk);
  OOOS_CHECK(program.forms.count == 0);
  ooos::oosh::ReleaseProgram(allocator, &program);
  return 0;
}
int NestedExpressions() {
  Allocator allocator{nullptr, Allocate, Release}; Program program{};
  const uint8_t source[] = "outer(inner(7), $answer) | finish(inner(8))";
  OOOS_CHECK(ooos::oosh::Parse(source, sizeof(source) - 1, allocator, &program) == SyntaxStatus::kOk);
  OOOS_CHECK(program.forms.count == 1);
  auto* pipe = program.forms.items[0];
  OOOS_CHECK(pipe->kind == Node::Kind::kPipeline && pipe->children.count == 2);
  OOOS_CHECK(pipe->children.items[0]->children.items[0]->kind == Node::Kind::kCall);
  OOOS_CHECK(pipe->children.items[1]->children.items[0]->kind == Node::Kind::kCall);
  ooos::oosh::ReleaseProgram(allocator, &program);
  return 0;
}
ooos::oosh::RuntimeStatus Add(ooos::oosh::Runtime*, const ooos::oosh::Value* args,
                              uint32_t count, ooos::oosh::Value* result) {
  if (count != 2 || args[0].kind != ooos::oosh::ValueKind::kInteger ||
      args[1].kind != ooos::oosh::ValueKind::kInteger)
    return ooos::oosh::RuntimeStatus::kTypeError;
  *result = {}; result->kind = ooos::oosh::ValueKind::kInteger;
  result->integer = args[0].integer + args[1].integer;
  return ooos::oosh::RuntimeStatus::kOk;
}
int EvaluateNestedCalls() {
  Allocator allocator{nullptr, Allocate, Release}; Program program{};
  const uint8_t source[] = "add(2, add(3, 4))";
  OOOS_CHECK(ooos::oosh::Parse(source, sizeof(source) - 1, allocator, &program) == SyntaxStatus::kOk);
  ooos::oosh::Runtime runtime{}; ooos::oosh::InitializeRuntime(&runtime, &allocator);
  OOOS_CHECK(ooos::oosh::DefineFunction(&runtime, reinterpret_cast<const uint8_t*>("add"), 3, Add) == ooos::oosh::RuntimeStatus::kOk);
  ooos::oosh::Value result{};
  OOOS_CHECK(ooos::oosh::Evaluate(&runtime, program, &result) == ooos::oosh::RuntimeStatus::kOk);
  OOOS_CHECK(result.kind == ooos::oosh::ValueKind::kInteger && result.integer == 9);
  ooos::oosh::DestroyRuntime(&runtime); ooos::oosh::ReleaseProgram(allocator, &program);
  return 0;
}
int AllocationFailureCleanup() {
  FailingAllocator state{0, 1};
  Allocator allocator{&state, AllocateSometimes, ReleaseSometimes};
  Program program{}; const uint8_t source[] = "let x = add(1, 2)";
  OOOS_CHECK(ooos::oosh::Parse(source, sizeof(source) - 1, allocator, &program) == SyntaxStatus::kOutOfMemory);
  OOOS_CHECK(program.allocation == nullptr && program.forms.count == 0);
  for (uint32_t fail_at = 1; fail_at <= 12; ++fail_at) {
    state.calls = 0; state.fail_at = fail_at;
    SyntaxStatus status = ooos::oosh::Parse(source, sizeof(source) - 1, allocator, &program);
    if (status == SyntaxStatus::kOutOfMemory) {
      OOOS_CHECK(program.allocation == nullptr && program.forms.count == 0);
    } else {
      OOOS_CHECK(status == SyntaxStatus::kOk);
      ooos::oosh::ReleaseProgram(allocator, &program);
    }
  }
  return 0;
}
}  // namespace
int main() {
  const TestCase tests[] = {{"OOSH parse forms", ParseForms},
                            {"OOSH rejects malformed input", RejectMalformed},
                            {"OOSH accepts empty program", EmptyProgram},
                            {"OOSH parses nested calls", NestedExpressions},
                            {"OOSH evaluates nested calls", EvaluateNestedCalls},
                            {"OOSH cleans up parser allocation failures", AllocationFailureCleanup}};
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
