#include <catch2/catch_test_macros.hpp>
#include <core/engine.hpp>

#include "../libs/core/src/internal/names.hpp"

#include <atomic>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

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

TEST_CASE("Inclusive comparisons include equality and preserve logical not", "[vm]") {
  std::string output;
  const auto result = run("написати 2 не менша за 2, 1 не менше ніж 2.\n"
                          "написати 2 не більша за 2, 3 не більше ніж 2.\n"
                          "написати не 1 більша за 2.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "такні\nтакні\nтак\n");
}

TEST_CASE("Loop control targets the nearest loop", "[vm]") {
  std::string output;
  const auto result = run("для кожного i від 1 до 3\n"
                          "  якщо i дорівнює 2, тоді далі. кінець.\n"
                          "  для кожного j від 1 до 3\n"
                          "    якщо j дорівнює 2, тоді зупинити. кінець.\n"
                          "    написати i, j.\n"
                          "  кінець.\n"
                          "кінець.\n"
                          "нехай x це 0.\n"
                          "поки x менша за 3\n"
                          "  нехай x це x додати 1.\n"
                          "  якщо x менша за 3, тоді далі. кінець.\n"
                          "  написати x.\n"
                          "  зупинити.\n"
                          "кінець.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "11\n31\n3\n");
  for (const auto *source : {"зупинити.", "далі."}) {
    const auto invalid = run(source, output);
    REQUIRE(invalid.status == ngl::core::RunStatus::Error);
    REQUIRE(invalid.diagnostics.front().line == 1);
  }
}

TEST_CASE("Empty literal is a regular value", "[vm]") {
  std::string output;
  const auto result = run("нехай x це порожнє.\n"
                          "написати x, x дорівнює порожнє, не x.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "порожнєтактак\n");
}

TEST_CASE("List elements use one-based checked indices", "[vm]") {
  std::string output;
  auto result = run("нехай числа це список з 10, 20 та 30.\n"
                    "написати елемент 1 у числах, елемент 3 в числах.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1030\n");
  for (const auto *source :
       {"елемент 0 у список.", "елемент 2 у список з 1.", "елемент 1.5 у список з 1.",
        "елемент порожнє у список з 1.", "елемент 1 у 42."}) {
    result = run(source, output);
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    REQUIRE(result.diagnostics.front().line == 1);
  }
}

TEST_CASE("Element remains usable as a variable name", "[vm]") {
  std::string output;
  const auto result = run("нехай елемент це 4.\n"
                          "нехай дані це список з 9.\n"
                          "написати елемент, елемент 1 у дані.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "49\n");
}

TEST_CASE("Contextual words preserve existing names and explicit new constructs", "[vm]") {
  std::string output;
  const auto result = run("нехай далі це 4.\n"
                          "нехай зупинити це 5.\n"
                          "нехай прибрати це 6.\n"
                          "нехай порожнє це 7.\n"
                          "написати далі, зупинити, прибрати, порожнє, порожнє значення.\n"
                          "для кожного i від 1 до 4\n"
                          "  далі.\n"
                          "  якщо i дорівнює 2, тоді далі цикл. кінець.\n"
                          "  якщо i дорівнює 4, тоді зупинити цикл. кінець.\n"
                          "  написати i.\n"
                          "кінець.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "4567порожнє\n1\n3\n");
}

TEST_CASE("Contextual names work for actions and parameters", "[vm]") {
  std::string output;
  const auto result = run("дія елемент з прибрати та далі дає\n"
                          "  повернути прибрати додати далі.\n"
                          "кінець.\n"
                          "написати елемент з 2 та 3.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "5\n");
}

TEST_CASE("Contextual names retain expression and action behavior", "[vm]") {
  std::string output;
  auto result = run("нехай прибрати це 6.\n"
                    "прибрати додати 2.\n"
                    "написати прибрати додати 2.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "8\n");
  result = run("дія далі з елемент дає повернути елемент. кінець.\n"
               "дія порожнє дає повернути 7. кінець.\n"
               "написати далі з 4.\n"
               "написати порожнє.\n"
               "написати порожнє значення.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "4\n7\nпорожнє\n");
}

TEST_CASE("Contextual names persist in a REPL session", "[vm]") {
  ngl::core::Engine engine;
  ngl::core::Session session;
  std::ostringstream output;
  REQUIRE(engine.evaluate("нехай далі це 4.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("далі.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("нехай порожнє це 8.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("порожнє.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("порожнє значення.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("далі цикл.", session, output).status == ngl::core::RunStatus::Error);
  REQUIRE(output.str() == "4\n8\nпорожнє\n");
}

TEST_CASE("Contextual names work as loop counters and action parameters", "[vm]") {
  std::string output;
  const auto result = run("дія прибрати з зупинити та порожнє дає\n"
                          "  повернути зупинити додати порожнє.\n"
                          "кінець.\n"
                          "прибрати з 2 та 3.\n"
                          "написати прибрати з 4 та 5.\n"
                          "для кожного елемент від 1 до 2\n"
                          "  написати елемент.\n"
                          "кінець.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "9\n1\n2\n");
}

TEST_CASE("List changes append values and remove by index", "[vm]") {
  std::string output;
  auto result = run("нехай числа це список з 10 та 20.\n"
                    "нехай копія це числа.\n"
                    "додати 30 до списку числа.\n"
                    "прибрати 2 з списку числа.\n"
                    "написати копія.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "[10, 30]\n");
  for (const auto *source : {"прибрати 1 з списку список.", "додати 1 до списку 2.",
                             "нехай x це список. додати x до списку x."}) {
    result = run(source, output);
    REQUIRE(result.status == ngl::core::RunStatus::Error);
  }
}

TEST_CASE("Count and explicit conversions", "[vm]") {
  std::string output;
  auto result = run("нехай значення це список з 1 та 2.\n"
                    "нехай число це 7.\n"
                    "написати кількість значення, текст число, число «12.5».\n"
                    "написати число, число з «-3».\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "2712.5\n7-3\n");
  for (const auto *source : {"написати число «12x».", "написати число «».",
                             "написати число порожнє.", "написати кількість 3."}) {
    result = run(source, output);
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    REQUIRE(result.diagnostics.front().line == 1);
  }
}

TEST_CASE("List operations and loop control work in actions", "[vm]") {
  std::string output;
  const auto result = run("дія обробка з даними дає\n"
                          "  для кожного i від 1 до 3\n"
                          "    якщо i дорівнює 2, тоді далі. кінець.\n"
                          "    додати i до списку даними.\n"
                          "  кінець.\n"
                          "  повернути елемент 2 у даними.\n"
                          "кінець.\n"
                          "нехай дані це список.\n"
                          "написати обробка з дані.\n"
                          "написати дані.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "3\n[1, 3]\n");
}

TEST_CASE("List changes persist between REPL evaluations", "[vm]") {
  ngl::core::Engine engine;
  ngl::core::Session session;
  std::ostringstream output;
  REQUIRE(engine.evaluate("нехай дані це список.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("додати 4 до списку дані.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("прибрати 2 з списку дані.", session, output).status ==
          ngl::core::RunStatus::Error);
  REQUIRE(engine.evaluate("елемент 1 у дані.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(output.str() == "4\n");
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

TEST_CASE("Default example runs with and without input", "[vm]") {
  std::ifstream file(NIGHTINGALE_EXAMPLE_PATH, std::ios::binary);
  REQUIRE(file.is_open());
  std::string source{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  const std::string expected = "Ціни: [12, 5, 10]; кількість: 3.\n"
                               "Перша ціна: 12.\n"
                               "Сума вибраних цін: 22.\n"
                               "Коло: 1.\nКоло: 2.\n"
                               "Вартість: 24; решта: 6; половина: 12.\n"
                               "Покупку оплачено.\nЯрмарок відкрито.\n"
                               "Межі: так, так, так, так.\n"
                               "Порівняння: так, так, так.\n"
                               "Число: 42.5; текст: 24.\n"
                               "Примітка: порожнє; кошик: [].\n"
                               "До зустрічі!\nШлях: C:\\ярмарок; напис: \"Соловей\".\n";
  std::string output;
  auto result = run(source, output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Вітаю, Олена! Літер у вашому імені: 5.\n" + expected);

  const std::string setting = "нехай читати це ні.";
  const auto position = source.find(setting);
  REQUIRE(position != std::string::npos);
  source.replace(position, setting.size(), "нехай читати це так.");
  std::istringstream input("Іра\n");
  result = run(source, output, &input);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Як вас звати?\nВітаю, Іра! Літер у вашому імені: 3.\n" + expected);

  std::istringstream emptyInput;
  result = run(source, output, &emptyInput);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Як вас звати?\nВітаю, друже! Літер у вашому імені: 5.\n" + expected);
}

TEST_CASE("Case forms of a name share one value", "[vm]") {
  std::string output;
  const auto result = run("нехай шириною це 4.\nнаписати ширину.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "4\n");
}

TEST_CASE("Name resolver uses only unambiguous Ukrainian dictionary stems", "[vm]") {
  ngl::core::NameResolver resolver;
  REQUIRE_FALSE(resolver.stem("window").has_value());
  REQUIRE_FALSE(resolver.stem("$межа").has_value());
  REQUIRE_FALSE(resolver.stem("якщо").has_value());
  REQUIRE_FALSE(resolver.stem("словоxyz").has_value());
  REQUIRE_FALSE(resolver.stem("вигадокрайфлекс").has_value());
  if (resolver.hasDictionary()) {
    REQUIRE(resolver.stem("вікно") == std::optional<std::string>{"вікно"});
    REQUIRE(resolver.stem("ВІКОН") == std::optional<std::string>{"вікно"});
  } else {
    REQUIRE_FALSE(resolver.stem("вікно").has_value());
  }
}

TEST_CASE("Dictionary resolves declared names without changing unknown-name diagnostics", "[vm]") {
  ngl::core::NameResolver resolver;
  std::string output;
  if (!resolver.hasDictionary()) {
    const auto fallback = run("нехай вікно це 7.\nнаписати вікон.\n", output);
    REQUIRE(fallback.status == ngl::core::RunStatus::Error);
    REQUIRE(fallback.diagnostics.front().message.find("вікон") != std::string::npos);
    return;
  }
  auto result = run("нехай вікно це 7.\nнаписати вікон.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "7\n");
  result = run("написати вікон.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("вікон") != std::string::npos);
  result = run("нехай нога це 1.\nнехай ніг це 2.\nнаписати нозі.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("Неоднозначне") != std::string::npos);
  REQUIRE(result.diagnostics.front().message.find("нозі") != std::string::npos);
  REQUIRE(result.diagnostics.front().line == 3);
  result = run("нехай вікно це 7.\nнехай вікон це 9.\nнаписати вікно, вікон, вікнами.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "797\n");
  result = run("дія вікно дає повернути 4. кінець.\nнаписати вікон.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "4\n");
  result = run("дія змінити з вікно дає\n"
               "  нехай вікон це 5.\n"
               "  повернути вікно.\n"
               "кінець.\n"
               "написати змінити з 1.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1\n");
}

TEST_CASE("Existing declarations and suffix lookup stay compatible", "[vm]") {
  std::string output;
  auto result = run("нехай вікно це 7.\nнехай вікон це 9.\n"
                    "написати вікно, вікон, вікнами.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "797\n");
  result = run("дія змінити з вікно дає\n"
               "  нехай вікон це 5.\n"
               "  повернути вікно.\n"
               "кінець.\n"
               "написати змінити з 1.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1\n");
  result = run("дія вікно дає повернути 7. кінець.\n"
               "дія вікон дає повернути 9. кінець.\n"
               "написати вікно, вікон, вікнами.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "797\n");
  result = run("нехай вікно це 11.\n"
               "дія перевірка з вікон дає повернути вікнами. кінець.\n"
               "написати перевірка з 22.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "11\n");
}

TEST_CASE("Dictionary name lookup is safe across concurrent runs", "[vm]") {
  ngl::core::NameResolver resolver;
  if (!resolver.hasDictionary()) {
    REQUIRE_FALSE(resolver.stem("вікон").has_value());
    return;
  }
  constexpr std::size_t count = 4;
  std::vector<std::thread> threads;
  std::vector<ngl::core::RunResult> results(count);
  std::vector<std::string> outputs(count);
  for (std::size_t index = 0; index < count; ++index) {
    threads.emplace_back(
      [&, index] { results[index] = run("нехай вікно це 7.\nнаписати вікон.\n", outputs[index]); });
  }
  for (auto &thread : threads) {
    thread.join();
  }
  for (std::size_t index = 0; index < count; ++index) {
    REQUIRE(results[index].status == ngl::core::RunStatus::Ok);
    REQUIRE(outputs[index] == "7\n");
  }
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
