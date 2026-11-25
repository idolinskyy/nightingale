#include <core/engine.hpp>

#include <fstream>
#include <iostream>
#include <print>
#include <string>

namespace {

void printHelp() {
  std::println("Соловей — інтерпретатор керованої української.");
  std::println("  nightingale файл.слв           виконати програму");
  std::println("  nightingale --розібрати файл  показати байткод");
  std::println("  nightingale --налагоджувати файл [--точка рядок...] зупинити й оглянути стан");
  std::println("  nightingale                   діалог рядок за рядком");
  std::println("У діалозі «скасувати» відкидає незавершене речення.");
  std::println(
    "Речення «включити» бере шлях від файлу з цим реченням, а в діалозі — від поточної теки.");
}

std::string readFile(const std::string &path, std::string &error) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    error = "Не вдалося відкрити файл «" + path + "».";
    return {};
  }
  std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
  if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF &&
      static_cast<unsigned char>(source[1]) == 0xBB &&
      static_cast<unsigned char>(source[2]) == 0xBF) {
    source.erase(0, 3);
  }
  return source;
}

void printDiagnostics(const ngl::core::RunResult &result) {
  for (const auto &diagnostic : result.diagnostics) {
    std::println(std::cerr, "{}", ngl::core::formatDiagnostic(diagnostic));
  }
}

int runFile(const std::string &path) {
  std::string error;
  const std::string source = readFile(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  ngl::core::Engine engine;
  const auto result = engine.run(source, std::cout, nullptr, nullptr, path);
  printDiagnostics(result);
  return result.status == ngl::core::RunStatus::Ok ? 0 : 1;
}

int disassembleFile(const std::string &path) {
  std::string error;
  const std::string source = readFile(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  ngl::core::Engine engine;
  const auto result = engine.disassemble(source, std::cout, path);
  printDiagnostics(result);
  return result.status == ngl::core::RunStatus::Ok ? 0 : 1;
}

int debugFile(const std::string &path, const ngl::core::DebugOptions &options) {
  std::string error;
  const std::string source = readFile(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }

  ngl::core::Engine engine;
  ngl::core::DebugOptions debugOptions = options;
  debugOptions.stopOnStart = true;
  std::string command;
  const auto result = engine.runDebug(
    source, std::cout, debugOptions,
    [&command](const ngl::core::DebugSnapshot &snapshot) {
      std::println("Пауза: {}рядок {}, стовпець {}",
                   snapshot.path.empty() ? "" : snapshot.path + ", ", snapshot.line,
                   snapshot.column);
      std::println("Значення:");
      for (const auto &variable : snapshot.globals) {
        std::println("  {}: {} ({})", variable.name, variable.value, variable.type);
      }
      std::println("Стік викликів:");
      for (const auto &frame : snapshot.stack) {
        std::println("  {}: рядок {}, виклик на рядку {}", frame.name, frame.line, frame.callLine);
        for (const auto &variable : frame.locals) {
          std::println("    {}: {} ({})", variable.name, variable.value, variable.type);
        }
      }
      while (true) {
        std::print("налагоджувач> ");
        if (!std::getline(std::cin, command)) {
          return ngl::core::DebugCommand::Stop;
        }
        if (command == "продовжити" || command == "c") {
          return ngl::core::DebugCommand::Continue;
        }
        if (command == "крок" || command == "n") {
          return ngl::core::DebugCommand::StepSentence;
        }
        if (command == "усередину" || command == "i") {
          return ngl::core::DebugCommand::StepInto;
        }
        if (command == "зупинити" || command == "s") {
          return ngl::core::DebugCommand::Stop;
        }
        std::println("Команди: продовжити, крок, усередину, зупинити");
      }
    },
    nullptr, nullptr, path);
  printDiagnostics(result);
  return result.status == ngl::core::RunStatus::Ok ? 0 : 1;
}

int repl() {
  std::println(
    "Соловей. Введіть речення. «скасувати» відкидає незавершене, кінець введення — вихід.");
  ngl::core::Engine engine;
  ngl::core::Session session;
  std::string line;
  bool waiting = false;
  while (true) {
    std::print("{}", waiting ? "… " : "> ");
    if (!std::getline(std::cin, line)) {
      std::println("");
      break;
    }
    if (line == "скасувати") {
      session.clearPending();
      waiting = false;
      continue;
    }
    const auto result = engine.evaluate(line, session, std::cout);
    if (result.status == ngl::core::RunStatus::Incomplete) {
      waiting = true;
      continue;
    }
    waiting = false;
    printDiagnostics(result);
  }
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  if (argc <= 1) {
    return repl();
  }
  const std::string argument = argv[1];
  if (argument == "--допомога" || argument == "--help" || argument == "-h") {
    printHelp();
    return 0;
  }
  if (argument == "--розібрати") {
    if (argc < 3) {
      std::println(std::cerr, "Після --розібрати потрібен файл.");
      return 1;
    }
    return disassembleFile(argv[2]);
  }
  if (argument == "--налагоджувати") {
    if (argc < 3) {
      std::println(std::cerr, "Після --налагоджувати потрібен файл.");
      return 1;
    }
    ngl::core::DebugOptions options;
    for (int index = 3; index + 1 < argc; ++index) {
      if (std::string(argv[index]) == "--точка") {
        try {
          options.breakpoints.push_back(std::stoi(argv[index + 1]));
        } catch (...) {
          std::println(std::cerr, "Номер рядка точки зупину має бути цілим числом.");
          return 1;
        }
        ++index;
      }
    }
    return debugFile(argv[2], options);
  }
  if (argc != 2) {
    printHelp();
    return 1;
  }
  return runFile(argument);
}
