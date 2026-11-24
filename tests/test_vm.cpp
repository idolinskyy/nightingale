#include <catch2/catch_test_macros.hpp>
#include <core/engine.hpp>

#include <atomic>
#include <sstream>
#include <string>

namespace {

ngl::core::RunResult run(std::string_view source, std::string &output,
                         std::istream *input = nullptr, const std::atomic<bool> *stop = nullptr) {
  std::ostringstream stream;
  ngl::core::Engine engine;
  const auto result = engine.run(source, stream, stop, input);
  output = stream.str();
  return result;
}

} // namespace

TEST_CASE("Arithmetic, print and a loop", "[vm]") {
  std::string output;
  const auto result = run("нехай x це 2 додати 2.\n"
                          "написати x.\n"
                          "для кожного числа від 1 до 3\n"
                          "  написати число.\n"
                          "кінець.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "4\n1\n2\n3\n");
}

TEST_CASE("Sample program prints the greeting, the range and the area", "[vm]") {
  constexpr std::string_view source = "// Привітання\n"
                                      "нехай ім'я це «Олена».\n"
                                      "\n"
                                      "якщо довжина імені більша за 3, тоді\n"
                                      "    написати «Привіт, », ім'я, «!».\n"
                                      "інакше\n"
                                      "    написати «Ім'я закоротке.».\n"
                                      "кінець.\n"
                                      "\n"
                                      "для кожного числа від 1 до 3\n"
                                      "    написати число.\n"
                                      "кінець.\n"
                                      "\n"
                                      "дія площа з шириною та висотою дає\n"
                                      "    повернути ширину помножити на висоту.\n"
                                      "кінець.\n"
                                      "\n"
                                      "нехай результат це площа з 4 та 5.\n"
                                      "написати результат.\n";
  std::string output;
  const auto result = run(source, output);
  if (result.status != ngl::core::RunStatus::Ok) {
    for (const auto &diagnostic : result.diagnostics) {
      INFO(ngl::core::formatDiagnostic(diagnostic));
    }
  }
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Привіт, Олена!\n1\n2\n3\n20\n");
}

TEST_CASE("Case forms of a name share one value", "[vm]") {
  std::string output;
  const auto result = run("нехай шириною це 4.\nнаписати ширину.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "4\n");
}

TEST_CASE("While, logic and lists", "[vm]") {
  std::string output;
  const auto result = run("нехай i це 0.\n"
                          "поки i менша за 3\n"
                          "  написати i.\n"
                          "  нехай i це i додати 1.\n"
                          "кінець.\n"
                          "якщо так і ні, тоді\n"
                          "  написати «ні».\n"
                          "інакше\n"
                          "  написати «інакше».\n"
                          "кінець.\n"
                          "нехай числа це список з 1, 2 та 3.\n"
                          "написати довжина числа.\n"
                          "написати числа.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "0\n1\n2\nінакше\n3\n[1, 2, 3]\n");
}

TEST_CASE("Read returns a line and length counts letters", "[vm]") {
  std::string output;
  std::istringstream input("Привіт\n");
  const auto result = run("нехай рядок це прочитати.\n"
                          "написати рядок.\n"
                          "написати довжина «Олена».\n",
                          output, &input);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Привіт\n5\n");
}

TEST_CASE("Unknown name, arity and division by zero are reported", "[vm]") {
  std::string output;
  auto result = run("написати невідоме.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(output.empty());
  REQUIRE(result.diagnostics.front().message.find("Невідоме") != std::string::npos);

  result = run("дія площа з шириною та висотою дає\n"
               "  повернути ширину.\n"
               "кінець.\n"
               "площа з 1.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("очікує") != std::string::npos);

  result = run("нехай x це 1 поділити на 0.\nнаписати x.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("Ділення на нуль") != std::string::npos);
}

TEST_CASE("Disassembler shows bytecode", "[vm]") {
  std::ostringstream stream;
  ngl::core::Engine engine;
  const auto result = engine.disassemble("нехай x це 2 додати 2.\n"
                                         "дія площа з шириною та висотою дає\n"
                                         "  повернути ширину помножити на висоту.\n"
                                         "кінець.\n",
                                         stream);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  const std::string text = stream.str();
  REQUIRE(text.find("ADD") != std::string::npos);
  REQUIRE(text.find("STORE_GLOBAL") != std::string::npos);
  REQUIRE(text.find("MUL") != std::string::npos);
  REQUIRE(text.find("RETURN") != std::string::npos);
  REQUIRE(text.find("дія площа") != std::string::npos);
}

TEST_CASE("Stop flag interrupts execution", "[vm]") {
  std::string output;
  const std::atomic<bool> stop{true};
  const auto result = run("поки так\n  нехай x це 1.\nкінець.\n", output, nullptr, &stop);
  REQUIRE(result.status == ngl::core::RunStatus::Stopped);
}

TEST_CASE("REPL session remembers names and waits for a block", "[vm]") {
  ngl::core::Engine engine;
  ngl::core::Session session;
  std::ostringstream stream;
  auto result = engine.evaluate("нехай x це 2.", session, stream);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  result = engine.evaluate("x додати 3.", session, stream);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  result = engine.evaluate("якщо так, тоді", session, stream);
  REQUIRE(result.status == ngl::core::RunStatus::Incomplete);
  result = engine.evaluate("написати «так».", session, stream);
  REQUIRE(result.status == ngl::core::RunStatus::Incomplete);
  result = engine.evaluate("кінець.", session, stream);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(stream.str() == "5\nтак\n");
}
