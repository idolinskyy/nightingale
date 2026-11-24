#pragma once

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

enum class RunStatus { Ok, Error, Stopped, Incomplete };

struct RunResult {
  RunStatus status = RunStatus::Ok;
  std::vector<Diagnostic> diagnostics;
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
