#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ngl::core {

struct SourceSpan {
  int startLine = 1;
  int startColumn = 1;
  int endLine = 1;
  int endColumn = 1;
};

struct CallFrame {
  std::string name;
  int line = 1;
  int column = 1;
  std::string path;
};

struct Diagnostic {
  Diagnostic() = default;
  Diagnostic(std::string messageText, int lineNumber, int columnNumber, SourceSpan sourceSpan,
             std::string pathText = {}, std::vector<CallFrame> callFrames = {})
      : message(std::move(messageText)), line(lineNumber), column(columnNumber), span(sourceSpan),
        path(std::move(pathText)), calls(std::move(callFrames)) {}

  std::string message;
  int line = 1;
  int column = 1;
  SourceSpan span;
  std::string path{};
  std::vector<CallFrame> calls;
};

enum class SymbolKind { Value, Action, Parameter, Record };

struct Symbol {
  std::string name;
  SymbolKind kind = SymbolKind::Value;
  SourceSpan declaration;
  SourceSpan scope;
  bool local = false;
  std::size_t arity = 0;
  std::vector<std::string> parameters;
  std::vector<std::string> members;
  std::string path{};
};

enum class RunStatus { Ok, Error, Stopped, Incomplete };

struct RunResult {
  RunStatus status = RunStatus::Ok;
  std::vector<Diagnostic> diagnostics;
  std::vector<Symbol> symbols;
  std::vector<std::string> included;
  std::string message;
};

struct DebugVariable {
  std::string name;
  std::string type;
  std::string value;
};

struct DebugFrame {
  std::string name;
  int line = 1;
  int callLine = 1;
  std::vector<DebugVariable> locals;
};

struct DebugSnapshot {
  int line = 1;
  int column = 1;
  std::string path;
  std::vector<DebugVariable> globals;
  std::vector<DebugFrame> stack;
};

enum class DebugCommand { Continue, StepSentence, StepInto, Stop };

struct DebugOptions {
  std::vector<int> breakpoints;
  bool stopOnStart = false;
};

using DebugCallback = std::function<DebugCommand(const DebugSnapshot &)>;

[[nodiscard]] inline std::string formatDiagnostic(const Diagnostic &diagnostic) {
  std::string formatted = diagnostic.path.empty() ? "Рядок " : diagnostic.path + ", рядок ";
  formatted += std::to_string(diagnostic.line) + ", стовпець " + std::to_string(diagnostic.column) +
               ": " + diagnostic.message;
  if (diagnostic.span.startLine != diagnostic.span.endLine ||
      diagnostic.span.startColumn != diagnostic.span.endColumn) {
    formatted += " [діапазон " + std::to_string(diagnostic.span.startLine) + ":" +
                 std::to_string(diagnostic.span.startColumn) + "-" +
                 std::to_string(diagnostic.span.endLine) + ":" +
                 std::to_string(diagnostic.span.endColumn) + "]";
  }
  for (const CallFrame &call : diagnostic.calls) {
    formatted += "\n  виклик з «" + call.name + "», ";
    if (!call.path.empty()) {
      formatted += call.path + ", ";
    }
    formatted += "рядок " + std::to_string(call.line) + ", стовпець " + std::to_string(call.column);
  }
  return formatted;
}

} // namespace ngl::core
