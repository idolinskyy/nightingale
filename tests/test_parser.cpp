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
