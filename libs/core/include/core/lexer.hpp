#pragma once

#include "core/diagnostic.hpp"
#include "core/token.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace ngl::core {

struct LexResult {
  std::vector<Token> tokens;
  std::vector<Diagnostic> diagnostics;
};

[[nodiscard]] LexResult lex(std::string_view source);
[[nodiscard]] bool isHighlightWord(std::string_view word);

} // namespace ngl::core
