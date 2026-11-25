#include "core/engine.hpp"

#include "core/lexer.hpp"
#include "core/parser.hpp"
#include "internal/unicode.hpp"

#include <algorithm>

namespace ngl::core {
namespace {

bool operatorWords(TokenKind kind) {
  return kind == TokenKind::Mul || kind == TokenKind::Div || kind == TokenKind::Greater ||
         kind == TokenKind::Less || kind == TokenKind::GreaterEqual ||
         kind == TokenKind::LessEqual || kind == TokenKind::NotEqual;
}

void appendIndent(std::u32string &result, int levels, const IndentStyle &style) {
  if (levels <= 0) {
    return;
  }
  if (style.tabs) {
    result.append(static_cast<std::size_t>(levels), U'\t');
    return;
  }
  const int width = std::clamp(style.spaces, 1, 16);
  result.append(static_cast<std::size_t>(levels) * static_cast<std::size_t>(width), U' ');
}

std::u32string formatLine(std::u32string_view line, int &indent, const IndentStyle &style) {
  const LexResult lexed = lex(toUtf8(line));
  std::vector<Token> tokens = lexed.tokens;
  if (!tokens.empty() && tokens.back().kind == TokenKind::End) {
    tokens.pop_back();
  }
  int lineIndent = indent;
  if (!tokens.empty() &&
      (tokens.front().kind == TokenKind::EndBlock || tokens.front().kind == TokenKind::Else)) {
    lineIndent = std::max(0, lineIndent - 1);
  }
  std::u32string result;
  std::size_t lastEnd = 0;
  if (!tokens.empty()) {
    appendIndent(result, lineIndent, style);
  }
  for (std::size_t index = 0; index < tokens.size(); ++index) {
    const Token &token = tokens[index];
    const auto start = static_cast<std::size_t>(token.column - 1);
    const auto end = static_cast<std::size_t>(token.endColumn - 1);
    if (index > 0 && token.kind != TokenKind::Period && token.kind != TokenKind::Comma &&
        token.kind != TokenKind::RightParen && tokens[index - 1].kind != TokenKind::LeftParen) {
      result.push_back(U' ');
    }
    const std::u32string_view raw = line.substr(start, end - start);
    if (operatorWords(token.kind)) {
      bool space = false;
      for (const char32_t character : raw) {
        if (character == U' ' || character == U'\t' || character == U'\r') {
          space = true;
        } else {
          if (space && !result.empty() && result.back() != U' ') {
            result.push_back(U' ');
          }
          space = false;
          result.push_back(character);
        }
      }
    } else {
      result.append(raw);
    }
    lastEnd = end;
    if (token.kind == TokenKind::EndBlock || token.kind == TokenKind::Else) {
      indent = std::max(0, indent - 1);
    }
    if (token.kind == TokenKind::If || token.kind == TokenKind::While ||
        token.kind == TokenKind::For || token.kind == TokenKind::Action ||
        token.kind == TokenKind::Else) {
      ++indent;
    }
  }
  const std::size_t comment = line.find(U"//", lastEnd);
  if (comment != std::u32string_view::npos) {
    if (tokens.empty()) {
      appendIndent(result, lineIndent, style);
    } else {
      result.push_back(U' ');
    }
    result.append(line.substr(comment));
  }
  return result;
}

} // namespace

FormatResult Engine::format(std::string_view source, IndentStyle style) const {
  if (style.spaces < 1 || style.spaces > 16) {
    style.spaces = 4;
  }
  FormatResult result;
  result.text = std::string(source);
  const ParseResult parsed = parse(source);
  if (!parsed.diagnostics.empty() || parsed.incomplete) {
    result.status = RunStatus::Error;
    result.diagnostics = parsed.diagnostics;
    return result;
  }
  bool valid = true;
  const std::u32string original = decodeUtf8(source, valid);
  if (!valid) {
    result.status = RunStatus::Error;
    result.diagnostics.push_back(
      Diagnostic{"Текст не є коректним UTF-8.", 1, 1, SourceSpan{1, 1, 1, 1}});
    return result;
  }
  std::u32string formatted;
  int indent = 0;
  std::size_t start = 0;
  while (start < original.size()) {
    const std::size_t newline = original.find(U'\n', start);
    const std::size_t end = newline == std::u32string::npos ? original.size() : newline;
    const bool carriageReturn = end > start && original[end - 1] == U'\r';
    formatted += formatLine(
      std::u32string_view(original).substr(start, end - start - (carriageReturn ? 1 : 0)), indent,
      style);
    if (carriageReturn) {
      formatted.push_back(U'\r');
    }
    if (newline == std::u32string::npos) {
      break;
    }
    formatted.push_back(U'\n');
    start = newline + 1;
  }
  const std::string candidate = toUtf8(formatted);
  const LexResult before = lex(source);
  const LexResult after = lex(candidate);
  if (!after.diagnostics.empty() || before.tokens.size() != after.tokens.size()) {
    result.status = RunStatus::Error;
    result.diagnostics.push_back(
      Diagnostic{"Не вдалося безпечно відформатувати текст.", 1, 1, {1, 1, 1, 1}});
    return result;
  }
  for (std::size_t index = 0; index < before.tokens.size(); ++index) {
    if (before.tokens[index].kind != after.tokens[index].kind ||
        before.tokens[index].text != after.tokens[index].text ||
        before.tokens[index].number != after.tokens[index].number) {
      result.status = RunStatus::Error;
      result.diagnostics.push_back(
        Diagnostic{"Не вдалося безпечно відформатувати текст.", 1, 1, {1, 1, 1, 1}});
      return result;
    }
  }
  result.text = candidate;
  return result;
}

} // namespace ngl::core