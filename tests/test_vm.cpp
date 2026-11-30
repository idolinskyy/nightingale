#include <catch2/catch_test_macros.hpp>
#include <core/engine.hpp>

#include "../libs/core/src/internal/names.hpp"
#include "../libs/core/src/internal/pipeline.hpp"

#include "../apps/gui/src/library_examples.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <zlib.h>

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

TEST_CASE("Symbolic operators keep word meaning, power and unary minus", "[vm]") {
  std::string output;
  const auto result = run("нехай площа це (2 + 2) * 3.\n"
                          "написати площа.\n"
                          "якщо 2 ** 3 ** 2 = 512 тоді\n"
                          "  написати так.\n"
                          "кінець.\n"
                          "якщо -2 ** 2 = -4 тоді\n"
                          "  написати так.\n"
                          "кінець.\n"
                          "якщо 5 % 2 = 1 і 8 >= 8 і 1 <> 2 тоді\n"
                          "  написати так.\n"
                          "кінець.\n"
                          "якщо 2 додати 2 = 4 тоді\n"
                          "  написати так.\n"
                          "кінець.\n"
                          "написати 10-3.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "12\nтак\nтак\nтак\nтак\n7\n");

  const auto zero = run("написати 1 / 0.\n", output);
  REQUIRE(zero.status == ngl::core::RunStatus::Error);
}

TEST_CASE("Bundled examples run and are listed in the library", "[vm]") {
  const std::filesystem::path directory{NIGHTINGALE_EXAMPLES_DIR};
  std::vector<std::string> files;
  for (const auto &entry : std::filesystem::directory_iterator(directory)) {
    if (entry.path().extension() == ".слв") {
      files.push_back(entry.path().filename().string());
    }
  }
  std::vector<std::string> listed;
  for (const LibraryExample &example : kLibraryExamples) {
    listed.emplace_back(example.file);
  }
  std::sort(files.begin(), files.end());
  std::sort(listed.begin(), listed.end());
  REQUIRE(files == listed);
  REQUIRE(files.size() >= 8);
  for (const std::string &file : files) {
    std::ifstream input(directory / file);
    const std::string source((std::istreambuf_iterator<char>(input)), {});
    std::ostringstream stream;
    ngl::core::Engine engine;
    const auto result = engine.run(source, stream, nullptr, nullptr, (directory / file).string());
    if (result.status != ngl::core::RunStatus::Ok) {
      for (const auto &diagnostic : result.diagnostics) {
        INFO(ngl::core::formatDiagnostic(diagnostic));
      }
    }
    REQUIRE(result.status == ngl::core::RunStatus::Ok);
    REQUIRE_FALSE(stream.str().empty());
  }
}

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

TEST_CASE("Engine checks source without executing it", "[vm]") {
  ngl::core::Engine engine;
  const auto checked = engine.check("нехай x це 1 поділити на 0.\n"
                                    "написати прочитати.\n"
                                    "поки так\nкінець.\n");
  REQUIRE(checked.status == ngl::core::RunStatus::Ok);
  REQUIRE(checked.diagnostics.empty());
  const auto invalid = engine.check("написати невідоме.\n");
  REQUIRE(invalid.status == ngl::core::RunStatus::Error);
  REQUIRE(invalid.diagnostics.front().message.find("невідоме") != std::string::npos);
  REQUIRE(invalid.diagnostics.front().line == 1);
  REQUIRE(invalid.diagnostics.front().span.startColumn == 10);
  REQUIRE(invalid.diagnostics.front().span.endColumn == 18);
}

TEST_CASE("Engine check exposes declarations and original action parameters", "[vm]") {
  ngl::core::Engine engine;
  const auto result = engine.check("нехай ім'я це «Олена».\n"
                                   "дія площа з шириною та висотою дає\n"
                                   "  нехай результат це ширину.\n"
                                   "  повернути результат.\n"
                                   "кінець.\n"
                                   "для кожного числа від 1 до 2 кінець.\n");
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(result.symbols.size() == 6);
  REQUIRE(result.symbols[0].name == "ім'я");
  REQUIRE(result.symbols[0].declaration.startLine == 1);
  REQUIRE(result.symbols[0].declaration.startColumn == 7);
  REQUIRE(result.symbols[1].kind == ngl::core::SymbolKind::Action);
  REQUIRE(result.symbols[1].name == "площа");
  REQUIRE(result.symbols[1].arity == 2);
  REQUIRE(result.symbols[1].parameters == std::vector<std::string>{"шириною", "висотою"});
  REQUIRE(result.symbols[2].kind == ngl::core::SymbolKind::Parameter);
  REQUIRE(result.symbols[2].local);
  REQUIRE(result.symbols[2].scope.startLine == 2);
  REQUIRE(result.symbols[2].scope.endLine == 5);
  REQUIRE(result.symbols[4].name == "результат");
  REQUIRE(result.symbols[4].local);
  REQUIRE(result.symbols[5].name == "числа");
  REQUIRE_FALSE(result.symbols[5].local);
}

TEST_CASE("Debug run stops at breakpoint and exposes globals", "[vm]") {
  ngl::core::Engine engine;
  ngl::core::DebugSnapshot paused;
  ngl::core::DebugOptions options;
  options.breakpoints = {2};
  std::ostringstream output;

  const auto result = engine.runDebug("нехай x це 10.\nнехай y це 20.\n", output, options,
                                      [&paused](const ngl::core::DebugSnapshot &snapshot) {
                                        paused = snapshot;
                                        return ngl::core::DebugCommand::Stop;
                                      });

  REQUIRE(result.status == ngl::core::RunStatus::Stopped);
  REQUIRE(paused.line == 2);
  const auto foundX =
    std::find_if(paused.globals.begin(), paused.globals.end(),
                 [](const ngl::core::DebugVariable &variable) { return variable.name == "x"; });
  REQUIRE(foundX != paused.globals.end());
  REQUIRE(foundX->value == "10");
}

TEST_CASE("Debug run stop-on-start pauses before the first instruction", "[vm]") {
  ngl::core::Engine engine;
  ngl::core::DebugSnapshot paused;
  ngl::core::DebugOptions options;
  options.stopOnStart = true;
  std::ostringstream output;

  const auto result = engine.runDebug("нехай x це 10.\nнаписати x.\n", output, options,
                                      [&paused](const ngl::core::DebugSnapshot &snapshot) {
                                        paused = snapshot;
                                        return ngl::core::DebugCommand::Stop;
                                      });

  REQUIRE(result.status == ngl::core::RunStatus::Stopped);
  REQUIRE(paused.line == 1);
  REQUIRE(output.str().empty());
}

TEST_CASE("Debug run step sentence advances to the next source line", "[vm]") {
  ngl::core::Engine engine;
  std::vector<int> pausedLines;
  ngl::core::DebugOptions options;
  options.stopOnStart = true;
  std::ostringstream output;

  const auto result = engine.runDebug("нехай x це 10.\nнехай y це 20.\n", output, options,
                                      [&pausedLines](const ngl::core::DebugSnapshot &snapshot) {
                                        pausedLines.push_back(snapshot.line);
                                        if (pausedLines.size() == 1) {
                                          return ngl::core::DebugCommand::StepSentence;
                                        }
                                        return ngl::core::DebugCommand::Stop;
                                      });

  REQUIRE(result.status == ngl::core::RunStatus::Stopped);
  REQUIRE(pausedLines == std::vector<int>{1, 2});
}

TEST_CASE("Continue runs until the next breakpoint", "[vm]") {
  ngl::core::Engine engine;
  std::vector<int> pausedLines;
  ngl::core::DebugOptions options;
  options.stopOnStart = true;
  options.breakpoints = {3};
  std::ostringstream output;

  const auto result =
    engine.runDebug("нехай x це 1.\nнехай y це 2.\nнаписати y.\n", output, options,
                    [&pausedLines](const ngl::core::DebugSnapshot &snapshot) {
                      pausedLines.push_back(snapshot.line);
                      if (pausedLines.size() == 1) {
                        return ngl::core::DebugCommand::Continue;
                      }
                      return ngl::core::DebugCommand::Stop;
                    });

  REQUIRE(result.status == ngl::core::RunStatus::Stopped);
  REQUIRE(pausedLines == std::vector<int>{1, 3});
  REQUIRE(output.str().empty());
}

TEST_CASE("Engine check exposes record fields", "[vm]") {
  ngl::core::Engine engine;
  const auto result = engine.check("нехай точка це запис з x 1 та y 2.\n");
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(result.symbols.size() == 1);
  REQUIRE(result.symbols.front().kind == ngl::core::SymbolKind::Record);
  REQUIRE(result.symbols.front().members == std::vector<std::string>{"x", "y"});
}

TEST_CASE("Declaration scopes remain distinct across actions and syntax errors", "[vm]") {
  ngl::core::Engine engine;
  const auto result = engine.check("дія перша з alpha дає\n"
                                   "  нехай localA це alpha.\n"
                                   "кінець.\n"
                                   "дія друга з beta дає\n"
                                   "  нехай localB це beta.\n"
                                   "кінець.\n"
                                   "нехай помилка це .\n");
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.symbols.size() == 7);
  REQUIRE(result.symbols[1].scope.startLine == 1);
  REQUIRE(result.symbols[1].scope.endLine == 3);
  REQUIRE(result.symbols[4].scope.startLine == 4);
  REQUIRE(result.symbols[4].scope.endLine == 6);
  REQUIRE(result.symbols[6].name == "помилка");
}

TEST_CASE("Engine resolves declaration positions using the language name rules", "[vm]") {
  ngl::core::Engine engine;
  const std::string source = "нехай шириною це 4.\n"
                             "дія площа з шириною дає\n"
                             "  повернути ширину.\n"
                             "кінець.\n"
                             "написати ширину.\n"
                             "написати площа з 3.\n";
  auto declaration = engine.declaration(source, 3, 14);
  REQUIRE(declaration.has_value());
  REQUIRE(declaration->kind == ngl::core::SymbolKind::Parameter);
  REQUIRE(declaration->declaration.startLine == 2);
  declaration = engine.declaration(source, 5, 14);
  REQUIRE(declaration.has_value());
  REQUIRE(declaration->kind == ngl::core::SymbolKind::Value);
  REQUIRE(declaration->declaration.startLine == 1);
  declaration = engine.declaration(source, 6, 12);
  REQUIRE(declaration.has_value());
  REQUIRE(declaration->kind == ngl::core::SymbolKind::Action);
  REQUIRE(declaration->declaration.startLine == 2);
  REQUIRE_FALSE(engine.declaration(source, 6, 1).has_value());
}

TEST_CASE("Engine supplies language keywords for completion", "[vm]") {
  ngl::core::Engine engine;
  const auto words = engine.keywords();
  REQUIRE(std::find(words.begin(), words.end(), "нехай") != words.end());
  REQUIRE(std::find(words.begin(), words.end(), "записати") != words.end());
  REQUIRE(std::find(words.begin(), words.end(), "прочитати файл") != words.end());
}

TEST_CASE("Formatter preserves strings, comments and program behavior", "[vm]") {
  ngl::core::Engine engine;
  const std::string source = "нехай   x  це  2.\n"
                             "якщо  x більша    за 1,тоді\n"
                             "написати  «а  // б»,x. // коментар  з пробілами\n"
                             "інакше\nнаписати \"a  b\".\nкінець.\n";
  const auto formatted = engine.format(source);
  REQUIRE(formatted.status == ngl::core::RunStatus::Ok);
  REQUIRE(formatted.text == "нехай x це 2.\n"
                            "якщо x більша за 1, тоді\n"
                            "    написати «а  // б», x. // коментар  з пробілами\n"
                            "інакше\n    написати \"a  b\".\nкінець.\n");
  REQUIRE(engine.format(formatted.text).text == formatted.text);
  ngl::core::IndentStyle tabs;
  tabs.tabs = true;
  const auto withTabs = engine.format("якщо x тоді\nнаписати x.\nкінець.\n", tabs);
  REQUIRE(withTabs.status == ngl::core::RunStatus::Ok);
  REQUIRE(withTabs.text == "якщо x тоді\n\tнаписати x.\nкінець.\n");
  ngl::core::IndentStyle two;
  two.spaces = 2;
  const auto narrow = engine.format("якщо x тоді\nнаписати x.\nкінець.\n", two);
  REQUIRE(narrow.text == "якщо x тоді\n  написати x.\nкінець.\n");
  std::string before;
  std::string after;
  REQUIRE(run(source, before).status == ngl::core::RunStatus::Ok);
  REQUIRE(run(formatted.text, after).status == ngl::core::RunStatus::Ok);
  REQUIRE(before == "а  // б2\n");
  REQUIRE(after == before);
  const auto invalid = engine.format("нехай x це .\n");
  REQUIRE(invalid.status == ngl::core::RunStatus::Error);
  REQUIRE(invalid.text == "нехай x це .\n");
}

TEST_CASE("Formatter preserves CRLF and operators split by comments", "[vm]") {
  ngl::core::Engine engine;
  const std::string source = "якщо  2 не // примітка  з пробілами\r\n"
                             "  менша   за 2, тоді\r\n"
                             "написати «так».\r\n"
                             "кінець.\r\n";
  const auto formatted = engine.format(source);
  REQUIRE(formatted.status == ngl::core::RunStatus::Ok);
  REQUIRE(formatted.text.find("// примітка  з пробілами\r\n") != std::string::npos);
  REQUIRE(formatted.text.find("    написати «так».\r\n") != std::string::npos);
  std::string output;
  REQUIRE(run(formatted.text, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "так\n");
}

TEST_CASE("Built-in endings still match a name without a dictionary", "[names]") {
  REQUIRE(ngl::core::nounKey("імені") == ngl::core::nounKey("ім'я"));
  REQUIRE(ngl::core::nounKey("ширину") == ngl::core::nounKey("шириною"));
}

TEST_CASE("Dictionary search prefers the environment pair over the build path", "[names]") {
  const auto directory = std::filesystem::temp_directory_path() / "nightingale-dict-search";
  std::filesystem::remove_all(directory);
  std::filesystem::create_directories(directory);
  const auto aff = directory / "uk_UA.aff";
  const auto dic = directory / "uk_UA.dic";
  {
    std::ofstream output(aff);
    output << "SET UTF-8\n";
  }
  {
    std::ofstream output(dic);
    output << "1\nслово\n";
  }
  const std::string affPath = aff.string();
  const std::string dicPath = dic.string();
  REQUIRE(setenv("NIGHTINGALE_HUNSPELL_AFF", affPath.c_str(), 1) == 0);
  REQUIRE(setenv("NIGHTINGALE_HUNSPELL_DIC", dicPath.c_str(), 1) == 0);
  const auto found = ngl::core::ukrainianDictionaryCandidates();
  unsetenv("NIGHTINGALE_HUNSPELL_AFF");
  unsetenv("NIGHTINGALE_HUNSPELL_DIC");
  std::filesystem::remove_all(directory);
  REQUIRE_FALSE(found.empty());
  REQUIRE(found.front().aff == affPath);
  REQUIRE(found.front().dic == dicPath);

  REQUIRE(setenv("NIGHTINGALE_HUNSPELL_AFF", "/tmp/nightingale-missing.aff", 1) == 0);
  REQUIRE(setenv("NIGHTINGALE_HUNSPELL_DIC", "/tmp/nightingale-missing.dic", 1) == 0);
  const auto skipped = ngl::core::ukrainianDictionaryCandidates();
  unsetenv("NIGHTINGALE_HUNSPELL_AFF");
  unsetenv("NIGHTINGALE_HUNSPELL_DIC");
  for (const auto &candidate : skipped) {
    REQUIRE(candidate.aff != "/tmp/nightingale-missing.aff");
  }
}

TEST_CASE("Conditions accept only yes and no", "[vm]") {
  std::string output;
  auto result = run("якщо 1 тоді\n    написати «є».\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(output.empty());
  REQUIRE(result.diagnostics.front().message.find("Очікувалося так або ні") != std::string::npos);
  REQUIRE(result.diagnostics.front().line == 1);
  REQUIRE(result.diagnostics.front().span.startColumn == 6);

  result = run("якщо «» тоді\n    написати «є».\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("Очікувалося так або ні") != std::string::npos);

  result = run("поки 0\n    написати 1.\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(output.empty());
  REQUIRE(result.diagnostics.front().line == 1);

  result = run("якщо так тоді\n    написати «є».\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "є\n");

  result = run("нехай двері це 1.\nякщо двері і так тоді\n    написати «є».\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "є\n");
}

TEST_CASE("A for loop takes an optional step", "[vm]") {
  std::string output;
  auto result = run("для кожного року від 1 до 10 кроком 2\n    написати року.\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1\n3\n5\n7\n9\n");

  result = run("для кожного року від 10 до 1 кроком -1\n    написати року.\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "10\n9\n8\n7\n6\n5\n4\n3\n2\n1\n");

  result = run("для кожного року від 1 до 10 кроком -1\n    написати року.\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output.empty());

  result = run("для кожного року від 1 до 3 кроком 0\n    написати року.\nкінець.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(output.empty());
  REQUIRE(result.diagnostics.front().message.find("Крок циклу не може бути нулем") !=
          std::string::npos);

  result = run("дія межа дає\n"
               "    написати «межа».\n"
               "    повернути 4.\n"
               "кінець.\n"
               "дія крок дає\n"
               "    написати «крок».\n"
               "    повернути 2.\n"
               "кінець.\n"
               "для кожного року від 1 до межа кроком крок\n"
               "    написати року.\n"
               "кінець.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "межа\nкрок\n1\n3\n");

  result = run("для кожного року від 1 до 5 кроком 2\n"
               "    якщо року = 3 тоді\n"
               "        далі.\n"
               "    кінець.\n"
               "    написати року.\n"
               "кінець.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1\n5\n");

  result = run("нехай кроком це 4.\nнаписати кроком.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "4\n");
}

TEST_CASE("Declaration navigation respects dictionary ambiguity", "[vm]") {
  ngl::core::Engine engine;
  ngl::core::NameResolver resolver;
  const std::string source = "нехай точка це 7.\nнаписати точці.\n";
  const auto declaration = engine.declaration(source, 2, 12);
  if (resolver.hasDictionary()) {
    REQUIRE(declaration.has_value());
    REQUIRE(declaration->name == "точка");
    REQUIRE(declaration->declaration.startLine == 1);
    const std::string ambiguous = "нехай точка це 7.\nнехай точок це 8.\nнаписати точці.\n";
    REQUIRE_FALSE(engine.declaration(ambiguous, 3, 12).has_value());
  } else {
    REQUIRE_FALSE(declaration.has_value());
  }
}

TEST_CASE("Engine reports syntax and later compilation errors together", "[vm]") {
  ngl::core::Engine engine;
  const auto result = engine.check("нехай x це .\n"
                                   "написати невідоме.\n"
                                   "написати інше.\n");
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.size() == 3);
  REQUIRE(result.diagnostics[0].line == 1);
  REQUIRE(result.diagnostics[1].line == 2);
  REQUIRE(result.diagnostics[1].message.find("невідоме") != std::string::npos);
  REQUIRE(result.diagnostics[2].line == 3);
  REQUIRE(result.diagnostics[2].message.find("інше") != std::string::npos);
  std::string output;
  REQUIRE(run("нехай x це .\nнаписати невідоме.\n", output).status == ngl::core::RunStatus::Error);
  REQUIRE(output.empty());
}

TEST_CASE("Engine recovers within blocks and limits diagnostics", "[vm]") {
  ngl::core::Engine engine;
  auto result = engine.check("якщо так, тоді\n"
                             "  нехай x це .\n"
                             "  нехай y це .\n"
                             "кінець.\n"
                             "написати невідоме.\n");
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.size() == 3);
  REQUIRE(result.diagnostics[0].line == 2);
  REQUIRE(result.diagnostics[1].line == 3);
  REQUIRE(result.diagnostics[2].line == 5);
  std::string source;
  for (int index = 0; index < 25; ++index) {
    source += "написати відсутнє.\n";
  }
  result = engine.check(source);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.size() == 20);
  REQUIRE(result.diagnostics.back().line == 20);
}

TEST_CASE("Constant folding preserves side effects and runtime errors", "[vm]") {
  ngl::core::Engine engine;
  std::ostringstream bytecode;
  const auto compiled = engine.disassemble("дія результат дає\n"
                                           "  повернути 2 додати 3 помножити на 4.\n"
                                           "кінець.\n",
                                           bytecode);
  REQUIRE(compiled.status == ngl::core::RunStatus::Ok);
  REQUIRE(bytecode.str().find("  14") != std::string::npos);
  REQUIRE(bytecode.str().find("ADD") == std::string::npos);
  REQUIRE(bytecode.str().find("MUL") == std::string::npos);
  std::string output;
  auto result = run("дія результат дає повернути 2 додати 3 помножити на 4. кінець.\n"
                    "написати результат.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "14\n");
  std::istringstream input("текст\n");
  result = run("написати прочитати додати «!».\n", output, &input);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "текст!\n");
  result = run("написати 1 поділити на 0.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("Ділення на нуль") != std::string::npos);
  REQUIRE(result.diagnostics.front().calls.empty());
  std::istringstream untouched("залишилось\n");
  result = run("написати ні і прочитати.\nнаписати так або прочитати.\n", output, &untouched);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "ні\nтак\n");
  std::string remaining;
  REQUIRE(static_cast<bool>(std::getline(untouched, remaining)));
  REQUIRE(remaining == "залишилось");
  const std::string large = "1" + std::string(200, '0');
  result = run("написати " + large + " помножити на " + large + ".\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("Результат обчислення") != std::string::npos);
}

TEST_CASE("Runtime error reports the callers around the failing action", "[vm]") {
  std::string output;
  const auto result = run("дія дно дає\n"
                          "    повернути 1 поділити на 0.\n"
                          "кінець.\n"
                          "дія середина дає\n"
                          "    повернути дно.\n"
                          "кінець.\n"
                          "середина.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.size() == 1);
  const auto &diagnostic = result.diagnostics.front();
  REQUIRE(diagnostic.line == 2);
  REQUIRE(diagnostic.message.find("Ділення на нуль") != std::string::npos);
  REQUIRE(diagnostic.calls.size() == 2);
  REQUIRE(diagnostic.calls[0].name == "середина");
  REQUIRE(diagnostic.calls[0].line == 5);
  REQUIRE(diagnostic.calls[1].name == "основний");
  REQUIRE(diagnostic.calls[1].line == 7);
  const std::string text = ngl::core::formatDiagnostic(diagnostic);
  REQUIRE(text.find("виклик з «середина», рядок 5") != std::string::npos);
  REQUIRE(text.find("виклик з «основний», рядок 7") != std::string::npos);
}

TEST_CASE("Text actions slice, replace, split and change case", "[vm]") {
  std::string output;
  const auto result = run("написати підрядок з «Соловей» та 1 та 4.\n"
                          "написати замінити з «Соловей» та «о» та «а».\n"
                          "написати великими з «їжак».\n"
                          "написати малими з «ҐАЗ».\n"
                          "написати починається з «Соловей» та «Со».\n"
                          "написати закінчується з «Соловей» та «ей».\n"
                          "написати починається з «Соловей» та «».\n"
                          "нехай частини це розділити з «а,б,» та «,».\n"
                          "написати елемент 1 у частинах.\n"
                          "написати елемент 2 у частинах.\n"
                          "написати кількість частин.\n"
                          "нехай підрядок це 4.\n"
                          "написати підрядок.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Соло\nСалавей\nЇЖАК\nґаз\nтак\nтак\nтак\nа\nб\n3\n4\n");

  const auto bounds = run("написати підрядок з «аб» та 1 та 3.\n", output);
  REQUIRE(bounds.status == ngl::core::RunStatus::Error);
  REQUIRE(bounds.diagnostics.front().message.find("Індекс літери") != std::string::npos);
  const auto empty = run("написати підрядок з «» та 1 та 1.\n", output);
  REQUIRE(empty.status == ngl::core::RunStatus::Error);
  const auto separator = run("написати розділити з «аб» та «».\n", output);
  REQUIRE(separator.status == ngl::core::RunStatus::Error);
  REQUIRE(separator.diagnostics.front().message.find("Порожній роздільник") != std::string::npos);
  const auto needle = run("написати замінити з «аб» та «» та «в».\n", output);
  REQUIRE(needle.status == ngl::core::RunStatus::Error);
  REQUIRE(needle.diagnostics.front().message.find("Порожній шуканий текст") != std::string::npos);
  const auto kind = run("написати великими з 1.\n", output);
  REQUIRE(kind.status == ngl::core::RunStatus::Error);
  REQUIRE(kind.diagnostics.front().message.find("Очікувався текст") != std::string::npos);
}

TEST_CASE("Dialogue reuses internal loop slots", "[vm]") {
  std::vector<std::string> names;
  for (int turn = 0; turn < 5; ++turn) {
    const auto compiled =
      ngl::core::compileSource("для кожного n від 1 до 2\n    написати n.\nкінець.\n", nullptr,
                               &names, nullptr, true, false);
    REQUIRE(compiled.ok);
    names = compiled.program.globalNames;
  }
  REQUIRE(names.size() == 3);

  ngl::core::Engine engine;
  ngl::core::Session session;
  std::ostringstream output;
  for (int turn = 0; turn < 8; ++turn) {
    const auto step =
      engine.evaluate("для кожного n від 1 до 1\n    написати n.\nкінець.", session, output);
    REQUIRE(step.status == ngl::core::RunStatus::Ok);
  }
  output.str("");
  output.clear();
  REQUIRE(engine.evaluate("нехай збережено це 7.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(
    engine.evaluate("для кожного n від 1 до 1\n    написати збережено.\nкінець.", session, output)
      .status == ngl::core::RunStatus::Ok);
  REQUIRE(output.str() == "7\n");
}

TEST_CASE("Local slots are reused only when values are no longer live", "[vm]") {
  constexpr std::string_view source = "дія приклад дає\n"
                                      "  якщо так, тоді нехай alpha це 1. написати alpha. кінець.\n"
                                      "  якщо так, тоді нехай beta це 2. написати beta. кінець.\n"
                                      "кінець.\n"
                                      "приклад.\n";
  const auto compiled = ngl::core::compileSource(source, nullptr, nullptr, nullptr, false, false);
  REQUIRE(compiled.ok);
  REQUIRE(compiled.program.functions.size() == 1);
  REQUIRE(compiled.program.functions[0].localCount == 1);
  std::ostringstream bytecode;
  ngl::core::Engine engine;
  REQUIRE(engine.disassemble(source, bytecode).status == ngl::core::RunStatus::Ok);
  REQUIRE(bytecode.str().find("0  alpha") != std::string::npos);
  REQUIRE(bytecode.str().find("0  beta") != std::string::npos);
  std::string output;
  auto result = run(source, output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1\n2\n");
  result = run("дія приклад дає\n"
               "  якщо так, тоді нехай alpha це 1. кінець.\n"
               "  якщо так, тоді нехай beta це 2. кінець.\n"
               "  повернути alpha додати beta.\n"
               "кінець.\nнаписати приклад.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "3\n");
  result = run("дія приклад дає\n"
               "  нехай alpha це 1.\n  написати alpha.\n"
               "  нехай beta це beta додати 1.\nкінець.\nприклад.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(output.empty());
  REQUIRE(result.diagnostics.front().message.find("Невідоме ім'я") != std::string::npos);
}

TEST_CASE("Local slot reuse preserves parameters and loop-carried values", "[vm]") {
  std::string output;
  const auto result = run("дія сума з початок дає\n"
                          "  нехай разом це початок.\n"
                          "  для кожного i від 1 до 3\n"
                          "    нехай частина це i помножити на 2.\n"
                          "    нехай разом це разом додати частина.\n"
                          "  кінець.\n"
                          "  повернути разом додати початок.\n"
                          "кінець.\n"
                          "написати сума з 4.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "20\n");
}

TEST_CASE("Bytecode and runtime diagnostics retain expression source spans", "[vm]") {
  constexpr std::string_view source = "нехай x це 8 поділити на\n  0.\n";
  std::ostringstream bytecode;
  ngl::core::Engine engine;
  REQUIRE(engine.disassemble(source, bytecode).status == ngl::core::RunStatus::Ok);
  REQUIRE(bytecode.str().find("діапазон 1:12-2:4") != std::string::npos);
  std::string output;
  const auto result = run(source, output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().line == 1);
  REQUIRE(result.diagnostics.front().span.startLine == 1);
  REQUIRE(result.diagnostics.front().span.startColumn == 12);
  REQUIRE(result.diagnostics.front().span.endLine == 2);
  REQUIRE(result.diagnostics.front().span.endColumn == 4);
  REQUIRE(ngl::core::formatDiagnostic(result.diagnostics.front()).find("[діапазон 1:12-2:4]") !=
          std::string::npos);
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

TEST_CASE("Text characters use checked one-based Unicode indices", "[vm]") {
  std::string output;
  auto result = run("нехай ім'я це «Їжак🙂».\n"
                    "написати літера 1 у імені, літера 5 в імені.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Ї🙂\n");
  for (const auto *source :
       {"написати літера 0 у «так».", "написати літера 4 у «так».", "написати літера 1.5 у «так».",
        "написати літера порожнє у «так».", "написати літера 1 у 42."}) {
    result = run(source, output);
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    REQUIRE(result.diagnostics.front().line == 1);
  }
}

TEST_CASE("Grouping supports nested lists and arithmetic", "[vm]") {
  std::string output;
  auto result = run("нехай дані це список з (список з 1 та 2) та 3.\n"
                    "написати дані.\n"
                    "написати (2 додати 3) помножити на 4.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "[[1, 2], 3]\n20\n");
  result = run("написати (1 додати 2.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().line == 1);
}

TEST_CASE("Records print fields, contain nested values and have a length", "[vm]") {
  std::string output;
  auto result = run("нехай точка це запис з x 1 та y 2.\n"
                    "нехай опис це запис з назва «Соловей» та дані (список з 3 та 4).\n"
                    "написати точка.\nнаписати опис.\nнаписати довжина точка.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "запис з x 1 та y 2\nзапис з назва «Соловей» та дані [3, 4]\n2\n");
  result = run("нехай x це запис з назва 1 та назви 2.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("повторюється") != std::string::npos);
  result = run("нехай кошик це список.\n"
               "нехай вузол це запис з дані кошик.\n"
               "додати вузол до списку кошик.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
}

TEST_CASE("Record fields resolve exact and inflected names", "[vm]") {
  std::string output;
  auto result = run("нехай точка це запис з x 1 та шириною 7.\n"
                    "написати поле x у точка, поля x у точка, поле ширину у точка.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "117\n");
  result = run("нехай точка це запис з x 1.\nнаписати поле y у точка.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().line == 2);
  REQUIRE(result.diagnostics.front().message.find("y") != std::string::npos);
  result = run("написати поле x у 1.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
}

TEST_CASE("Records support nesting, equality and distinct value types", "[vm]") {
  std::string output;
  auto result = run("нехай внутрішній це запис з x 1 та y 2.\n"
                    "нехай зовнішній це запис з дані внутрішній та перелік (список з 3 та 4).\n"
                    "написати поле x у (поле дані у зовнішній).\n"
                    "написати елемент 2 у (поле перелік у зовнішній).\n"
                    "написати внутрішній дорівнює (запис з y 2 та x 1).\n"
                    "написати 1 дорівнює «1».\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1\n4\nтак\nні\n");
  result = run("нехай дані це запис з шириною 3 та x 1.\n"
               "написати дані дорівнює (запис з x 1 та ширину 3).\n"
               "написати дані дорівнює (запис з x 2 та ширину 3).\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "так\nні\n");
}

TEST_CASE("Empty records and record names coexist", "[vm]") {
  std::string output;
  auto result = run("нехай дані це запис.\nнаписати дані.\nнаписати довжина дані.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "запис\n0\n");
  result = run("нехай запис це 8.\nнаписати запис.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "8\n");
  result = run("нехай запис це 8.\nнехай дані це порожній запис.\n"
               "написати запис, дані.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "8запис\n");
  result = run("дія запис дає повернути 6. кінець.\nнаписати запис.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "6\n");
}

TEST_CASE("Grouped record field names do not conflict with builtins", "[vm]") {
  std::string output;
  const auto result = run("нехай дані це запис з (довжина) 7 та (число) 3.\n"
                          "написати поле довжина у дані, поле число у дані.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "73\n");
}

TEST_CASE("Existing action named record can accept compound expressions", "[vm]") {
  std::string output;
  const auto result = run("дія запис з вхід дає повернути вхід. кінець.\n"
                          "нехай дані це запис з x 4.\n"
                          "написати запис з довжини «абв».\n"
                          "написати запис з літера 1 у «абв».\n"
                          "написати запис з поле x у дані.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "3\nа\n4\n");
}

TEST_CASE("Records render nested records and escaped strings readably", "[vm]") {
  std::string output;
  const auto result =
    run("нехай дані це запис з полець (запис з x 1) та тексток \"а»\\n\\\"\\\\\".\n"
        "написати дані.\n",
        output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "запис з полець (запис з x 1) та тексток \"а»\\n\\\"\\\\\"\n");
}

TEST_CASE("Record fields remain stable across REPL evaluations", "[vm]") {
  ngl::core::Engine engine;
  ngl::core::Session session;
  std::ostringstream output;
  REQUIRE(engine.evaluate("нехай точка це запис з x 1 та y 2.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("поле y у точка.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("нехай інша це запис з z 5.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("поле x у точка.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("дія координата з предмет дає", session, output).status ==
          ngl::core::RunStatus::Incomplete);
  REQUIRE(engine.evaluate("повернути поле x у предмет.", session, output).status ==
          ngl::core::RunStatus::Incomplete);
  REQUIRE(engine.evaluate("кінець.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("координата з точка.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(output.str() == "2\n1\n1\n");
}

TEST_CASE("REPL keeps record templates for the next line", "[vm]") {
  ngl::core::Engine engine;
  ngl::core::Session session;
  std::ostringstream output;
  REQUIRE(engine.evaluate("запис точка має", session, output).status ==
          ngl::core::RunStatus::Incomplete);
  REQUIRE(engine.evaluate("дія зсунути з dx та dy дає", session, output).status ==
          ngl::core::RunStatus::Incomplete);
  REQUIRE(engine.evaluate("нехай поле x у собі це поле x у собі + dx.", session, output).status ==
          ngl::core::RunStatus::Incomplete);
  REQUIRE(engine.evaluate("нехай поле y у собі це поле y у собі + dy.", session, output).status ==
          ngl::core::RunStatus::Incomplete);
  REQUIRE(engine.evaluate("повернути себе.", session, output).status ==
          ngl::core::RunStatus::Incomplete);
  REQUIRE(engine.evaluate("кінець.", session, output).status == ngl::core::RunStatus::Incomplete);
  REQUIRE(engine.evaluate("кінець.", session, output).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("нехай а це точка з x 1 та y 2.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("зсунути у а з dy = 4 та dx = 3.", session, output).status ==
          ngl::core::RunStatus::Ok);
  output.str("");
  REQUIRE(engine.evaluate("написати поле x у а.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(engine.evaluate("написати поле y у а.", session, output).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(output.str() == "4\n6\n");
}

TEST_CASE("List callbacks walk the list that existed before the call", "[vm]") {
  std::string output;
  const auto result = run("нехай числа це список з 1 та 2.\n"
                          "дія зіпсувати з значення дає\n"
                          "додати 9 до списку чисел.\n"
                          "повернути так.\n"
                          "кінець.\n"
                          "нехай відібрані це відібрати числа дією зіпсувати.\n"
                          "написати числа.\n"
                          "написати відібрані.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "[1, 2, 9, 9]\n[1, 2]\n");
}

TEST_CASE("Disassembler shows record field and text character instructions", "[vm]") {
  std::ostringstream stream;
  ngl::core::Engine engine;
  const auto result = engine.disassemble("нехай дані це запис з назва «так».\n"
                                         "написати поле назва у дані.\n"
                                         "написати літера 1 у «так».\n",
                                         stream);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(stream.str().find("MAKE_RECORD") != std::string::npos);
  REQUIRE(stream.str().find("RECORD_FIELD") != std::string::npos);
  REQUIRE(stream.str().find("назва") != std::string::npos);
  REQUIRE(stream.str().find("TEXT_CHARACTER") != std::string::npos);
}

TEST_CASE("Record fields can use dictionary stems without guessing ambiguous names", "[vm]") {
  ngl::core::NameResolver resolver;
  if (!resolver.hasDictionary()) {
    std::string output;
    const auto result =
      run("нехай дані це запис з вікно 7.\nнаписати поле вікон у дані.\n", output);
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    return;
  }
  std::string output;
  auto result = run("нехай дані це запис з вікно 7.\nнаписати поле вікон у дані.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "7\n");
  result = run("нехай дані це запис з нога 1 та ніг 2.\nнаписати поле нозі у дані.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().line == 2);
  REQUIRE(result.diagnostics.front().message.find("Неоднозначне") != std::string::npos);
  REQUIRE(result.diagnostics.front().message.find("нозі") != std::string::npos);
  result = run("нехай дані це запис з точка 7.\nнаписати поле точці у дані.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "7\n");
  result = run("нехай дані це запис з точка 7.\nнаписати поле точок у дані.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("Неоднозначне") != std::string::npos);
  REQUIRE(result.diagnostics.front().message.find("точок") != std::string::npos);
  REQUIRE(result.diagnostics.front().line == 2);
  result = run("нехай дані це запис з точка 7.\n"
               "написати дані дорівнює (запис з точці 7).\n"
               "написати дані дорівнює (запис з точок 7).\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "так\nні\n");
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

TEST_CASE("Existing user names take precedence over new library names", "[vm]") {
  std::string output;
  auto result = run("нехай число це 7.\n"
                    "нехай зараз це 8.\n"
                    "нехай модуль це 9.\n"
                    "написати число, зараз, модуль.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "789\n");

  result = run("дія записати з x та y дає повернути x додати y. кінець.\n"
               "дія модуль з x дає повернути x додати 10. кінець.\n"
               "дія зараз дає повернути 3. кінець.\n"
               "написати записати з 2 та 5.\n"
               "написати модуль з 4.\n"
               "написати зараз.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "7\n14\n3\n");

  result = run("дія приклад з остачею та числом дає\n"
               "  повернути остачу додати число.\n"
               "кінець.\n"
               "написати приклад з 2 та 3.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "5\n");
}

TEST_CASE("Previously reserved built-in names remain reserved", "[vm]") {
  std::string output;
  for (const auto *source : {"нехай довжина це 7.", "дія довжина дає кінець.",
                             "нехай прочитати це 7.", "дія прочитати дає кінець."}) {
    const auto result = run(source, output);
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    REQUIRE(result.diagnostics.front().message.find("вбудованою назвою") != std::string::npos);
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
  const std::string lines = "Молоко: 84 грн.\n"
                            "Хліб: 28 грн.\n"
                            "Яблука: 45 грн.\n"
                            "Сума: 157 грн.\n"
                            "Знижка: 16 грн.\n"
                            "До сплати: 141 грн.\n";
  std::string output;
  auto result = run(source, output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == lines + "Решта: 359 грн.\n");

  const std::string setting = "нехай питати це ні.";
  const auto position = source.find(setting);
  REQUIRE(position != std::string::npos);
  source.replace(position, setting.size(), "нехай питати це так.");
  std::istringstream input("200\n");
  result = run(source, output, &input);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Скільки гривень у гаманці?\n" + lines + "Решта: 59 грн.\n");

  std::istringstream emptyInput;
  result = run(source, output, &emptyInput);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Скільки гривень у гаманці?\n" + lines + "Решта: 359 грн.\n");
}

TEST_CASE("Case forms of a name share one value", "[vm]") {
  std::string output;
  const auto result = run("нехай шириною це 4.\nнаписати ширину.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "4\n");
}

TEST_CASE("Name resolver caches Ukrainian dictionary stems only for names", "[vm]") {
  ngl::core::NameResolver resolver;
  REQUIRE(resolver.stems("window").empty());
  REQUIRE(resolver.stems("$межа").empty());
  REQUIRE(resolver.stems("якщо").empty());
  REQUIRE(resolver.stems("словоxyz").empty());
  REQUIRE(resolver.stems("вигадокрайфлекс").empty());
  if (resolver.hasDictionary()) {
    REQUIRE(resolver.stems("вікно") == std::vector<std::string>{"вікно"});
    REQUIRE(resolver.stems("ВІКОН") == std::vector<std::string>{"вікно"});
    REQUIRE(resolver.stems("точка") == resolver.stems("ТОЧКА"));
  } else {
    REQUIRE(resolver.stems("вікно").empty());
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
  REQUIRE(result.diagnostics.front().message.find("нога") != std::string::npos);
  REQUIRE(result.diagnostics.front().message.find("ніг") != std::string::npos);
  REQUIRE(result.diagnostics.front().message.find("рядок 1") != std::string::npos);
  REQUIRE(result.diagnostics.front().message.find("рядок 2") != std::string::npos);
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

TEST_CASE("Dictionary resolves a single shared stem across multiple analyses", "[vm]") {
  ngl::core::NameResolver resolver;
  std::string output;
  const auto result = run("нехай точка це запис з x 1 та y 2.\n"
                          "написати поле x у точці.\n",
                          output);
  if (resolver.hasDictionary()) {
    REQUIRE(result.status == ngl::core::RunStatus::Ok);
    REQUIRE(output == "1\n");
    const auto ambiguous = run("нехай точка це 7.\nнаписати точок.\n", output);
    REQUIRE(ambiguous.status == ngl::core::RunStatus::Error);
    REQUIRE(ambiguous.diagnostics.front().message.find("Неоднозначне") != std::string::npos);
    REQUIRE(ambiguous.diagnostics.front().message.find("точка") != std::string::npos);
    REQUIRE(ambiguous.diagnostics.front().message.find("рядок 1") != std::string::npos);
    const auto multipleNames =
      run("нехай точка це 7.\nнехай точок це 8.\nнаписати точці.\n", output);
    REQUIRE(multipleNames.status == ngl::core::RunStatus::Error);
    REQUIRE(multipleNames.diagnostics.front().message.find("Неоднозначне") != std::string::npos);
  } else {
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    REQUIRE(result.diagnostics.front().message.find("точці") != std::string::npos);
  }
}

TEST_CASE("Record field stems remain stable in a REPL session", "[vm]") {
  ngl::core::NameResolver resolver;
  ngl::core::Engine engine;
  ngl::core::Session session;
  std::ostringstream output;
  REQUIRE(engine.evaluate("нехай дані це запис з точка 7.", session, output).status ==
          ngl::core::RunStatus::Ok);
  const auto result = engine.evaluate("поле точці у дані.", session, output);
  if (resolver.hasDictionary()) {
    REQUIRE(result.status == ngl::core::RunStatus::Ok);
    REQUIRE(output.str() == "7\n");
  } else {
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    REQUIRE(result.diagnostics.front().message.find("точці") != std::string::npos);
  }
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
    REQUIRE(resolver.stems("вікон").empty());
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

TEST_CASE("Read converts numeric and boolean variable names", "[vm]") {
  std::string output;
  std::istringstream input("42.5\nтак\n");
  const auto result = run("нехай число це прочитати.\n"
                          "нехай прапор це прочитати.\n"
                          "написати число.\n"
                          "написати прапор.\n",
                          output, &input);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "42.5\nтак\n");
}

TEST_CASE("Math builtins validate types and preserve remainder and rounding rules", "[vm]") {
  std::string output;
  auto result = run("написати округлити 2.5.\n"
                    "написати округлити з (число «-2.5»).\n"
                    "написати модуль з (число «-3.5»).\n"
                    "написати остача з (число «-7») та 3.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "3\n-3\n3.5\n-1\n");
  result = run("написати остача з 3 та 0.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("Ділення на нуль") != std::string::npos);
  result = run("написати модуль з «текст».\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().line == 1);
  result = run("написати остача з 3.\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("очікує") != std::string::npos);
}

TEST_CASE("Math builtin names can use unambiguous dictionary forms", "[vm]") {
  ngl::core::NameResolver resolver;
  std::string output;
  const auto result = run("написати модуля з (число «-3»).\n", output);
  if (resolver.hasDictionary()) {
    REQUIRE(result.status == ngl::core::RunStatus::Ok);
    REQUIRE(output == "3\n");
  } else {
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    REQUIRE(result.diagnostics.front().message.find("модуля") != std::string::npos);
  }
}

TEST_CASE("User actions retain priority for dictionary name forms", "[vm]") {
  ngl::core::NameResolver resolver;
  std::string output;
  const auto result = run("дія модуль з x дає повернути x додати 10. кінець.\n"
                          "написати модуля з 4.\n",
                          output);
  if (resolver.hasDictionary()) {
    REQUIRE(result.status == ngl::core::RunStatus::Ok);
    REQUIRE(output == "14\n");
  } else {
    REQUIRE(result.status == ngl::core::RunStatus::Error);
    REQUIRE(result.diagnostics.front().message.find("модуля") != std::string::npos);
  }
}

TEST_CASE("File builtins append and read UTF-8 text with diagnostics", "[vm]") {
  const auto directory =
    std::filesystem::temp_directory_path() /
    ("nightingale-test-" +
     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  REQUIRE(std::filesystem::create_directory(directory));
  struct Cleanup {
    std::filesystem::path path;
    ~Cleanup() {
      std::error_code error;
      std::filesystem::remove_all(path, error);
    }
  } cleanup{directory};
  const std::string path = (directory / "дані.txt").string();
  std::string output;
  auto result = run("записати з «" + path +
                      "» та «Привіт».\n"
                      "записати з «" +
                      path +
                      "» та \"\\nсвіт\".\n"
                      "написати прочитати файл з «" +
                      path + "».\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "Привіт\nсвіт\n");
  result = run("написати прочитати файл з «" + (directory / "відсутній").string() + "».\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().line == 1);
  REQUIRE(result.diagnostics.front().message.find("прочитати файл") != std::string::npos);
  result = run("записати з «" + (directory / "немає" / "файл").string() + "» та «x».\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("записати файл") != std::string::npos);
  result = run("записати з 1 та «x».\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  const std::string uncheckedPath = (directory / "не-створювати").string();
  ngl::core::Engine engine;
  REQUIRE(engine.check("записати з «" + uncheckedPath + "» та «x».").status ==
          ngl::core::RunStatus::Ok);
  REQUIRE_FALSE(std::filesystem::exists(uncheckedPath));
  {
    std::ofstream invalid(directory / "invalid.txt", std::ios::binary);
    invalid.put(static_cast<char>(0xff));
    REQUIRE(static_cast<bool>(invalid));
  }
  result =
    run("написати прочитати файл з «" + (directory / "invalid.txt").string() + "».\n", output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("UTF-8") != std::string::npos);
  std::string nulPath = "записати з «abc";
  nulPath.push_back('\0');
  nulPath += "def» та «x».\n";
  result = run(nulPath, output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("нульовий символ") != std::string::npos);
}

TEST_CASE("Current time uses the system local time zone", "[vm]") {
  const std::time_t before = std::time(nullptr);
  std::string output;
  const auto result = run("написати зараз.\n", output);
  const std::time_t after = std::time(nullptr);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output.size() == 20);
  REQUIRE(output.back() == '\n');
  std::tm parsed{};
  parsed.tm_isdst = -1;
  std::istringstream input(output);
  input >> std::get_time(&parsed, "%Y-%m-%d %H:%M:%S");
  REQUIRE_FALSE(input.fail());
  const std::time_t displayed = std::mktime(&parsed);
  REQUIRE(displayed >= before);
  REQUIRE(displayed <= after);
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
                                         "нехай x це x додати 1.\n"
                                         "дія площа з шириною та висотою дає\n"
                                         "  повернути ширину помножити на висоту.\n"
                                         "кінець.\n",
                                         stream);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  const std::string text = stream.str();
  REQUIRE(text.find("ADD") != std::string::npos);
  REQUIRE(text.find("  4") != std::string::npos);
  REQUIRE(text.find("STORE_GLOBAL") != std::string::npos);
  REQUIRE(text.find("MUL") != std::string::npos);
  REQUIRE(text.find("RETURN") != std::string::npos);
  REQUIRE(text.find("дія площа") != std::string::npos);
}

TEST_CASE("Disassembler labels temporary loop slots as internal", "[vm]") {
  std::ostringstream stream;
  ngl::core::Engine engine;
  const auto result = engine.disassemble("для кожного i від 1 до 2 кінець.\n"
                                         "дія запуск дає\n"
                                         "  для кожного j від 1 до 2 кінець.\n"
                                         "кінець.\n",
                                         stream);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(stream.str().find("<службове>") != std::string::npos);
  REQUIRE(stream.str().find("$межа") == std::string::npos);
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

TEST_CASE("Nested loops with the same counter stay independent", "[vm]") {
  std::string output;
  auto result = run("для кожного i від 1 до 2\n"
                    "  для кожного i від 7 до 7\n"
                    "    написати i.\n"
                    "  кінець.\n"
                    "  написати i.\n"
                    "кінець.\n",
                    output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "7\n1\n7\n2\n");

  result = run("дія тест дає\n"
               "  для кожного i від 1 до 2\n"
               "    для кожного i від 1 до 2\n"
               "      написати i.\n"
               "    кінець.\n"
               "  кінець.\n"
               "кінець.\n"
               "тест.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1\n2\n1\n2\n");

  result = run("для кожного i від 1 до 1\n"
               "  написати i.\n"
               "кінець.\n"
               "для кожного i від 4 до 4\n"
               "  написати i.\n"
               "кінець.\n",
               output);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "1\n4\n");
}

TEST_CASE("A new name is not visible in its own initializer", "[vm]") {
  std::string output;
  const auto result = run("дія тест дає\n"
                          "  нехай x це x.\n"
                          "кінець.\n"
                          "тест.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().message.find("Невідоме ім'я") != std::string::npos);
  REQUIRE(output.empty());

  const auto global = run("нехай x це x.\n", output);
  REQUIRE(global.status == ngl::core::RunStatus::Error);
  REQUIRE(global.diagnostics.front().message.find("Невідоме ім'я") != std::string::npos);
}

TEST_CASE("Read conversion applies only to a direct assignment", "[vm]") {
  std::string output;
  std::istringstream directInput("42\nтак\n");
  const auto direct = run("нехай число це прочитати.\n"
                          "нехай прапор це прочитати.\n"
                          "написати число.\n"
                          "написати прапор.\n",
                          output, &directInput);
  REQUIRE(direct.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "42\nтак\n");

  output.clear();
  std::istringstream compoundInput("42\n");
  const auto compound = run("нехай число це прочитати додати 0.\n"
                            "написати число.\n",
                            output, &compoundInput);
  REQUIRE(compound.status == ngl::core::RunStatus::Ok);
  REQUIRE(output == "420\n");
}

TEST_CASE("Step into pauses inside the called action", "[vm]") {
  ngl::core::Engine engine;
  bool entered = false;
  ngl::core::DebugOptions options;
  options.stopOnStart = true;
  std::ostringstream output;
  const auto result =
    engine.runDebug("дія внутрішня дає\n"
                    "  написати 1.\n"
                    "кінець.\n"
                    "внутрішня.\n",
                    output, options, [&entered](const ngl::core::DebugSnapshot &snapshot) {
                      if (snapshot.line == 2 && snapshot.stack.size() >= 2) {
                        entered = true;
                        return ngl::core::DebugCommand::Stop;
                      }
                      return ngl::core::DebugCommand::StepInto;
                    });
  REQUIRE(result.status == ngl::core::RunStatus::Stopped);
  REQUIRE(entered);
}

TEST_CASE("Rejected action keeps the hoist diagnostic and does not run", "[vm]") {
  std::string output;
  const auto result = run("дія довжина дає\n"
                          "  написати 1.\n"
                          "кінець.\n"
                          "написати 2.\n",
                          output);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(output.empty());
  REQUIRE(result.diagnostics.front().message.find("вбудованою") != std::string::npos);
}

TEST_CASE("Declaration uses the token span and ignores the exclusive end", "[vm]") {
  ngl::core::Engine engine;
  const std::string source = "нехай альфа це 1. нехай бета це 2.\n";
  const auto inside = engine.declaration(source, 1, 8);
  REQUIRE(inside.has_value());
  REQUIRE(inside->name == "альфа");
  REQUIRE_FALSE(engine.declaration(source, 1, 13).has_value());
  const auto beta = engine.declaration(source, 1, 27);
  REQUIRE(beta.has_value());
  REQUIRE(beta->name == "бета");
}

TEST_CASE("Formatter reports invalid UTF-8", "[vm]") {
  ngl::core::Engine engine;
  const std::string source("\xff", 1);
  const auto formatted = engine.format(source);
  REQUIRE(formatted.status == ngl::core::RunStatus::Error);
  REQUIRE_FALSE(formatted.diagnostics.empty());
  REQUIRE(formatted.diagnostics.front().message.find("UTF-8") != std::string::npos);
}

TEST_CASE("Include stitches files from the including directory", "[vm]") {
  const auto root = std::filesystem::temp_directory_path() / "nightingale-include";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root / "пакет");
  const auto write = [](const std::filesystem::path &path, std::string_view text) {
    std::ofstream output(path, std::ios::binary);
    REQUIRE(output);
    output << text;
  };
  write(root / "фігури.слв", "дія площа з шириною та висотою дає\n"
                             "повернути ширина * висота.\n"
                             "кінець.\n");
  write(root / "дані.слв", "нехай сторона це 5.\nнаписати «всередині».\n");
  write(root / "пакет" / "ще.слв", "нехай глибина це 2.\n");
  write(root / "пакет" / "бібліотека.слв", "включити «ще.слв».\n");
  write(root / "головна.слв", "написати «до».\n"
                              "включити «дані.слв».\n"
                              "включити «фігури.слв».\n"
                              "включити «пакет/бібліотека.слв».\n"
                              "написати сторона.\n"
                              "написати площа з 3 та 4.\n"
                              "написати глибина.\n"
                              "написати «після».\n");

  ngl::core::Engine engine;
  const std::string entry = (root / "головна.слв").string();
  std::ifstream input(entry, std::ios::binary);
  const std::string source((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
  std::ostringstream output;
  const auto result = engine.run(source, output, nullptr, nullptr, entry);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output.str() == "до\nвсередині\n5\n12\n2\nпісля\n");

  std::ostringstream listing;
  REQUIRE(engine.disassemble(source, listing, entry).status == ngl::core::RunStatus::Ok);
  REQUIRE(listing.str().find("площа") != std::string::npos);

  const auto early = engine.check("написати сторона.\nвключити «дані.слв».\n", entry);
  REQUIRE(early.status == ngl::core::RunStatus::Error);
  REQUIRE(early.diagnostics.front().message.find("сторона") != std::string::npos);

  const auto nested =
    engine.check("дія тест дає\nвключити «дані.слв».\nповернути 1.\nкінець.\n", entry);
  REQUIRE(nested.status == ngl::core::RunStatus::Error);
  REQUIRE(nested.diagnostics.front().message.find("верхньому рівні") != std::string::npos);

  const auto missing = engine.check("включити «немає.слв».\n", entry);
  REQUIRE(missing.status == ngl::core::RunStatus::Error);
  REQUIRE(missing.diagnostics.front().message.find("Не вдалося відкрити") != std::string::npos);

  const auto twice = engine.check("включити «дані.слв».\nвключити «дані.слв».\n", entry);
  REQUIRE(twice.status == ngl::core::RunStatus::Error);
  REQUIRE(twice.diagnostics.front().message.find("уже включено") != std::string::npos);

  write(root / "інші.слв", "дія площа з шириною та висотою дає\nповернути ширину.\nкінець.\n");
  const auto duplicate = engine.check("включити «фігури.слв».\nвключити «інші.слв».\n", entry);
  REQUIRE(duplicate.status == ngl::core::RunStatus::Error);
  REQUIRE(duplicate.diagnostics.front().message.find("уже оголошено") != std::string::npos);
  REQUIRE(duplicate.diagnostics.front().path.find("інші.слв") != std::string::npos);

  write(root / "а.слв", "включити «б.слв».\n");
  write(root / "б.слв", "включити «а.слв».\n");
  const auto cycle = engine.check("включити «а.слв».\n", entry);
  REQUIRE(cycle.status == ngl::core::RunStatus::Error);
  REQUIRE(cycle.diagnostics.front().message.find("Коло включень") != std::string::npos);
  REQUIRE(cycle.diagnostics.front().message.find("а.слв") != std::string::npos);
  REQUIRE(cycle.diagnostics.front().message.find("б.слв") != std::string::npos);

  const auto declared =
    engine.declaration("включити «фігури.слв».\nнаписати площа з 3 та 4.\n", 2, 10, entry);
  REQUIRE(declared.has_value());
  REQUIRE(declared->name == "площа");
  REQUIRE(declared->path.find("фігури.слв") != std::string::npos);
  REQUIRE(declared->declaration.startLine == 1);
  REQUIRE_FALSE(
    engine.declaration("написати площа.\nвключити «фігури.слв».\n", 1, 10, entry).has_value());

  std::ostringstream absoluteOut;
  const std::string absoluteSource =
    "включити «" + (root / "дані.слв").string() + "».\nнаписати сторона.\n";
  const auto absolute = engine.run(absoluteSource, absoluteOut);
  REQUIRE(absolute.status == ngl::core::RunStatus::Ok);
  REQUIRE(absoluteOut.str() == "всередині\n5\n");

  std::filesystem::remove_all(root);
}

TEST_CASE("Debug runs a compiled image that keeps source positions", "[vm]") {
  ngl::core::Engine engine;
  const auto built = engine.buildBytecode("нехай x це 1.\nнаписати x.\n");
  REQUIRE(built.status == ngl::core::RunStatus::Ok);
  std::ostringstream output;
  int pauses = 0;
  ngl::core::DebugOptions options;
  options.stopOnStart = true;
  const auto stepped = engine.runDebugBytecode(built.bytes, output, options,
                                               [&](const ngl::core::DebugSnapshot &snapshot) {
                                                 ++pauses;
                                                 if (pauses == 1) {
                                                   REQUIRE(snapshot.line == 1);
                                                   return ngl::core::DebugCommand::StepSentence;
                                                 }
                                                 REQUIRE(snapshot.line == 2);
                                                 return ngl::core::DebugCommand::Stop;
                                               });
  REQUIRE(stepped.status == ngl::core::RunStatus::Stopped);
  REQUIRE(pauses == 2);
  REQUIRE(output.str().empty());

  const auto continued =
    engine.runDebugBytecode(built.bytes, output, options, [](const ngl::core::DebugSnapshot &) {
      return ngl::core::DebugCommand::Continue;
    });
  REQUIRE(continued.status == ngl::core::RunStatus::Ok);
  REQUIRE(output.str() == "1\n");

  auto image = ngl::core::decodeBytecode(built.bytes);
  REQUIRE(image.ok);
  const auto clear = [](ngl::core::Instruction &instruction) {
    instruction.line = 0;
    instruction.column = 0;
    instruction.span = {0, 0, 0, 0};
  };
  for (ngl::core::Instruction &instruction : image.program.main.code) {
    clear(instruction);
  }
  for (ngl::core::CompiledFunction &function : image.program.functions) {
    for (ngl::core::Instruction &instruction : function.chunk.code) {
      clear(instruction);
    }
  }
  const std::string bare = ngl::core::encodeBytecode(image.program);
  int barePauses = 0;
  const auto refused =
    engine.runDebugBytecode(bare, output, options, [&](const ngl::core::DebugSnapshot &) {
      ++barePauses;
      return ngl::core::DebugCommand::Stop;
    });
  REQUIRE(refused.status == ngl::core::RunStatus::Error);
  REQUIRE(refused.message.find("немає позицій") != std::string::npos);
  REQUIRE(barePauses == 0);
  REQUIRE(output.str() == "1\n");
}

TEST_CASE("Bytecode file round-trips and rejects a foreign version", "[vm]") {
  const std::string source = "нехай точка це запис з x 1 та y 2.\n"
                             "дія площа з шириною та висотою дає\n"
                             "повернути ширина * висота.\n"
                             "кінець.\n"
                             "якщо поле x у точка = 1 тоді\n"
                             "написати площа з 3 та 4.\n"
                             "кінець.\n";
  ngl::core::Engine engine;
  std::ostringstream fromSource;
  REQUIRE(engine.disassemble(source, fromSource).status == ngl::core::RunStatus::Ok);
  const auto built = engine.buildBytecode(source);
  REQUIRE(built.status == ngl::core::RunStatus::Ok);
  REQUIRE(ngl::core::isBytecode(built.bytes));
  REQUIRE(ngl::core::bytecodePathFor("привітання.слв") == "привітання.слвб");
  REQUIRE(ngl::core::bytecodePathFor("нотатка.txt") == "нотатка.txt.слвб");

  std::ostringstream fromImage;
  REQUIRE(engine.disassembleBytecode(built.bytes, fromImage).status == ngl::core::RunStatus::Ok);
  REQUIRE(fromImage.str() == fromSource.str());

  std::ostringstream ranSource;
  std::ostringstream ranImage;
  REQUIRE(engine.run(source, ranSource).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.runBytecode(built.bytes, ranImage).status == ngl::core::RunStatus::Ok);
  REQUIRE(ranImage.str() == ranSource.str());
  REQUIRE(ranImage.str() == "12\n");

  const auto crash = engine.buildBytecode("написати 1 / 0.\n");
  REQUIRE(crash.status == ngl::core::RunStatus::Ok);
  std::ostringstream crashOut;
  const auto crashRun = engine.runBytecode(crash.bytes, crashOut);
  REQUIRE(crashRun.status == ngl::core::RunStatus::Error);
  REQUIRE(crashOut.str().empty());
  REQUIRE(crashRun.message.empty());
  REQUIRE(crashRun.diagnostics.front().line == 1);

  std::string foreign = crash.bytes;
  REQUIRE(foreign.size() > 8);
  foreign[4] = static_cast<char>(99);
  foreign[5] = 0;
  foreign[6] = 0;
  foreign[7] = 0;
  std::ostringstream foreignOut;
  const auto rejected = engine.runBytecode(foreign, foreignOut);
  REQUIRE(rejected.status == ngl::core::RunStatus::Error);
  REQUIRE(foreignOut.str().empty());
  REQUIRE(rejected.diagnostics.empty());
  REQUIRE(rejected.message.find("99") != std::string::npos);
  REQUIRE(rejected.message.find(std::to_string(ngl::core::kBytecodeVersion)) != std::string::npos);
  std::ostringstream rejectedListing;
  const auto rejectedListingResult = engine.disassembleBytecode(foreign, rejectedListing);
  REQUIRE(rejectedListingResult.status == ngl::core::RunStatus::Error);
  REQUIRE(rejectedListing.str().empty());

  const auto broken = engine.runBytecode(built.bytes.substr(0, 8), foreignOut);
  REQUIRE(broken.status == ngl::core::RunStatus::Error);
  REQUIRE(broken.message.find("пошкоджено") != std::string::npos);

  const auto notBytecode = engine.runBytecode("нехай x це 1.\n", foreignOut);
  REQUIRE(notBytecode.message.find("не є байткодом") != std::string::npos);

  const auto root = std::filesystem::temp_directory_path() / "nightingale-bytecode";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  const auto included = root / "збій.слв";
  {
    std::ofstream output(included, std::ios::binary);
    output << "написати 1 / 0.\n";
  }
  const std::string mainSource = "включити «збій.слв».\n";
  const std::string entry = (root / "головна.слв").string();
  std::ostringstream sourceRun;
  const auto sourceResult = engine.run(mainSource, sourceRun, nullptr, nullptr, entry);
  const auto image = engine.buildBytecode(mainSource, entry);
  REQUIRE(image.status == ngl::core::RunStatus::Ok);
  std::ostringstream imageListing;
  std::ostringstream sourceListing;
  REQUIRE(engine.disassemble(mainSource, sourceListing, entry).status == ngl::core::RunStatus::Ok);
  REQUIRE(engine.disassembleBytecode(image.bytes, imageListing).status == ngl::core::RunStatus::Ok);
  REQUIRE(imageListing.str() == sourceListing.str());
  std::ostringstream imageRun;
  const auto imageResult = engine.runBytecode(image.bytes, imageRun);
  REQUIRE(sourceResult.status == ngl::core::RunStatus::Error);
  REQUIRE(imageResult.status == ngl::core::RunStatus::Error);
  REQUIRE(imageRun.str().empty());
  REQUIRE(imageResult.diagnostics.front().line == sourceResult.diagnostics.front().line);
  REQUIRE(imageResult.diagnostics.front().path == sourceResult.diagnostics.front().path);
  REQUIRE(imageResult.diagnostics.front().path.find("збій.слв") != std::string::npos);
  std::filesystem::remove_all(root);

  const std::string longSource = "написати «" + std::string(400, 'A') + "».\n";
  const auto compressed = engine.buildBytecode(longSource);
  REQUIRE(compressed.status == ngl::core::RunStatus::Ok);
  REQUIRE(compressed.bytes.size() > 12);
  const auto containerVersion = static_cast<unsigned char>(compressed.bytes[4]);
  REQUIRE(containerVersion == ngl::core::kBytecodeCompressedVersion);
  std::ostringstream compressedRun;
  REQUIRE(engine.runBytecode(compressed.bytes, compressedRun).status == ngl::core::RunStatus::Ok);
  REQUIRE(compressedRun.str() == std::string(400, 'A') + "\n");

  std::uint32_t rawSize = 0;
  for (int shift = 0; shift < 32; shift += 8) {
    rawSize |=
      static_cast<std::uint32_t>(static_cast<unsigned char>(compressed.bytes[8 + shift / 8]))
      << shift;
  }
  std::string payload(rawSize, '\0');
  z_stream stream{};
  REQUIRE(inflateInit(&stream) == Z_OK);
  stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(compressed.bytes.data() + 12));
  stream.avail_in = static_cast<uInt>(compressed.bytes.size() - 12);
  stream.next_out = reinterpret_cast<Bytef *>(payload.data());
  stream.avail_out = rawSize;
  REQUIRE(inflate(&stream, Z_FINISH) == Z_STREAM_END);
  REQUIRE(stream.total_in == compressed.bytes.size() - 12);
  inflateEnd(&stream);
  std::string plain = "SLVB";
  for (int shift = 0; shift < 32; shift += 8) {
    plain.push_back(static_cast<char>((ngl::core::kBytecodeVersion >> shift) & 0xFF));
  }
  plain += payload;
  std::ostringstream plainRun;
  REQUIRE(engine.runBytecode(plain, plainRun).status == ngl::core::RunStatus::Ok);
  REQUIRE(plainRun.str() == compressedRun.str());
}

TEST_CASE("List element assignment and square root") {
  ngl::core::Engine engine;
  std::ostringstream stream;
  const char *source = R"(нехай елемент це 4.
нехай числа це список з 1 та 2.
нехай елемент 2 у числах це елемент.
написати елемент 2 у числах.
написати квадратний-корінь з 9.
нехай матриця це список з (список з 1 та 2) та (список з 3 та 4).
нехай елемент 1 у (елемент 2 у матриці) це 9.
написати елемент 1 у (елемент 2 у матриці).
)";
  REQUIRE(engine.run(source, stream).status == ngl::core::RunStatus::Ok);
  REQUIRE(stream.str() == "4\n3\n9\n");

  std::ostringstream negative;
  const auto root = engine.run("написати квадратний-корінь з -4.", negative);
  REQUIRE(root.status == ngl::core::RunStatus::Error);
  REQUIRE_FALSE(root.diagnostics.empty());
  REQUIRE(root.diagnostics.front().message.find("корінь") != std::string::npos);

  std::ostringstream retired;
  const auto oldName = engine.run("написати корінь з 9.", retired);
  REQUIRE(oldName.status == ngl::core::RunStatus::Error);
  REQUIRE(oldName.diagnostics.front().message.find("аргумент") != std::string::npos);
}

TEST_CASE("School mathematics", "[vm]") {
  ngl::core::Engine engine;
  std::ostringstream stream;
  const char *source = R"(написати синус 30.
написати косинус 60.
написати тангенс 45.
написати котангенс 45.
написати косинус 90.
написати арксинус 0.5.
написати арккосинус 0.5.
написати арктангенс 1.
написати арккотангенс 0.
написати арккотангенс -1.
написати градуси пі.
написати градуси (радіани 180).
написати натуральний-логарифм е.
написати експонента 0.
написати десятковий-логарифм 100.
написати логарифм з 8 та 2.
написати корінь з 8 та 3.
написати корінь з -8 та 3.
написати корінь з 9 та 2.
написати нсд з -12 та 18.
написати нсд з 0 та 15.
написати нск з 4 та 6.
написати факторіал 0.
написати факторіал 5.
написати перестановки 4.
написати комбінації з 5, 2.
написати розміщення з 5 та 2.
написати знак 0.
написати знак 4.
написати знак -2.
написати гіпотенуза з 5 та 12.
написати середнє з список з 1, 2 та 3.
написати відсоток з 80 та 20.
написати округлити з 1.239 та 2.
написати округлити з 123 та -1.
написати синуса з 30.
написати синус 30 + косинус 60.
якщо е > 2.7 і е < 2.8 тоді
    написати «сталі».
кінець.
)";
  const auto result = engine.run(source, stream);
  if (result.status != ngl::core::RunStatus::Ok) {
    for (const auto &diagnostic : result.diagnostics) {
      INFO(ngl::core::formatDiagnostic(diagnostic));
    }
  }
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(stream.str() == "0.5\n"
                          "0.5\n"
                          "1\n"
                          "1\n"
                          "0\n"
                          "30\n"
                          "60\n"
                          "45\n"
                          "90\n"
                          "135\n"
                          "180\n"
                          "180\n"
                          "1\n"
                          "1\n"
                          "2\n"
                          "3\n"
                          "2\n"
                          "-2\n"
                          "3\n"
                          "6\n"
                          "15\n"
                          "12\n"
                          "1\n"
                          "120\n"
                          "24\n"
                          "10\n"
                          "20\n"
                          "0\n"
                          "1\n"
                          "-1\n"
                          "13\n"
                          "2\n"
                          "16\n"
                          "1.24\n"
                          "120\n"
                          "0.5\n"
                          "1\n"
                          "сталі\n");

  std::ostringstream listing;
  REQUIRE(engine.disassemble("написати синус 30.", listing).status == ngl::core::RunStatus::Ok);
  REQUIRE(listing.str().find("синус") != std::string::npos);

  const auto failed = [&](const char *program) {
    std::ostringstream discarded;
    return engine.run(program, discarded);
  };
  const auto tangent = failed("написати тангенс 90.");
  REQUIRE(tangent.status == ngl::core::RunStatus::Error);
  REQUIRE(tangent.diagnostics.front().message.find("Тангенс") != std::string::npos);
  const auto cotangent = failed("написати котангенс 180.");
  REQUIRE(cotangent.diagnostics.front().message.find("Котангенс") != std::string::npos);
  const auto arc = failed("написати арксинус 2.");
  REQUIRE(arc.diagnostics.front().message.find("Арксинус") != std::string::npos);
  const auto logarithm = failed("написати логарифм з 8 та 1.");
  REQUIRE(logarithm.diagnostics.front().message.find("Основа") != std::string::npos);
  const auto evenRoot = failed("написати корінь з -4 та 2.");
  REQUIRE(evenRoot.diagnostics.front().message.find("парного") != std::string::npos);
  const auto factorial = failed("написати факторіал -1.");
  REQUIRE(factorial.diagnostics.front().message.find("невід") != std::string::npos);
#ifdef NGL_USE_GMP
  const auto huge = failed("написати факторіал 10001.");
  REQUIRE(huge.diagnostics.front().message.find("занадто") != std::string::npos);
#endif
  const auto zeroGcd = failed("написати нсд з 0 та 0.");
  REQUIRE(zeroGcd.diagnostics.front().message.find("нул") != std::string::npos);
  const auto zeroLcm = failed("написати нск з 0 та 4.");
  REQUIRE(zeroLcm.diagnostics.front().message.find("нул") != std::string::npos);
  const auto choose = failed("написати комбінації з 3 та 5.");
  REQUIRE(choose.diagnostics.front().message.find("більш") != std::string::npos);
  const auto average = failed("написати середнє з список.");
  REQUIRE(average.status == ngl::core::RunStatus::Error);
  REQUIRE(average.diagnostics.front().message.find("непорожн") != std::string::npos);
  std::ostringstream own;
  const auto shadow =
    engine.run("дія синус з кута дає\nповернути кута.\nкінець.\nнаписати синус 30.\n", own);
  REQUIRE(shadow.status == ngl::core::RunStatus::Ok);
  REQUIRE(own.str() == "30\n");
}

#ifdef NGL_USE_GMP
TEST_CASE("Exact integers beyond ordinary range", "[vm]") {
  ngl::core::Engine engine;
  const auto printed = [&](const char *source) {
    std::ostringstream stream;
    const auto result = engine.run(source, stream);
    INFO(stream.str());
    REQUIRE(result.status == ngl::core::RunStatus::Ok);
    return stream.str();
  };
  REQUIRE(printed("написати факторіал 20.") == "2432902008176640000\n");
  REQUIRE(printed("написати факторіал 20 + 1.") == "2432902008176640001\n");
  REQUIRE(printed("написати факторіал 25.") == "15511210043330985984000000\n");
  REQUIRE(printed("написати перестановки 20.") == "2432902008176640000\n");
  REQUIRE(printed("написати факторіал 20 / 10.") == "243290200817664000\n");
  REQUIRE(printed("написати комбінації з 100 та 20.") == "535983370403809682970\n");
  REQUIRE(printed("написати нск з 1000000000000000 та 1000000000000001.") ==
          "1000000000000001000000000000000\n");
  REQUIRE(printed("якщо факторіал 21 > факторіал 20 тоді\n"
                  "    написати «більше».\n"
                  "кінець.\n") == "більше\n");
  REQUIRE(printed("написати (нск з 1000000000000000 та 1) = 1000000000000000.") == "так\n");
  REQUIRE_FALSE(printed("написати модуль (нск з 1000000000000000 та 1).").empty());
  REQUIRE_FALSE(printed("написати середнє з список з (нск з 1000000000000000 та 1).").empty());
  const auto failed = [&](const char *program) {
    std::ostringstream discarded;
    return engine.run(program, discarded);
  };
  const auto fraction = failed("написати факторіал 20 / 23.");
  REQUIRE(fraction.status == ngl::core::RunStatus::Error);
  REQUIRE(fraction.diagnostics.front().message.find("цілим") != std::string::npos);
  const auto mixed = failed("написати факторіал 20 + 0.5.");
  REQUIRE(mixed.diagnostics.front().message.find("ціле") != std::string::npos);
  const auto sine = failed("написати синус (факторіал 20).");
  REQUIRE(sine.diagnostics.front().message.find("завелике") != std::string::npos);
  const auto mean = failed("написати середнє з список з (факторіал 20).");
  REQUIRE(mean.diagnostics.front().message.find("завелике") != std::string::npos);
}
#endif

TEST_CASE("Named action arguments and extra math") {
  ngl::core::Engine engine;
  std::ostringstream stream;
  const char *source = R"(дія площа з шириною та висотою дає
    повернути ширина * 10 + висота.
кінець.
написати площа з 2 та 3.
написати площа з висотою = 3 та шириною = 2.
написати площа з ширина = 2 та висота = 3.
написати квадратний-корінь з 9.
написати мінімум з 4 та -3.
написати максимум з 4 та -3.
написати донизу з -1.2.
написати догори з 3.2.
сіяти з 7.
написати випадкове з 1 та 6.
якщо пі > 3 і пі < 4 тоді
    написати «пі».
кінець.
)";
  REQUIRE(engine.run(source, stream).status == ngl::core::RunStatus::Ok);
  std::ostringstream again;
  REQUIRE(engine.run(source, again).status == ngl::core::RunStatus::Ok);
  REQUIRE(stream.str() == again.str());
  const std::string prefix = "23\n23\n23\n3\n-3\n4\n-2\n4\n";
  REQUIRE(stream.str().starts_with(prefix));
  REQUIRE(stream.str().ends_with("пі\n"));
  const auto value = std::stoi(stream.str().substr(prefix.size()));
  REQUIRE(value >= 1);
  REQUIRE(value <= 6);

  const auto missing = engine.run("дія площа з шириною та висотою дає\n"
                                  "повернути ширина.\nкінець.\n"
                                  "написати площа з шириною = 1.\n",
                                  stream);
  REQUIRE(missing.status == ngl::core::RunStatus::Error);
  REQUIRE(missing.diagnostics.front().message.find("Бракує") != std::string::npos);

  const auto unknown = engine.run("дія площа з шириною та висотою дає\n"
                                  "повернути ширина.\nкінець.\n"
                                  "написати площа з глибиною = 1 та шириною = 2.\n",
                                  stream);
  REQUIRE(unknown.status == ngl::core::RunStatus::Error);
  REQUIRE(unknown.diagnostics.front().message.find("немає параметра") != std::string::npos);

  const auto duplicate = engine.run("дія площа з шириною та висотою дає\n"
                                    "повернути ширина.\nкінець.\n"
                                    "написати площа з шириною = 1 та шириною = 2.\n",
                                    stream);
  REQUIRE(duplicate.status == ngl::core::RunStatus::Error);
  REQUIRE(duplicate.diagnostics.front().message.find("двічі") != std::string::npos);

  const auto mixed = engine.run("дія площа з шириною та висотою дає\n"
                                "повернути ширина.\nкінець.\n"
                                "написати площа з 1 та висотою = 2.\n",
                                stream);
  REQUIRE(mixed.status == ngl::core::RunStatus::Error);
  REQUIRE(mixed.diagnostics.front().message.find("змішувати") != std::string::npos);

  const auto low = engine.run("сіяти з 1.\nнаписати випадкове з 6 та 1.\n", stream);
  REQUIRE(low.status == ngl::core::RunStatus::Error);
  REQUIRE(low.diagnostics.front().message.find("Нижня межа") != std::string::npos);
}

TEST_CASE("Record fields, methods and list operations") {
  ngl::core::Engine engine;
  const char *source = R"(запис точка має
    дія зсунути з dx та dy дає
        нехай поле x у собі це поле x у собі + dx.
        нехай поле y у собі це поле y у собі + dy.
        повернути себе.
    кінець.
кінець.
запис альфа має
    дія значення дає
        повернути 1.
    кінець.
кінець.
запис бета має
    дія значення дає
        повернути 2.
    кінець.
кінець.
дія парне з числа дає
    повернути (остача з числа та 2) = 0.
кінець.
дія менше з першого та другого дає
    повернути першого < другого.
кінець.
дія подвоїти з числа дає
    повернути числа * 2.
кінець.
дія з-номером з числа та номера дає
    повернути числа + номера.
кінець.
дія сума з накопичення та числа дає
    повернути накопичення + числа.
кінець.
дія з-індексом з накопичення та числа та номера дає
    повернути накопичення + номера.
кінець.
дія за-числом з першого та другого дає
    повернути поле n у першого < поле n у другого.
кінець.
дія погано з першого та другого дає
    повернути 1.
кінець.
нехай а це точка з x 1 та y 2.
нехай б це а.
зсунути у а з dx = 3 та dy = 4.
написати поле x у б.
написати поле y у б.
зсунути у а з 1 та 1.
написати поле x у собі.
)";
  std::ostringstream wrong;
  const auto bareSelf = engine.run(source, wrong);
  REQUIRE(bareSelf.status == ngl::core::RunStatus::Error);
  REQUIRE_FALSE(bareSelf.diagnostics.empty());
  REQUIRE(bareSelf.diagnostics.front().message.find("Невідоме") != std::string::npos);

  const char *program = R"(запис точка має
    дія зсунути з dx та dy дає
        нехай поле x у собі це поле x у собі + dx.
        нехай поле y у собі це поле y у собі + dy.
        повернути себе.
    кінець.
кінець.
запис альфа має
    дія значення дає
        повернути 1.
    кінець.
кінець.
запис бета має
    дія значення дає
        повернути 2.
    кінець.
кінець.
дія парне з числа дає
    повернути (остача з числа та 2) = 0.
кінець.
дія менше з першого та другого дає
    повернути першого < другого.
кінець.
дія подвоїти з числа дає
    повернути числа * 2.
кінець.
дія з-номером з числа та номера дає
    повернути числа + номера.
кінець.
дія сума з накопичення та числа дає
    повернути накопичення + числа.
кінець.
дія з-індексом з накопичення та числа та номера дає
    повернути накопичення + номера.
кінець.
дія за-числом з першого та другого дає
    повернути поле n у першого < поле n у другого.
кінець.
нехай а це точка з x 1 та y 2.
нехай б це а.
зсунути у а з dx = 3 та dy = 4.
написати поле x у б.
написати поле y у б.
зсунути у а з 1 та 1.
написати поле x у б.
написати значення у альфа з x 0.
написати значення у бета з x 0.
нехай простий це запис з x 1 та y 2.
нехай спільний це простий.
нехай поле x у простий це 9.
написати поле x у спільний.
нехай числа це список з 3, 1, 4 та 1.
нехай відібрані це відібрати числа дією парне.
нехай за-зростанням це впорядкувати числа дією менше.
нехай подвоєні це перетворити числа дією подвоїти.
нехай зсунуті це перетворити числа дією з-номером.
нехай знайдене це знайти дію парне у числах.
нехай місце-дії це номер дії парне у числах.
нехай місце це номер 4 у числах.
нехай бракує це номер 9 у числах.
нехай є це містить 4 у числах.
нехай немає це містить 9 у числах.
нехай інші це список з 4 та 5.
нехай разом це з'єднати числа та інші.
нехай унікальні-числа це унікальні числа.
нехай навпаки це обернути числа.
нехай сума-від це скласти числа дією сума від 0.
нехай сума-без це скласти список з 2 та 3 дією сума.
нехай сума-індекс це скласти список з 10 та 20 дією з-індексом від 0.
нехай порожня-сума це скласти список дією сума від 7.
нехай усі-парні це усі числа дією парне.
нехай є-парне це якесь числа дією парне.
нехай пари це список з (запис з n 1 та m 10), (запис з n 1 та m 20) та (запис з n 0 та m 30).
нехай готові це впорядкувати пари дією за-числом.
нехай вкладений це список з 1.
нехай зовні це список з вкладений.
нехай копія це обернути зовні.
додати 9 до списку елемент 1 у копія.
написати відібрані.
написати за-зростанням.
написати подвоєні.
написати зсунуті.
написати знайдене.
написати місце-дії.
написати місце.
написати бракує.
написати є.
написати немає.
написати разом.
написати унікальні-числа.
написати навпаки.
написати числа.
написати інші.
написати сума-від.
написати сума-без.
написати сума-індекс.
написати порожня-сума.
написати усі-парні.
написати є-парне.
написати поле m у елемент 1 у готові.
написати поле m у елемент 2 у готові.
написати поле m у елемент 3 у готові.
написати вкладений.
написати відібрати список дією парне.
написати усі список дією парне.
написати якесь список дією парне.
)";
  std::ostringstream stream;
  const auto ran = engine.run(program, stream);
  const std::string failure =
    ran.diagnostics.empty() ? ran.message : ran.diagnostics.front().message;
  INFO(failure);
  REQUIRE(ran.status == ngl::core::RunStatus::Ok);
  REQUIRE(stream.str() == "4\n6\n5\n1\n2\n9\n"
                          "[4]\n[1, 1, 3, 4]\n[6, 2, 8, 2]\n[4, 3, 7, 5]\n"
                          "4\n3\n3\nпорожнє\nтак\nні\n"
                          "[3, 1, 4, 1, 4, 5]\n[3, 1, 4]\n[1, 4, 1, 3]\n"
                          "[3, 1, 4, 1]\n[4, 5]\n"
                          "9\n5\n3\n7\nні\nтак\n"
                          "30\n10\n20\n"
                          "[1, 9]\n[]\nтак\nні\n");

  std::ostringstream plain;
  const auto unknown = engine.run("нехай простий це запис з x 1.\nзначення у простий.\n", plain);
  REQUIRE(unknown.status == ngl::core::RunStatus::Error);
  REQUIRE(unknown.diagnostics.front().message.find("Невідома дія") != std::string::npos);
  const auto noMethod = engine.run("запис точка має\n"
                                   "дія зсунути з dx та dy дає\n"
                                   "повернути себе.\nкінець.\nкінець.\n"
                                   "нехай простий це запис з x 1.\n"
                                   "зсунути у простий з 1 та 1.\n",
                                   plain);
  REQUIRE(noMethod.status == ngl::core::RunStatus::Error);
  REQUIRE(noMethod.diagnostics.front().message.find("немає дії") != std::string::npos);

  std::ostringstream itself;
  const auto cycle = engine.run("нехай а це запис з x 1.\nнехай поле x у а це а.\n", itself);
  REQUIRE(cycle.status == ngl::core::RunStatus::Error);
  REQUIRE(cycle.diagnostics.front().message.find("сам себе") != std::string::npos);

  std::ostringstream emptyFold;
  const auto fold = engine.run("дія сума з накопичення та числа дає\n"
                               "повернути накопичення + числа.\nкінець.\n"
                               "скласти список дією сума.\n",
                               emptyFold);
  REQUIRE(fold.status == ngl::core::RunStatus::Error);
  REQUIRE(fold.diagnostics.front().message.find("порожній список") != std::string::npos);

  std::ostringstream badSort;
  const auto unordered = engine.run("дія погано з першого та другого дає\n"
                                    "повернути 1.\nкінець.\n"
                                    "нехай числа це список з 2 та 1.\n"
                                    "впорядкувати числа дією погано.\n",
                                    badSort);
  REQUIRE(unordered.status == ngl::core::RunStatus::Error);
  REQUIRE(unordered.diagnostics.front().message.find("так або ні") != std::string::npos);

  const auto shaped = engine.buildBytecode(program);
  REQUIRE(shaped.status == ngl::core::RunStatus::Ok);
  REQUIRE(static_cast<unsigned char>(shaped.bytes.at(4)) == ngl::core::kBytecodeShapeVersion);
  std::ostringstream fromImage;
  REQUIRE(engine.runBytecode(shaped.bytes, fromImage).status == ngl::core::RunStatus::Ok);
  REQUIRE(fromImage.str() == stream.str());

  const auto plainImage = engine.buildBytecode("написати 1.\n");
  REQUIRE(plainImage.status == ngl::core::RunStatus::Ok);
  const auto plainVersion = static_cast<unsigned char>(plainImage.bytes.at(4));
  REQUIRE((plainVersion == ngl::core::kBytecodeVersion ||
           plainVersion == ngl::core::kBytecodeCompressedVersion));
}

TEST_CASE("Turtle pen draws the same segments", "[vm]") {
  const auto near = [](double value, double expected) {
    REQUIRE(value > expected - 0.001);
    REQUIRE(value < expected + 0.001);
  };
  ngl::core::Engine engine;
  ngl::core::Drawing drawing;
  std::ostringstream output;
  const char *program = "колір пера «синій».\n"
                        "уперед 80.\n"
                        "підняти перо.\n"
                        "уперед 10.\n"
                        "опустити перо.\n"
                        "праворуч 90.\n"
                        "уперед 40.\n";
  const auto result = engine.run(program, output, nullptr, nullptr, {}, &drawing);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  const auto segments = drawing.segments();
  REQUIRE(segments.size() == 2);
  near(segments[0].x1, 320);
  near(segments[0].y1, 240);
  near(segments[0].x2, 320);
  near(segments[0].y2, 160);
  REQUIRE(segments[0].color == 0x2563EB);
  REQUIRE(segments[0].width == 2);
  near(segments[1].x1, 320);
  near(segments[1].y1, 150);
  near(segments[1].x2, 360);
  near(segments[1].y2, 150);
  const std::string svg = ngl::core::drawingSvg(segments, drawing.width(), drawing.height());
  REQUIRE(drawing.width() == 640);
  REQUIRE(drawing.height() == 480);
  REQUIRE(svg.find("width=\"640\"") != std::string::npos);
  REQUIRE(svg.find("height=\"480\"") != std::string::npos);
  REQUIRE(svg.find("x1=\"320\"") != std::string::npos);
  REQUIRE(svg.find("stroke=\"#2563eb\"") != std::string::npos);
  REQUIRE(svg.find("stroke-width=\"2\"") != std::string::npos);
  REQUIRE(ngl::core::drawingSvg({}).empty());
  ngl::core::Drawing again;
  std::ostringstream repeated;
  REQUIRE(engine.run(program, repeated, nullptr, nullptr, {}, &again).status ==
          ngl::core::RunStatus::Ok);
  REQUIRE(again.segments() == segments);

  ngl::core::Drawing cleared;
  std::ostringstream clearOutput;
  REQUIRE(engine
            .run("уперед 10.\nочистити малюнок.\nуперед 5.\n", clearOutput, nullptr, nullptr, {},
                 &cleared)
            .status == ngl::core::RunStatus::Ok);
  REQUIRE(cleared.segments().size() == 1);
  near(cleared.segments()[0].y1, 240);
  near(cleared.segments()[0].y2, 235);

  ngl::core::Drawing home;
  std::ostringstream homeOutput;
  REQUIRE(engine
            .run("уперед 30.\nдодому.\nколір пера «#ff00aa».\nуперед 10.\n", homeOutput, nullptr,
                 nullptr, {}, &home)
            .status == ngl::core::RunStatus::Ok);
  REQUIRE(home.segments().size() == 2);
  REQUIRE(home.segments()[1].color == 0xFF00AA);
  near(home.segments()[1].y1, 240);

  std::ostringstream hidden;
  const auto shadow = engine.run("нехай уперед це 4.\nуперед 80.\n", hidden);
  REQUIRE(shadow.status == ngl::core::RunStatus::Error);
  REQUIRE(shadow.diagnostics.front().message.find("не є дією") != std::string::npos);

  std::ostringstream owned;
  ngl::core::Drawing quiet;
  const auto own = engine.run("дія уперед з відстані дає\n"
                              "повернути відстані.\n"
                              "кінець.\n"
                              "уперед 5.\n"
                              "написати «готово».\n",
                              owned, nullptr, nullptr, {}, &quiet);
  REQUIRE(own.status == ngl::core::RunStatus::Ok);
  REQUIRE(owned.str() == "готово\n");
  REQUIRE(quiet.empty());

  std::ostringstream badOutput;
  ngl::core::Drawing thick;
  std::ostringstream thickOutput;
  REQUIRE(
    engine.run("товщина пера 5.\nуперед 10.\n", thickOutput, nullptr, nullptr, {}, &thick).status ==
    ngl::core::RunStatus::Ok);
  REQUIRE(thick.segments().size() == 1);
  REQUIRE(thick.segments()[0].width == 5);
  REQUIRE(ngl::core::drawingSvg(thick.segments(), thick.width(), thick.height())
            .find("stroke-width=\"5\"") != std::string::npos);
  ngl::core::Drawing sized;
  std::ostringstream sizedOutput;
  REQUIRE(engine.run("полотно 200 на 100.\nуперед 10.\n", sizedOutput, nullptr, nullptr, {}, &sized)
            .status == ngl::core::RunStatus::Ok);
  REQUIRE(sized.width() == 200);
  REQUIRE(sized.height() == 100);
  REQUIRE(sized.segments().size() == 1);
  near(sized.segments()[0].x1, 100);
  near(sized.segments()[0].y1, 50);
  near(sized.segments()[0].x2, 100);
  near(sized.segments()[0].y2, 40);
  const std::string sizedSvg =
    ngl::core::drawingSvg(sized.segments(), sized.width(), sized.height());
  REQUIRE(sizedSvg.find("width=\"200\"") != std::string::npos);
  REQUIRE(sizedSvg.find("height=\"100\"") != std::string::npos);
  REQUIRE(sizedSvg.find("viewBox=\"0 0 200 100\"") != std::string::npos);
  ngl::core::Drawing kept;
  REQUIRE(engine
            .run("уперед 10.\nполотно 200 на 100.\nуперед 10.\n", sizedOutput, nullptr, nullptr, {},
                 &kept)
            .status == ngl::core::RunStatus::Ok);
  REQUIRE(kept.segments().size() == 2);
  near(kept.segments()[1].x1, 100);
  near(kept.segments()[1].y1, 50);
  std::ostringstream twice;
  const auto secondCanvas = engine.run("полотно 200 на 100.\nполотно 300 на 300.\n", twice);
  REQUIRE(secondCanvas.status == ngl::core::RunStatus::Error);
  REQUIRE(secondCanvas.diagnostics.front().message.find("один раз") != std::string::npos);
  std::ostringstream nested;
  const auto inside = engine.run("якщо так тоді\nполотно 200 на 100.\nкінець.\n", nested);
  REQUIRE(inside.status == ngl::core::RunStatus::Error);
  REQUIRE(inside.diagnostics.front().message.find("верхньому рівні") != std::string::npos);
  std::ostringstream badCanvas;
  const auto zeroCanvas = engine.run("полотно 0 на 10.\n", badCanvas);
  REQUIRE(zeroCanvas.status == ngl::core::RunStatus::Error);
  REQUIRE(zeroCanvas.diagnostics.front().message.find("додатними числами") != std::string::npos);
  std::ostringstream thin;
  const auto zero = engine.run("товщина пера 0.\n", thin);
  REQUIRE(zero.status == ngl::core::RunStatus::Error);
  REQUIRE(zero.diagnostics.front().message.find("додатним числом") != std::string::npos);

  const auto bad = engine.run("колір пера «фіолетовий».\n", badOutput);
  REQUIRE(bad.status == ngl::core::RunStatus::Error);
  REQUIRE(bad.diagnostics.front().message.find("Невідомий колір") != std::string::npos);
}

TEST_CASE("A record template and its sample agree", "[vm]") {
  ngl::core::Engine engine;
  const char *templated = R"(запис точка має
    дія зсунути з dx та dy дає
        нехай поле x у собі це поле x у собі + dx.
        нехай поле y у собі це поле y у собі + dy.
        повернути себе.
    кінець.
кінець.
нехай точка це запис з x 2 та y 5.
нехай а це точка.
нехай б це точка.
написати поле x у а.
написати поле y у а.
зсунути у а з dx = 1 та dy = 0.
написати поле x у а.
написати поле x у б.
нехай в це точка з x 9.
написати поле x у в.
написати поле y у в.
)";
  std::ostringstream sampled;
  const auto withSample = engine.run(templated, sampled);
  REQUIRE(withSample.status == ngl::core::RunStatus::Ok);
  REQUIRE(sampled.str() == "2\n5\n3\n2\n9\n5\n");

  const char *bare = R"(запис точка має
    дія показати дає
        нехай поле x у собі це поле x у собі.
        нехай поле y у собі це поле y у собі.
        повернути себе.
    кінець.
кінець.
нехай а це точка.
написати поле x у а.
написати поле y у а.
)";
  std::ostringstream emptyFields;
  const auto onlyTemplate = engine.run(bare, emptyFields);
  REQUIRE(onlyTemplate.status == ngl::core::RunStatus::Ok);
  REQUIRE(emptyFields.str() == "порожнє\nпорожнє\n");

  std::ostringstream plain;
  const auto value = engine.run("нехай точка це запис з x 2 та y 5.\n"
                                "нехай інша це точка.\n"
                                "нехай поле x у точка це 8.\n"
                                "написати поле x у інша.\n",
                                plain);
  REQUIRE(value.status == ngl::core::RunStatus::Ok);
  REQUIRE(plain.str() == "8\n");

  std::ostringstream clash;
  const auto hidden = engine.run("запис точка має\nкінець.\nнехай точка це 5.\n", clash);
  REQUIRE(hidden.status == ngl::core::RunStatus::Error);
  REQUIRE(hidden.diagnostics.front().message.find("шаблоном") != std::string::npos);
}
