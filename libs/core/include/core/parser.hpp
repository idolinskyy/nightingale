#pragma once

#include "core/ast.hpp"
#include "core/diagnostic.hpp"

#include <string>
#include <string_view>

namespace ngl::core {

struct ParseResult {
  ProgramAst program;
  std::vector<Diagnostic> diagnostics;
  std::vector<Symbol> symbols;
  bool incomplete = false;
};

[[nodiscard]] ParseResult parse(std::string_view source, bool allowIncomplete = false);
[[nodiscard]] std::string dumpProgram(const ProgramAst &program);

} // namespace ngl::core
