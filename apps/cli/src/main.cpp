#include <core/drawing.hpp>
#include <core/engine.hpp>

#include <fstream>
#include <iostream>
#include <print>
#include <string>

namespace {

void printHelp() {
  std::println("Соловей {}.", NIGHTINGALE_VERSION);
  std::println("  nightingale --версія          показати номер версії");
  std::println("  nightingale файл.слв           виконати програму");
  std::println("  nightingale файл.слвб         виконати зібраний байткод");
  std::println("  nightingale --перевірити файл зібрати джерело без запуску");
  std::println("  nightingale --форматувати файл вирівняти текст у стандартний вивід");
  std::println("  nightingale --зібрати файл    записати поруч файл.слвб");
  std::println("  nightingale --розібрати файл  показати байткод джерела або зібраного файлу");
  std::println("  nightingale --введення дані.txt програма.слв");
  std::println("                                читати «прочитати» з файлу");
  std::println("  nightingale --малюнок файл.svg програма.слв");
  std::println("                                записати малюнок, якщо перо щось провело");
  std::println("  nightingale --налагоджувати файл [--точка рядок...] [--введення дані.txt]");
  std::println("  nightingale                   діалог рядок за рядком");
  std::println("У діалозі «скасувати» відкидає незавершене речення.");
  std::println(
    "Речення «включити» бере шлях від файлу з цим реченням, а в діалозі — від поточної теки.");
  std::println("Під час налагодження команди лишаються на терміналі, а «прочитати» бере");
  std::println("окремий файл, якщо його задано через --введення.");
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

int runFile(const std::string &path, const std::string &inputPath,
            const std::string &svgPath = {}) {
  std::string error;
  const std::string raw = readRaw(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  std::ifstream inputFile;
  std::istream *input = nullptr;
  if (!inputPath.empty()) {
    inputFile.open(inputPath);
    if (!inputFile) {
      std::println(std::cerr, "Не вдалося відкрити файл «{}».", inputPath);
      return 1;
    }
    input = &inputFile;
  }
  ngl::core::Engine engine;
  ngl::core::Drawing drawing;
  const ngl::core::RunResult result =
    ngl::core::isBytecode(raw)
      ? engine.runBytecode(raw, std::cout, nullptr, input, &drawing)
      : engine.run(withoutBom(raw), std::cout, nullptr, input, path, &drawing);
  printDiagnostics(result);
  if (result.status == ngl::core::RunStatus::Ok && !svgPath.empty() && !drawing.empty()) {
    std::ofstream picture(svgPath, std::ios::binary | std::ios::trunc);
    if (!picture) {
      std::println(std::cerr, "Не вдалося записати малюнок «{}».", svgPath);
      return 1;
    }
    picture << ngl::core::drawingSvg(drawing.segments(), drawing.width(), drawing.height());
  }
  return result.status == ngl::core::RunStatus::Ok ? 0 : 1;
}

int checkFile(const std::string &path) {
  std::string error;
  const std::string raw = readRaw(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  if (ngl::core::isBytecode(raw)) {
    std::println(std::cerr, "Зібраний файл уже не є джерелом.");
    return 1;
  }
  ngl::core::Engine engine;
  const ngl::core::RunResult result = engine.check(withoutBom(raw), path);
  printDiagnostics(result);
  return result.status == ngl::core::RunStatus::Ok ? 0 : 1;
}

int formatFile(const std::string &path) {
  std::string error;
  const std::string raw = readRaw(path, error);
  if (!error.empty()) {
    std::println(std::cerr, "{}", error);
    return 1;
  }
  if (ngl::core::isBytecode(raw)) {
    std::println(std::cerr, "Зібраний файл не форматується.");
    return 1;
  }
  ngl::core::Engine engine;
  const ngl::core::FormatResult result = engine.format(withoutBom(raw));
  if (result.status != ngl::core::RunStatus::Ok) {
    ngl::core::RunResult failed;
    failed.status = result.status;
    failed.diagnostics = result.diagnostics;
    printDiagnostics(failed);
    return 1;
  }
  std::cout << result.text;
  return 0;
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

int debugFile(const std::string &path, const ngl::core::DebugOptions &options,
              const std::string &inputPath) {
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

  std::ifstream inputFile;
  std::istream *input = nullptr;
  if (!inputPath.empty()) {
    inputFile.open(inputPath);
    if (!inputFile) {
      std::println(std::cerr, "Не вдалося відкрити файл «{}».", inputPath);
      return 1;
    }
    input = &inputFile;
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
    nullptr, input, path);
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
  if (argument == "--версія" || argument == "--version") {
    std::println("Соловей {}", NIGHTINGALE_VERSION);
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
  if (argument == "--перевірити") {
    if (argc != 3) {
      std::println(std::cerr, "Після --перевірити потрібен файл.");
      return 1;
    }
    return checkFile(argv[2]);
  }
  if (argument == "--форматувати") {
    if (argc != 3) {
      std::println(std::cerr, "Після --форматувати потрібен файл.");
      return 1;
    }
    return formatFile(argv[2]);
  }
  if (argument == "--введення") {
    if (argc != 4) {
      std::println(std::cerr, "Після --введення потрібні файл введення і програма.");
      return 1;
    }
    return runFile(argv[3], argv[2]);
  }
  if (argument == "--малюнок") {
    if (argc != 4) {
      std::println(std::cerr, "Після --малюнок потрібні файл SVG і програма.");
      return 1;
    }
    return runFile(argv[3], {}, argv[2]);
  }
  if (argument == "--налагоджувати") {
    if (argc < 3) {
      std::println(std::cerr, "Після --налагоджувати потрібен файл.");
      return 1;
    }
    ngl::core::DebugOptions options;
    std::string inputPath;
    for (int index = 3; index < argc; ++index) {
      const std::string flag = argv[index];
      if (flag == "--точка" || flag == "--введення") {
        if (index + 1 >= argc) {
          std::println(std::cerr, "Після {} потрібен аргумент.", flag);
          return 1;
        }
        const std::string value = argv[++index];
        if (flag == "--введення") {
          inputPath = value;
          continue;
        }
        try {
          options.breakpoints.push_back(std::stoi(value));
        } catch (...) {
          std::println(std::cerr, "Номер рядка точки зупину має бути цілим числом.");
          return 1;
        }
      } else {
        std::println(std::cerr, "Невідомий аргумент «{}».", flag);
        return 1;
      }
    }
    return debugFile(argv[2], options, inputPath);
  }
  if (argc != 2) {
    printHelp();
    return 1;
  }
  return runFile(argument, {});
}
