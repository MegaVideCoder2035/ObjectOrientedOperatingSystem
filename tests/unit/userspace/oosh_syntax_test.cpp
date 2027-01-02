#include "ooos/oosh_syntax.h"
#include "test_harness.h"

#include <cstdlib>

namespace {
void* Allocate(void*, uint64_t size, uint64_t) { return std::malloc(size); }
void Release(void*, void* ptr, uint64_t, uint64_t) { std::free(ptr); }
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
}  // namespace
int main() {
  const TestCase tests[] = {{"OOSH parse forms", ParseForms},
                            {"OOSH rejects malformed input", RejectMalformed},
                            {"OOSH accepts empty program", EmptyProgram}};
  return RunTests(tests, sizeof(tests) / sizeof(tests[0]));
}
