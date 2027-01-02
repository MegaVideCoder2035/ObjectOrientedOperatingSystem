#ifndef OOOS_USERSPACE_OOSH_SYNTAX_H_
#define OOOS_USERSPACE_OOSH_SYNTAX_H_

#include <stdint.h>

namespace ooos::oosh {

enum class TokenKind : uint8_t {
  kEnd, kWord, kString, kVariable, kInteger, kLet, kPipe, kEqual,
  kLeftParen, kRightParen, kComma, kError
};

struct Token {
  TokenKind kind;
  const uint8_t* text;
  uint32_t length;
  int64_t integer;
  uint32_t line;
  uint32_t column;
};

enum class SyntaxStatus : uint8_t {
  kOk, kInvalidArgument, kUnexpectedCharacter, kUnterminatedString,
  kInvalidEscape, kInvalidInteger, kUnexpectedToken, kExpectedExpression,
  kOutOfMemory, kLimitExceeded
};

struct Allocator {
  void* context;
  void* (*allocate)(void*, uint64_t, uint64_t);
  void (*release)(void*, void*, uint64_t, uint64_t);
};

struct Node;
struct NodeList { Node** items; uint32_t count; };
struct Node {
  enum class Kind : uint8_t { kInteger, kString, kVariable, kLet, kCall, kPipeline };
  Kind kind;
  uint32_t line;
  uint32_t column;
  const uint8_t* text;
  uint32_t length;
  int64_t integer;
  NodeList children;
  bool command_form;
};

struct Program { NodeList forms; void* allocation; uint64_t allocation_size; };

// Lex one token. The source and token text are borrowed from input.
SyntaxStatus Lex(const uint8_t* input, uint32_t length, uint32_t* offset,
                 uint32_t* line, uint32_t* column, Token* output);
// Parses command forms, expression calls, let bindings, and typed pipelines.
// All nodes and copied string data belong to Program and use the supplied allocator.
SyntaxStatus Parse(const uint8_t* input, uint32_t length,
                   const Allocator& allocator, Program* output);
void ReleaseProgram(const Allocator& allocator, Program* program);
// Uses the calling userspace runtime's malloc/free implementation.
Allocator LibcAllocator();

}  // namespace ooos::oosh

#endif
