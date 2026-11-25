#include <catch2/catch_test_macros.hpp>
#include <core/lexer.hpp>

using ngl::core::TokenKind;

namespace {

void requireKind(const ngl::core::LexResult &result, std::size_t index, TokenKind kind) {
  REQUIRE(index < result.tokens.size());
  REQUIRE(result.tokens[index].kind == kind);
}

} // namespace

TEST_CASE("Lexer reads a simple sentence", "[lexer]") {
  const auto result = ngl::core::lex("нехай x це 1.");
  REQUIRE(result.diagnostics.empty());
  requireKind(result, 0, TokenKind::Let);
  requireKind(result, 1, TokenKind::Identifier);
  REQUIRE(result.tokens[1].text == "x");
  requireKind(result, 2, TokenKind::Is);
  requireKind(result, 3, TokenKind::Number);
  REQUIRE(result.tokens[3].number == 1);
  requireKind(result, 4, TokenKind::Period);
  requireKind(result, 5, TokenKind::End);
}

TEST_CASE("Decimal numbers use a dot or a comma without a space", "[lexer]") {
  const auto dotted = ngl::core::lex("нехай частка це 3.5.");
  REQUIRE(dotted.diagnostics.empty());
  requireKind(dotted, 3, TokenKind::Number);
  REQUIRE(dotted.tokens[3].number == 3.5);
  requireKind(dotted, 4, TokenKind::Period);
  const auto comma = ngl::core::lex("нехай частка це 3,5.");
  REQUIRE(comma.diagnostics.empty());
  requireKind(comma, 3, TokenKind::Number);
  REQUIRE(comma.tokens[3].text == "3,5");
  REQUIRE(comma.tokens[3].number == 3.5);
  requireKind(comma, 4, TokenKind::Period);
  const auto separated = ngl::core::lex("написати 1, 2.");
  requireKind(separated, 1, TokenKind::Number);
  requireKind(separated, 2, TokenKind::Comma);
  requireKind(separated, 3, TokenKind::Number);
}

TEST_CASE("Lexer keeps Ukrainian names and guillemet strings", "[lexer]") {
  const auto result = ngl::core::lex("нехай ім'я це «Олена».");
  REQUIRE(result.diagnostics.empty());
  REQUIRE(result.tokens[1].kind == TokenKind::Identifier);
  REQUIRE(result.tokens[1].text == "ім'я");
  REQUIRE(result.tokens[3].kind == TokenKind::String);
  REQUIRE(result.tokens[3].text == "Олена");
}

TEST_CASE("Lexer joins two-word operators and skips comments", "[lexer]") {
  const auto result = ngl::core::lex("// коментар\nЯкщо 2 помножити на 3 більша за 1.");
  REQUIRE(result.diagnostics.empty());
  requireKind(result, 0, TokenKind::If);
  requireKind(result, 1, TokenKind::Number);
  requireKind(result, 2, TokenKind::Mul);
  requireKind(result, 3, TokenKind::Number);
  requireKind(result, 4, TokenKind::Greater);
  requireKind(result, 5, TokenKind::Number);
  REQUIRE(ngl::core::isHighlightWord("Помножити"));
  REQUIRE_FALSE(ngl::core::isHighlightWord("Олена"));
}

TEST_CASE("Lexer reports an unterminated string", "[lexer]") {
  const auto result = ngl::core::lex("написати «привіт");
  REQUIRE_FALSE(result.diagnostics.empty());
  REQUIRE(result.diagnostics.front().message.find("Незакритий") != std::string::npos);
}

TEST_CASE("Lexer decodes escapes only in double-quoted strings", "[lexer]") {
  const auto result = ngl::core::lex(R"src("рядок\nдалі\\шлях\"лапки" «\n\\».)src");
  REQUIRE(result.diagnostics.empty());
  REQUIRE(result.tokens[0].text == "рядок\nдалі\\шлях\"лапки");
  REQUIRE(result.tokens[1].text == R"(\n\\)");
  REQUIRE(ngl::core::isHighlightWord("порожнє"));
  REQUIRE(ngl::core::isHighlightWord("прибрати"));
  REQUIRE(ngl::core::isHighlightWord("кількість"));
  REQUIRE(ngl::core::isHighlightWord("Довжина"));
  REQUIRE(ngl::core::isHighlightWord("прочитати"));
  REQUIRE(ngl::core::isHighlightWord("запис"));
  REQUIRE(ngl::core::isHighlightWord("поле"));
  REQUIRE(ngl::core::isHighlightWord("літера"));
  REQUIRE_FALSE(ngl::core::isHighlightWord("номер"));
  REQUIRE_FALSE(ngl::core::isHighlightWord("файл"));
}

TEST_CASE("Lexer records exclusive source ends for Unicode and multiword tokens", "[lexer]") {
  const auto result = ngl::core::lex("написати «Їжак».\n2 не // коментар\n менша за 3.");
  REQUIRE(result.diagnostics.empty());
  const auto &text = result.tokens[1];
  REQUIRE(text.kind == TokenKind::String);
  REQUIRE(text.line == 1);
  REQUIRE(text.column == 10);
  REQUIRE(text.endLine == 1);
  REQUIRE(text.endColumn == 16);
  const auto &comparison = result.tokens[4];
  REQUIRE(comparison.kind == TokenKind::GreaterEqual);
  REQUIRE(comparison.line == 2);
  REQUIRE(comparison.column == 3);
  REQUIRE(comparison.endLine == 3);
  REQUIRE(comparison.endColumn == 10);
  REQUIRE(result.tokens.back().endColumn == result.tokens.back().column);
}

TEST_CASE("Lexer reads symbolic operators without replacing word operators", "[lexer]") {
  const auto symbols = ngl::core::lex("нехай x це 2**3 + 1 >= 8 і 5 % 2 != 0.");
  REQUIRE(symbols.diagnostics.empty());
  requireKind(symbols, 3, TokenKind::Number);
  requireKind(symbols, 4, TokenKind::Pow);
  requireKind(symbols, 6, TokenKind::Add);
  requireKind(symbols, 8, TokenKind::GreaterEqual);
  requireKind(symbols, 12, TokenKind::Rem);
  requireKind(symbols, 14, TokenKind::NotEqual);

  const auto words = ngl::core::lex("якщо 2 помножити на 3 більша за 1.");
  REQUIRE(words.diagnostics.empty());
  requireKind(words, 2, TokenKind::Mul);
  requireKind(words, 4, TokenKind::Greater);

  const auto hyphenated = ngl::core::lex("нехай шлях-файла це 1.");
  REQUIRE(hyphenated.diagnostics.empty());
  REQUIRE(hyphenated.tokens[1].kind == TokenKind::Identifier);
  REQUIRE(hyphenated.tokens[1].text == "шлях-файла");
}

TEST_CASE("Lexer reports a number that does not fit", "[lexer]") {
  const auto result = ngl::core::lex("нехай x це " + std::string(400, '9') + ".");
  REQUIRE_FALSE(result.diagnostics.empty());
  REQUIRE(result.diagnostics.front().message.find("не вміщується") != std::string::npos);
}
