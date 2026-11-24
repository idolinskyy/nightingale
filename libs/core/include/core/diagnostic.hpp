#pragma once

#include <string>
#include <vector>

namespace ngl::core {

struct Diagnostic {
  std::string message;
  int line = 1;
  int column = 1;
};

enum class RunStatus { Ok, Error, Stopped, Incomplete };

struct RunResult {
  RunStatus status = RunStatus::Ok;
  std::vector<Diagnostic> diagnostics;
};

[[nodiscard]] inline std::string formatDiagnostic(const Diagnostic &diagnostic) {
  return "Рядок " + std::to_string(diagnostic.line) + ", стовпець " +
         std::to_string(diagnostic.column) + ": " + diagnostic.message;
}

} // namespace ngl::core
