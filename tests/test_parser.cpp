#include <catch2/catch_test_macros.hpp>
#include <core/parser.hpp>

TEST_CASE("Parser builds a let and a sum", "[parser]") {
  const auto result = ngl::core::parse("нехай x це 2 додати 2.");
  REQUIRE(result.diagnostics.empty());
  REQUIRE(ngl::core::dumpProgram(result.program) == "нехай x\n"
                                                    "  додати\n"
                                                    "    число 2\n"
                                                    "    число 2\n");
}

TEST_CASE("Parser builds a conditional", "[parser]") {
  const auto result = ngl::core::parse("якщо так, тоді\n"
                                       "  написати «так».\n"
                                       "інакше\n"
                                       "  написати «ні».\n"
                                       "кінець.\n");
  REQUIRE(result.diagnostics.empty());
  REQUIRE(ngl::core::dumpProgram(result.program) == "якщо\n"
                                                    "  так\n"
                                                    "тоді\n"
                                                    "  написати\n"
                                                    "    текст «так»\n"
                                                    "інакше\n"
                                                    "  написати\n"
                                                    "    текст «ні»\n");
}

TEST_CASE("Parser builds a call and a list", "[parser]") {
  const auto result = ngl::core::parse("нехай числа це список з 1, 2 та 3.\n"
                                       "площа з 4 та 5.\n");
  REQUIRE(result.diagnostics.empty());
  REQUIRE(ngl::core::dumpProgram(result.program) == "нехай числа\n"
                                                    "  список\n"
                                                    "    число 1\n"
                                                    "    число 2\n"
                                                    "    число 3\n"
                                                    "вираз\n"
                                                    "  виклик площа\n"
                                                    "    число 4\n"
                                                    "    число 5\n");
}

TEST_CASE("Parser keeps an unfinished block incomplete", "[parser]") {
  const auto result = ngl::core::parse("якщо так, тоді\n", true);
  REQUIRE(result.incomplete);
  REQUIRE(result.diagnostics.empty());
}

TEST_CASE("Parser recovers after a stray block end and reports later errors", "[parser]") {
  const auto result = ngl::core::parse("кінець.\nнехай x це .\nнехай y це .\n");
  REQUIRE(result.diagnostics.size() == 3);
  REQUIRE(result.diagnostics[0].line == 1);
  REQUIRE(result.diagnostics[1].line == 2);
  REQUIRE(result.diagnostics[2].line == 3);
}

TEST_CASE("AST spans cover grouped multiline expressions and their statements", "[parser]") {
  const auto result = ngl::core::parse("нехай x це (2 додати\n  3).\n");
  REQUIRE(result.diagnostics.empty());
  REQUIRE(result.program.statements.size() == 1);
  const auto &statement = *result.program.statements.front();
  REQUIRE(statement.span.startLine == 1);
  REQUIRE(statement.span.startColumn == 1);
  REQUIRE(statement.span.endLine == 2);
  REQUIRE(statement.span.endColumn == 6);
  REQUIRE(statement.expr != nullptr);
  REQUIRE(statement.expr->span.startLine == 1);
  REQUIRE(statement.expr->span.startColumn == 12);
  REQUIRE(statement.expr->span.endLine == 2);
  REQUIRE(statement.expr->span.endColumn == 5);
  REQUIRE(statement.expr->kids[1]->span.startLine == 2);
  REQUIRE(statement.expr->kids[1]->span.startColumn == 3);
  REQUIRE(statement.expr->kids[1]->span.endColumn == 4);
}

TEST_CASE("Intermediate binary expressions retain their own source spans", "[parser]") {
  const auto result = ngl::core::parse("написати 1 додати 2 додати 3.");
  REQUIRE(result.diagnostics.empty());
  const auto &expression = *result.program.statements.front()->args.front();
  REQUIRE(expression.span.startColumn == 10);
  REQUIRE(expression.span.endColumn == 29);
  REQUIRE(expression.kids.front()->span.startColumn == 10);
  REQUIRE(expression.kids.front()->span.endColumn == 20);
}

TEST_CASE("Lexer errors do not hide later parser errors", "[parser]") {
  const auto result = ngl::core::parse("нехай x це @.\nнехай y це .\n");
  REQUIRE(result.diagnostics.size() >= 2);
  REQUIRE(result.diagnostics.front().line == 1);
  REQUIRE(result.diagnostics.front().message.find("Неочікуваний символ") != std::string::npos);
  REQUIRE(result.diagnostics.back().line == 2);
  REQUIRE(result.diagnostics.back().span.startLine == 2);
  REQUIRE(result.diagnostics.back().span.startColumn == 12);
}

TEST_CASE("Parser builds loops, actions, records and includes", "[parser]") {
  const auto loop = ngl::core::parse("для кожного числа від 1 до 2\n"
                                     "  написати число.\n"
                                     "кінець.\n");
  REQUIRE(loop.diagnostics.empty());
  REQUIRE(ngl::core::dumpProgram(loop.program) == "для числа\n"
                                                   "  число 1\n"
                                                   "  число 2\n"
                                                   "  написати\n"
                                                   "    ім'я число\n");

  const auto wait = ngl::core::parse("поки так\n"
                                     "  зупинити.\n"
                                     "кінець.\n");
  REQUIRE(wait.diagnostics.empty());
  REQUIRE(ngl::core::dumpProgram(wait.program) == "поки\n"
                                                  "  так\n"
                                                  "  зупинити\n");

  const auto action = ngl::core::parse("дія площа з шириною та висотою дає\n"
                                       "  повернути ширина * висота.\n"
                                       "кінець.\n");
  REQUIRE(action.diagnostics.empty());
  REQUIRE(ngl::core::dumpProgram(action.program) == "дія площа з шириною висотою\n"
                                                    "  повернути\n"
                                                    "    помножити\n"
                                                    "      ім'я ширина\n"
                                                    "      ім'я висота\n");

  const auto record = ngl::core::parse("нехай точка це запис з x 1 та y 2.\n");
  REQUIRE(record.diagnostics.empty());
  REQUIRE(ngl::core::dumpProgram(record.program) == "нехай точка\n"
                                                    "  запис\n"
                                                    "    x\n"
                                                    "      число 1\n"
                                                    "    y\n"
                                                    "      число 2\n");

  const auto included = ngl::core::parse("включити «бік.слв».\n");
  REQUIRE(included.diagnostics.empty());
  REQUIRE(ngl::core::dumpProgram(included.program) == "включити бік.слв\n");
}

TEST_CASE("Parser reports a missing period and an unfinished action", "[parser]") {
  const auto missing = ngl::core::parse("написати 1\n");
  REQUIRE_FALSE(missing.diagnostics.empty());
  REQUIRE(missing.diagnostics.front().line == 2);
  REQUIRE(missing.diagnostics.front().message.find("Очікувалося") != std::string::npos);

  const auto unfinished = ngl::core::parse("дія приклад дає\n", true);
  REQUIRE(unfinished.incomplete);
  REQUIRE(unfinished.diagnostics.empty());
}
