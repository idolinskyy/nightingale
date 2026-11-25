#include <core/engine.hpp>

#include <fstream>
#include <iostream>
#include <print>
#include <string>

namespace {

void printHelp() {
  std::println("Соловей — інтерпретатор керованої української.");
  std::println("  nightingale файл.слв           виконати програму");
  std::println("  nightingale файл.слвб         виконати зібраний байткод");
  std::println("  nightingale --зібрати файл    записати поруч файл.слвб");
  std::println("  nightingale --розібрати файл  показати байткод джерела або зібраного файлу");
  std::println("  nightingale --налагоджувати файл [--точка рядок...] зупинити й оглянути стан");
  std::println("  nightingale                   діалог рядок за рядком");
  std::println("У діалозі «скасувати» відкидає незавершене речення.");
  std::println(
    "Речення «включити» бере шлях від файлу з цим реченням, а в діалозі — від поточної теки.");
}

std::string readRaw(const std::string &path, std::string &error) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    error = "Не вдалося відкрити файл «" + path + "».";
    return {};
  }
  return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}

std::string withoutBom(std::string source) {
  if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF &&
      static_cast<unsigned char>(source[1]) == 0xBB &&
      static_cast<unsigned char>(source[2]) == 0xBF) {
    source.erase(0, 3);
  }
  return source;
}

void printDiagnostics(const ngl::core::RunResult &result) {
  if (!result.message.empty()) {
    std::println(std::cerr, "{}", result.message);
  }
  for (const auto &diagnostic : result.diagnostics) {
    std::println(std::cerr, "{}", ngl::core::formatDiagnostic(diagnostic));
  }
}

int runFile(const std::string &path) {
  std::string error;
  const std::string raw = readRaw(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  ngl::core::Engine engine;
  const ngl::core::RunResult result =
    ngl::core::isBytecode(raw) ? engine.runBytecode(raw, std::cout)
                               : engine.run(withoutBom(raw), std::cout, nullptr, nullptr, path);
  printDiagnostics(result);
  return result.status == ngl::core::RunStatus::Ok ? 0 : 1;
}

int assembleFile(const std::string &path) {
  std::string error;
  const std::string raw = readRaw(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  if (ngl::core::isBytecode(raw)) {
    std::println(std::cerr, "Це вже зібраний файл.");
    return 1;
  }
  ngl::core::Engine engine;
  const auto built = engine.buildBytecode(withoutBom(raw), path);
  if (built.status != ngl::core::RunStatus::Ok) {
    ngl::core::RunResult result;
    result.status = built.status;
    result.diagnostics = built.diagnostics;
    result.message = built.message;
    printDiagnostics(result);
    return 1;
  }
  const std::string outputPath = ngl::core::bytecodePathFor(path);
  std::ofstream output(outputPath, std::ios::binary | std::ios::trunc);
  if (!output) {
    std::println(std::cerr, "Не вдалося записати файл «{}».", outputPath);
    return 1;
  }
  output.write(built.bytes.data(), static_cast<std::streamsize>(built.bytes.size()));
  if (!output) {
    std::println(std::cerr, "Не вдалося записати файл «{}».", outputPath);
    return 1;
  }
  std::println("Записано «{}».", outputPath);
  return 0;
}

int disassembleFile(const std::string &path) {
  std::string error;
  const std::string raw = readRaw(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  ngl::core::Engine engine;
  const auto result = ngl::core::isBytecode(raw)
                        ? engine.disassembleBytecode(raw, std::cout)
                        : engine.disassemble(withoutBom(raw), std::cout, path);
  printDiagnostics(result);
  return result.status == ngl::core::RunStatus::Ok ? 0 : 1;
}

int debugFile(const std::string &path, const ngl::core::DebugOptions &options) {
  std::string error;
  const std::string raw = readRaw(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  if (ngl::core::isBytecode(raw)) {
    std::println(std::cerr, "Налагодження зібраного файлу ще не підтримується.");
    return 1;
  }
  const std::string source = withoutBom(raw);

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
  if (argument == "--зібрати") {
    if (argc < 3) {
      std::println(std::cerr, "Після --зібрати потрібен файл.");
      return 1;
    }
    return assembleFile(argv[2]);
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
