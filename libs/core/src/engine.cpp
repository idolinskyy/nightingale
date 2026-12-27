#include "core/engine.hpp"

#include "core/lexer.hpp"
#include "internal/names.hpp"
#include "internal/pipeline.hpp"
#include "internal/unicode.hpp"

#include <algorithm>
#include <ostream>
#include <vector>

namespace ngl::core {

struct Session::State {
  std::vector<CompiledFunction> functions;
  std::vector<std::string> globalNames;
  std::vector<std::string> fieldSymbols;
  std::vector<RecordShape> shapes;
  std::vector<FieldName> methodNames;
  std::vector<Value> globals;
  std::vector<bool> globalInitialized;
  std::string buffer;
};

Session::Session() : state_(std::make_unique<State>()) {}

Session::~Session() = default;

Session::Session(Session &&) noexcept = default;

Session &Session::operator=(Session &&) noexcept = default;

void Session::clearPending() { state_->buffer.clear(); }

bool Engine::dictionaryActive() const { return NameResolver{}.hasDictionary(); }

namespace {

RunResult fromCompile(const CompileResult &compiled) {
  RunResult result;
  result.diagnostics = compiled.diagnostics;
  result.symbols = compiled.symbols;
  for (const IncludeSite &site : compiled.includeSites) {
    if (std::find(result.included.begin(), result.included.end(), site.path) ==
        result.included.end()) {
      result.included.push_back(site.path);
    }
  }
  if (compiled.incomplete) {
    result.status = RunStatus::Incomplete;
  } else if (!compiled.ok) {
    result.status = RunStatus::Error;
  }
  return result;
}

RunResult fromExec(const ExecResult &executed) {
  RunResult result;
  result.status = executed.status;
  result.diagnostics = executed.diagnostics;
  return result;
}

} // namespace

RunResult Engine::check(std::string_view source, std::string_view entryPath) const {
  return fromCompile(compileSource(source, nullptr, nullptr, nullptr, false, false, entryPath));
}

std::vector<std::string> Engine::keywords() const { return completionWords(); }

std::optional<Symbol> Engine::declaration(std::string_view source, int line, int column,
                                          std::string_view entryPath) const {
  const LexResult lexed = lex(source);
  const Token *selected = nullptr;
  for (const Token &token : lexed.tokens) {
    const bool name = token.kind == TokenKind::Identifier || token.kind == TokenKind::Element ||
                      token.kind == TokenKind::Empty || token.kind == TokenKind::Break ||
                      token.kind == TokenKind::Continue || token.kind == TokenKind::Remove;
    if (name && token.line == line && token.endLine == line && token.column <= column &&
        column < token.endColumn) {
      selected = &token;
      break;
    }
  }
  if (selected == nullptr) {
    return std::nullopt;
  }
  const std::string entry = canonicalFilePath(entryPath);
  const CompileResult compiled =
    compileSource(source, nullptr, nullptr, nullptr, false, false, entry);
  const auto visibleInclude = [&](const std::string &path) {
    for (const IncludeSite &site : compiled.includeSites) {
      if (site.path == path && site.from == entry && site.line < line) {
        return true;
      }
    }
    return false;
  };
  NameResolver names;
  const std::string folded = lowerUtf8(selected->text);
  const std::string key = nounKey(selected->text);
  const auto stems = names.stems(selected->text);
  const auto before = [line, column](const SourceSpan &position) {
    return position.startLine < line ||
           (position.startLine == line && position.startColumn <= column);
  };
  const auto inScope = [line, column](const SourceSpan &scope) {
    return (line > scope.startLine || (line == scope.startLine && column >= scope.startColumn)) &&
           (line < scope.endLine || (line == scope.endLine && column <= scope.endColumn));
  };
  for (int phase = 0; phase < 2; ++phase) {
    for (int group = 0; group < 3; ++group) {
      const Symbol *exact = nullptr;
      const Symbol *candidate = nullptr;
      bool ambiguous = false;
      for (const Symbol &symbol : compiled.symbols) {
        const bool action = symbol.kind == SymbolKind::Action;
        const bool otherFile = !symbol.path.empty() && symbol.path != entry;
        if (otherFile && (symbol.local || !visibleInclude(symbol.path))) {
          continue;
        }
        const bool declaredBefore = otherFile || before(symbol.declaration);
        if ((group == 0 && (!symbol.local || !inScope(symbol.scope) || !declaredBefore)) ||
            (group == 1 && (symbol.local || action || !declaredBefore)) ||
            (group == 2 && (symbol.local || !action))) {
          continue;
        }
        if (phase == 0 && lowerUtf8(symbol.name) == folded) {
          if (exact == nullptr || action) {
            exact = &symbol;
          }
          continue;
        }
        bool matches = false;
        if (phase == 0) {
          matches = nounKey(symbol.name) == key;
        } else if (!stems.empty()) {
          int common = 0;
          for (const std::string &stem : names.stems(symbol.name)) {
            for (const std::string &query : stems) {
              if (stem == query) {
                ++common;
              }
            }
          }
          if (common > 1) {
            ambiguous = true;
          }
          matches = common == 1;
        }
        if (matches) {
          if (candidate != nullptr && nounKey(candidate->name) != nounKey(symbol.name)) {
            ambiguous = true;
          } else if (candidate == nullptr || action) {
            candidate = &symbol;
          }
        }
      }
      if (exact != nullptr) {
        return *exact;
      }
      if (ambiguous) {
        return std::nullopt;
      }
      if (candidate != nullptr) {
        return *candidate;
      }
    }
  }
  return std::nullopt;
}

RunResult Engine::run(std::string_view source, std::ostream &output, const std::atomic<bool> *stop,
                      std::istream *input, std::string_view entryPath, Drawing *drawing) const {
  const CompileResult compiled =
    compileSource(source, nullptr, nullptr, nullptr, false, false, entryPath);
  if (!compiled.ok) {
    return fromCompile(compiled);
  }
  std::vector<Value> globals(compiled.program.globalNames.size());
  return fromExec(execute(compiled.program, globals, output, input, stop, drawing));
}

namespace {

[[nodiscard]] bool instructionHasSourceSpan(const Instruction &instruction) {
  return instruction.line > 0 && (instruction.span.startLine > 0 || instruction.span.endLine > 0);
}

[[nodiscard]] bool programHasSourceSpans(const CompiledProgram &program) {
  for (const Instruction &instruction : program.main.code) {
    if (instructionHasSourceSpan(instruction)) {
      return true;
    }
  }
  for (const CompiledFunction &function : program.functions) {
    for (const Instruction &instruction : function.chunk.code) {
      if (instructionHasSourceSpan(instruction)) {
        return true;
      }
    }
  }
  return false;
}

} // namespace

RunResult Engine::runDebug(std::string_view source, std::ostream &output,
                           const DebugOptions &options, DebugCallback callback,
                           const std::atomic<bool> *stop, std::istream *input,
                           std::string_view entryPath, Drawing *drawing) const {
  const CompileResult compiled =
    compileSource(source, nullptr, nullptr, nullptr, false, false, entryPath);
  if (!compiled.ok) {
    return fromCompile(compiled);
  }
  std::vector<Value> globals(compiled.program.globalNames.size());
  return fromExec(executeDebug(compiled.program, globals, output, input, stop, options,
                               std::move(callback), drawing));
}

RunResult Engine::runDebugBytecode(std::string_view bytes, std::ostream &output,
                                   const DebugOptions &options, DebugCallback callback,
                                   const std::atomic<bool> *stop, std::istream *input,
                                   Drawing *drawing) const {
  const BytecodeImage image = decodeBytecode(bytes);
  if (!image.ok) {
    RunResult result;
    result.status = RunStatus::Error;
    result.message = image.message;
    return result;
  }
  if (!programHasSourceSpans(image.program)) {
    RunResult result;
    result.status = RunStatus::Error;
    result.message = "У зібраному файлі немає позицій джерела.";
    return result;
  }
  std::vector<Value> globals(image.program.globalNames.size());
  return fromExec(executeDebug(image.program, globals, output, input, stop, options,
                               std::move(callback), drawing));
}

RunResult Engine::evaluate(std::string_view line, Session &session, std::ostream &output,
                           const std::atomic<bool> *stop, std::istream *input,
                           Drawing *drawing) const {
  Session::State &state = *session.state_;
  state.buffer.append(line);
  if (state.buffer.empty() || state.buffer.back() != '\n') {
    state.buffer.push_back('\n');
  }
  const CompileResult compiled =
    compileSource(state.buffer, &state.functions, &state.globalNames, &state.fieldSymbols, true,
                  true, {}, &state.shapes, &state.methodNames);
  if (compiled.incomplete) {
    return fromCompile(compiled);
  }
  if (!compiled.ok) {
    state.buffer.clear();
    return fromCompile(compiled);
  }
  if (state.globals.size() < compiled.program.globalNames.size()) {
    state.globals.resize(compiled.program.globalNames.size());
  }
  if (state.globalInitialized.size() < state.globals.size()) {
    state.globalInitialized.resize(state.globals.size(), false);
  }
  RunResult result = fromExec(execute(compiled.program, state.globals, output, input, stop, drawing,
                                      &state.globalInitialized));
  state.functions = compiled.program.functions;
  state.globalNames = compiled.program.globalNames;
  state.globals.resize(state.globalNames.size());
  state.globalInitialized.resize(state.globalNames.size());
  while (!state.globalNames.empty() && !state.globalNames.back().empty() &&
         state.globalNames.back().front() == '$') {
    state.globalNames.pop_back();
    state.globals.pop_back();
    state.globalInitialized.pop_back();
  }
  state.fieldSymbols = compiled.program.fieldSymbols;
  state.shapes = compiled.program.shapes;
  state.methodNames = compiled.program.methodNames;
  state.buffer.clear();
  return result;
}

RunResult Engine::disassemble(std::string_view source, std::ostream &output,
                              std::string_view entryPath) const {
  const CompileResult compiled =
    compileSource(source, nullptr, nullptr, nullptr, false, false, entryPath);
  if (!compiled.ok) {
    return fromCompile(compiled);
  }
  output << ::ngl::core::disassemble(compiled.program);
  RunResult result;
  result.status = RunStatus::Ok;
  return result;
}

BytecodeResult Engine::buildBytecode(std::string_view source, std::string_view entryPath) const {
  const CompileResult compiled =
    compileSource(source, nullptr, nullptr, nullptr, false, false, entryPath);
  BytecodeResult result;
  result.diagnostics = compiled.diagnostics;
  if (!compiled.ok) {
    result.status = RunStatus::Error;
    return result;
  }
  result.bytes = encodeBytecode(compiled.program);
  if (result.bytes.empty()) {
    result.status = RunStatus::Error;
    result.message = "Зібраний файл завеликий.";
    return result;
  }
  result.status = RunStatus::Ok;
  return result;
}

RunResult Engine::runBytecode(std::string_view bytes, std::ostream &output,
                              const std::atomic<bool> *stop, std::istream *input,
                              Drawing *drawing) const {
  const BytecodeImage image = decodeBytecode(bytes);
  if (!image.ok) {
    RunResult result;
    result.status = RunStatus::Error;
    result.message = image.message;
    return result;
  }
  std::vector<Value> globals(image.program.globalNames.size());
  return fromExec(execute(image.program, globals, output, input, stop, drawing));
}

RunResult Engine::disassembleBytecode(std::string_view bytes, std::ostream &output) const {
  const BytecodeImage image = decodeBytecode(bytes);
  if (!image.ok) {
    RunResult result;
    result.status = RunStatus::Error;
    result.message = image.message;
    return result;
  }
  output << ::ngl::core::disassemble(image.program);
  RunResult result;
  result.status = RunStatus::Ok;
  return result;
}

BytecodeListing Engine::listBytecode(std::string_view bytes) const {
  const BytecodeImage image = decodeBytecode(bytes);
  BytecodeListing listing;
  if (!image.ok) {
    listing.status = RunStatus::Error;
    listing.message = image.message;
    return listing;
  }
  for (const ListingRow &row : bytecodeRows(image.program)) {
    listing.rows.push_back(BytecodeRow{row.text, row.hex});
  }
  return listing;
}

} // namespace ngl::core
