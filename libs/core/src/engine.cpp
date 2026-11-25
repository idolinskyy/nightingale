#include "core/engine.hpp"

#include "core/lexer.hpp"
#include "internal/names.hpp"
#include "internal/pipeline.hpp"
#include "internal/unicode.hpp"

#include <ostream>
#include <vector>

namespace ngl::core {

struct Session::State {
  std::vector<CompiledFunction> functions;
  std::vector<std::string> globalNames;
  std::vector<std::string> fieldSymbols;
  std::vector<Value> globals;
  std::string buffer;
};

Session::Session() : state_(std::make_unique<State>()) {}

Session::~Session() = default;

Session::Session(Session &&) noexcept = default;

Session &Session::operator=(Session &&) noexcept = default;

void Session::clearPending() { state_->buffer.clear(); }

namespace {

RunResult fromCompile(const CompileResult &compiled) {
  RunResult result;
  result.diagnostics = compiled.diagnostics;
  result.symbols = compiled.symbols;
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

RunResult Engine::check(std::string_view source) const {
  return fromCompile(compileSource(source, nullptr, nullptr, nullptr, false, false));
}

std::vector<std::string> Engine::keywords() const { return completionWords(); }

std::optional<Symbol> Engine::declaration(std::string_view source, int line, int column) const {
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
    if (name && token.line == line && token.endLine == line && token.endColumn == column) {
      selected = &token;
    }
  }
  if (selected == nullptr) {
    return std::nullopt;
  }
  const RunResult analyzed = check(source);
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
      for (const Symbol &symbol : analyzed.symbols) {
        const bool action = symbol.kind == SymbolKind::Action;
        if ((group == 0 &&
             (!symbol.local || !inScope(symbol.scope) || !before(symbol.declaration))) ||
            (group == 1 && (symbol.local || action || !before(symbol.declaration))) ||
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
                      std::istream *input) const {
  const CompileResult compiled = compileSource(source, nullptr, nullptr, nullptr, false, false);
  if (!compiled.ok) {
    return fromCompile(compiled);
  }
  std::vector<Value> globals(compiled.program.globalNames.size());
  return fromExec(execute(compiled.program, globals, output, input, stop));
}

RunResult Engine::runDebug(std::string_view source, std::ostream &output,
                           const DebugOptions &options, DebugCallback callback,
                           const std::atomic<bool> *stop, std::istream *input) const {
  const CompileResult compiled = compileSource(source, nullptr, nullptr, nullptr, false, false);
  if (!compiled.ok) {
    return fromCompile(compiled);
  }
  std::vector<Value> globals(compiled.program.globalNames.size());
  return fromExec(
    executeDebug(compiled.program, globals, output, input, stop, options, std::move(callback)));
}

RunResult Engine::evaluate(std::string_view line, Session &session, std::ostream &output,
                           const std::atomic<bool> *stop, std::istream *input) const {
  Session::State &state = *session.state_;
  state.buffer.append(line);
  if (state.buffer.empty() || state.buffer.back() != '\n') {
    state.buffer.push_back('\n');
  }
  const CompileResult compiled = compileSource(state.buffer, &state.functions, &state.globalNames,
                                               &state.fieldSymbols, true, true);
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
  RunResult result = fromExec(execute(compiled.program, state.globals, output, input, stop));
  state.functions = compiled.program.functions;
  state.globalNames = compiled.program.globalNames;
  state.fieldSymbols = compiled.program.fieldSymbols;
  state.buffer.clear();
  return result;
}

RunResult Engine::disassemble(std::string_view source, std::ostream &output) const {
  const CompileResult compiled = compileSource(source, nullptr, nullptr, nullptr, false, false);
  if (!compiled.ok) {
    return fromCompile(compiled);
  }
  output << ::ngl::core::disassemble(compiled.program);
  RunResult result;
  result.status = RunStatus::Ok;
  return result;
}

} // namespace ngl::core
