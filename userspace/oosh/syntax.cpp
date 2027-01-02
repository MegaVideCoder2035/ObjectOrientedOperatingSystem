#include "ooos/oosh_syntax.h"

#include <stddef.h>

namespace ooos::oosh {
namespace {
constexpr uint32_t kMaximumForms = 4096;
constexpr uint32_t kMaximumTokens = 65536;
constexpr uint32_t kMaximumSourceBytes = 1024 * 1024;

bool IsSpace(uint8_t c) { return c == ' ' || c == '\t' || c == '\r'; }
bool IsDigit(uint8_t c) { return c >= '0' && c <= '9'; }
bool IsWordByte(uint8_t c) {
  return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         IsDigit(c) || c == '_' || c == '-' || c == '.' || c == '/';
}

class Parser {
 public:
  Parser(const uint8_t* source, uint32_t size, void* memory, uint64_t capacity)
      : source_(source), size_(size), arena_(static_cast<uint8_t*>(memory)),
        capacity_(capacity) {}

  SyntaxStatus Run(Program* result) {
    while (true) {
      Token token{};
      SyntaxStatus status = Take(&token);
      if (status != SyntaxStatus::kOk) return status;
      if (token.kind == TokenKind::kEnd) return SyntaxStatus::kOk;
      if (++tokens_ > kMaximumTokens) return SyntaxStatus::kLimitExceeded;
      Node* form = nullptr;
      if (token.kind == TokenKind::kLet) {
        Token name{}, equal{};
        if (Take(&name) != SyntaxStatus::kOk || name.kind != TokenKind::kWord ||
            Take(&equal) != SyntaxStatus::kOk || equal.kind != TokenKind::kEqual)
          return SyntaxStatus::kUnexpectedToken;
        form = NewNode(Node::Kind::kLet, name);
        if (form == nullptr) return SyntaxStatus::kOutOfMemory;
        Node* value = nullptr;
        status = ParsePipeline(&value);
        if (status != SyntaxStatus::kOk) return status;
        if (!AddChild(form, value)) return SyntaxStatus::kOutOfMemory;
      } else {
        status = ParsePipelineFrom(token, &form);
        if (status != SyntaxStatus::kOk) return status;
      }
      if (result->forms.count == kMaximumForms) return SyntaxStatus::kLimitExceeded;
      if (!Append(&result->forms, form)) return SyntaxStatus::kOutOfMemory;
      Token end{};
      if (Take(&end) != SyntaxStatus::kOk || end.kind != TokenKind::kEnd)
        return SyntaxStatus::kUnexpectedToken;
    }
  }

 private:
  SyntaxStatus Take(Token* token) {
    if (has_lookahead_) { *token = lookahead_; has_lookahead_ = false; return SyntaxStatus::kOk; }
    return Lex(source_, size_, &offset_, &line_, &column_, token);
  }
  SyntaxStatus Peek(Token* token) {
    if (!has_lookahead_) {
      SyntaxStatus status = Lex(source_, size_, &offset_, &line_, &column_, &lookahead_);
      if (status != SyntaxStatus::kOk) return status;
      has_lookahead_ = true;
    }
    *token = lookahead_;
    return SyntaxStatus::kOk;
  }
  void* Allocate(uint64_t bytes, uint64_t alignment) {
    uint64_t aligned = (used_ + alignment - 1) & ~(alignment - 1);
    if (aligned > capacity_ || bytes > capacity_ - aligned) return nullptr;
    used_ = aligned + bytes;
    return arena_ + aligned;
  }
  Node* NewNode(Node::Kind kind, const Token& token) {
    auto* node = static_cast<Node*>(Allocate(sizeof(Node), alignof(Node)));
    if (node == nullptr) return nullptr;
    *node = {};
    node->kind = kind; node->line = token.line; node->column = token.column;
    node->integer = token.integer;
    node->length = token.length;
    if (token.length != 0) {
      auto* text = static_cast<uint8_t*>(Allocate(token.length, alignof(uint8_t)));
      if (text == nullptr) return nullptr;
      for (uint32_t i = 0; i < token.length; ++i) text[i] = token.text[i];
      node->text = text;
    }
    return node;
  }
  bool Append(NodeList* list, Node* child) {
    auto** items = static_cast<Node**>(Allocate((list->count + 1) * sizeof(Node*), alignof(Node*)));
    if (items == nullptr) return false;
    for (uint32_t i = 0; i < list->count; ++i) items[i] = list->items[i];
    items[list->count] = child;
    list->items = items;
    ++list->count;
    return true;
  }
  bool AddChild(Node* node, Node* child) { return Append(&node->children, child); }

  SyntaxStatus ParseAtom(Token token, Node** result) {
    Node::Kind kind;
    switch (token.kind) {
      case TokenKind::kString: kind = Node::Kind::kString; break;
      case TokenKind::kVariable: kind = Node::Kind::kVariable; break;
      case TokenKind::kInteger: kind = Node::Kind::kInteger; break;
      case TokenKind::kWord: {
        Token next{};
        SyntaxStatus status = Peek(&next);
        if (status != SyntaxStatus::kOk) return status;
        if (next.kind == TokenKind::kLeftParen) {
          Take(&next);
          Node* call = NewNode(Node::Kind::kCall, token);
          if (call == nullptr) return SyntaxStatus::kOutOfMemory;
          if (Peek(&next) != SyntaxStatus::kOk) return SyntaxStatus::kUnexpectedToken;
          if (next.kind != TokenKind::kRightParen) {
            while (true) {
              Token first{};
              if (Take(&first) != SyntaxStatus::kOk) return SyntaxStatus::kUnexpectedToken;
              Node* argument = nullptr;
              status = ParsePipelineFrom(first, &argument);
              if (status != SyntaxStatus::kOk || !AddChild(call, argument)) return status == SyntaxStatus::kOk ? SyntaxStatus::kOutOfMemory : status;
              if (Take(&next) != SyntaxStatus::kOk) return SyntaxStatus::kUnexpectedToken;
              if (next.kind == TokenKind::kRightParen) break;
              if (next.kind != TokenKind::kComma) return SyntaxStatus::kUnexpectedToken;
            }
          } else Take(&next);
          *result = call; return SyntaxStatus::kOk;
        }
        kind = Node::Kind::kString; break;
      }
      default: return SyntaxStatus::kExpectedExpression;
    }
    *result = NewNode(kind, token);
    return *result == nullptr ? SyntaxStatus::kOutOfMemory : SyntaxStatus::kOk;
  }
  SyntaxStatus ParsePipeline(Node** result) {
    Token first{};
    SyntaxStatus status = Take(&first);
    return status == SyntaxStatus::kOk ? ParsePipelineFrom(first, result) : status;
  }
  SyntaxStatus ParsePipelineFrom(Token first, Node** result) {
    NodeList stages{};
    Node* stage = nullptr;
    SyntaxStatus status;
    Token look{};
    if (first.kind == TokenKind::kWord && Peek(&look) == SyntaxStatus::kOk &&
        look.kind != TokenKind::kLeftParen && look.kind != TokenKind::kPipe &&
        look.kind != TokenKind::kEnd) {
      stage = NewNode(Node::Kind::kCall, first);
      if (stage == nullptr) return SyntaxStatus::kOutOfMemory;
      stage->command_form = true;
      while (Peek(&look) == SyntaxStatus::kOk && look.kind != TokenKind::kPipe &&
             look.kind != TokenKind::kEnd) {
        Take(&look);
        Node* argument = nullptr;
        status = ParseAtom(look, &argument);
        if (status != SyntaxStatus::kOk || !AddChild(stage, argument))
          return status == SyntaxStatus::kOk ? SyntaxStatus::kOutOfMemory : status;
      }
    } else {
      status = ParseAtom(first, &stage);
      if (status != SyntaxStatus::kOk) return status;
    }
    if (!Append(&stages, stage)) return SyntaxStatus::kOutOfMemory;
    Token token{};
    while (Peek(&token) == SyntaxStatus::kOk && token.kind == TokenKind::kPipe) {
      Take(&token);
      if (Take(&token) != SyntaxStatus::kOk) return SyntaxStatus::kExpectedExpression;
        status = ParseAtom(token, &stage);
      if (status != SyntaxStatus::kOk || !Append(&stages, stage)) return status == SyntaxStatus::kOk ? SyntaxStatus::kOutOfMemory : status;
    }
    if (stages.count == 1) { *result = stages.items[0]; return SyntaxStatus::kOk; }
    Token origin = first;
    Node* pipeline = NewNode(Node::Kind::kPipeline, origin);
    if (pipeline == nullptr) return SyntaxStatus::kOutOfMemory;
    pipeline->children = stages;
    *result = pipeline;
    return SyntaxStatus::kOk;
  }


  const uint8_t* source_; uint32_t size_, offset_ = 0, line_ = 1, column_ = 1;
  uint8_t* arena_; uint64_t capacity_, used_ = 0; uint32_t tokens_ = 0;
  bool has_lookahead_ = false; Token lookahead_{};
};
}  // namespace

SyntaxStatus Lex(const uint8_t* input, uint32_t length, uint32_t* offset,
                 uint32_t* line, uint32_t* column, Token* output) {
  if (input == nullptr || offset == nullptr || line == nullptr || column == nullptr || output == nullptr || *offset > length)
    return SyntaxStatus::kInvalidArgument;
  while (*offset < length) {
    uint8_t c = input[*offset];
    if (IsSpace(c)) { ++*offset; ++*column; continue; }
    if (c == '\n' || c == ';') { ++*offset; if (c == '\n') { ++*line; *column = 1; } else ++*column; *output = {}; output->kind = TokenKind::kEnd; output->line = *line; output->column = *column; return SyntaxStatus::kOk; }
    if (c == '#') { while (*offset < length && input[*offset] != '\n') { ++*offset; ++*column; } continue; }
    break;
  }
  *output = {}; output->line = *line; output->column = *column;
  if (*offset == length) { output->kind = TokenKind::kEnd; return SyntaxStatus::kOk; }
  uint32_t start = *offset; uint8_t c = input[(*offset)++]; ++*column;
  if (c == '|') output->kind = TokenKind::kPipe;
  else if (c == '=') output->kind = TokenKind::kEqual;
  else if (c == '(') output->kind = TokenKind::kLeftParen;
  else if (c == ')') output->kind = TokenKind::kRightParen;
  else if (c == ',') output->kind = TokenKind::kComma;
  else if (c == '$') { start = *offset; while (*offset < length && IsWordByte(input[*offset])) { ++*offset; ++*column; } if (start == *offset) return SyntaxStatus::kUnexpectedCharacter; output->kind = TokenKind::kVariable; }
  else if (c == '\'' || c == '"') { start = *offset; while (*offset < length && input[*offset] != c) { if (input[*offset] == '\\') return SyntaxStatus::kInvalidEscape; if (input[*offset] == '\n') return SyntaxStatus::kUnterminatedString; ++*offset; ++*column; } if (*offset == length) return SyntaxStatus::kUnterminatedString; output->kind = TokenKind::kString; output->text = input + start; output->length = *offset - start; ++*offset; ++*column; return SyntaxStatus::kOk; }
  else if (IsDigit(c) || (c == '-' && *offset < length && IsDigit(input[*offset]))) { bool negative = c == '-'; uint64_t value = 0; if (!negative) value = c - '0'; else { value = input[(*offset)++] - '0'; ++*column; } while (*offset < length && IsDigit(input[*offset])) { uint8_t d = input[(*offset)++] - '0'; ++*column; if (value > (UINT64_MAX - d) / 10) return SyntaxStatus::kInvalidInteger; value = value * 10 + d; } if ((!negative && value > INT64_MAX) || (negative && value > (uint64_t)INT64_MAX + 1)) return SyntaxStatus::kInvalidInteger; output->kind = TokenKind::kInteger; output->integer = negative ? (value == (uint64_t)INT64_MAX + 1 ? INT64_MIN : -(int64_t)value) : (int64_t)value; return SyntaxStatus::kOk; }
  else if (IsWordByte(c)) { while (*offset < length && IsWordByte(input[*offset])) { ++*offset; ++*column; } output->kind = *offset - start == 3 && input[start] == 'l' && input[start + 1] == 'e' && input[start + 2] == 't' ? TokenKind::kLet : TokenKind::kWord; }
  else return SyntaxStatus::kUnexpectedCharacter;
  output->text = input + start; output->length = *offset - start; return SyntaxStatus::kOk;
}

SyntaxStatus Parse(const uint8_t* input, uint32_t length, const Allocator& allocator, Program* output) {
  if (input == nullptr || output == nullptr || output->allocation != nullptr || allocator.allocate == nullptr || allocator.release == nullptr) return SyntaxStatus::kInvalidArgument;
  if (length > kMaximumSourceBytes) return SyntaxStatus::kLimitExceeded;
  uint64_t capacity = static_cast<uint64_t>(length) * 64 + 4096;
  void* memory = allocator.allocate(allocator.context, capacity, alignof(Node));
  if (memory == nullptr) return SyntaxStatus::kOutOfMemory;
  output->allocation = memory; output->allocation_size = capacity; output->forms = {};
  Parser parser(input, length, memory, capacity);
  SyntaxStatus status = parser.Run(output);
  if (status != SyntaxStatus::kOk) ReleaseProgram(allocator, output);
  return status;
}

void ReleaseProgram(const Allocator& allocator, Program* program) {
  if (program == nullptr || program->allocation == nullptr) return;
  allocator.release(allocator.context, program->allocation, program->allocation_size, alignof(Node));
  *program = {};
}
}  // namespace ooos::oosh
