#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace ngl::core {

struct SourceSpan {
  int startLine = 1;
  int startColumn = 1;
  int endLine = 1;
  int endColumn = 1;
};

struct Diagnostic {
  std::string message;
  int line = 1;
  int column = 1;
  SourceSpan span;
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
};

enum class RunStatus { Ok, Error, Stopped, Incomplete };

struct RunResult {
  RunStatus status = RunStatus::Ok;
  std::vector<Diagnostic> diagnostics;
  std::vector<Symbol> symbols;
};

[[nodiscard]] inline std::string formatDiagnostic(const Diagnostic &diagnostic) {
  std::string formatted = "Рядок " + std::to_string(diagnostic.line) + ", стовпець " +
                          std::to_string(diagnostic.column) + ": " + diagnostic.message;
  if (diagnostic.span.startLine != diagnostic.span.endLine ||
      diagnostic.span.startColumn != diagnostic.span.endColumn) {
    formatted += " [діапазон " + std::to_string(diagnostic.span.startLine) + ":" +
                 std::to_string(diagnostic.span.startColumn) + "-" +
                 std::to_string(diagnostic.span.endLine) + ":" +
                 std::to_string(diagnostic.span.endColumn) + "]";
  }
  return formatted;
}

} // namespace ngl::core
