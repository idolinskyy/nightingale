#include "console.hpp"

#include <core/drawing.hpp>
#include <core/engine.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <csignal>
#include <fstream>
#include <iostream>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::atomic<bool> interrupted{false};

void onInterrupt(int) { interrupted.store(true, std::memory_order_relaxed); }

void installInterrupt() {
  struct sigaction action {};
  action.sa_handler = onInterrupt;
  sigemptyset(&action.sa_mask);
  action.sa_flags = 0;
  sigaction(SIGINT, &action, nullptr);
}

} // namespace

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
  std::println(
    "  nightingale --налагоджувати файл.слв|файл.слвб [--точка рядок...] [--введення дані.txt]");
  std::println("  nightingale                   діалог рядок за рядком");
  std::println("У діалозі «скасувати» відкидає незавершене речення, «допомога» показує підказку.");
  std::println("У терміналі стрілки гортають історію, Tab доповнює слово.");
  std::println("Під час налагодження запрошення «налагоджувач>» приймає:");
  std::println("  допомога, продовжити, крок, усередину, зупинити,");
  std::println("  де, змінні, стек, точки, точка N, прибрати N, до N.");
  std::println("Порожній рядок повторює останній рух. «допомога» друкує пояснення.");
  std::println(
    "Речення «включити» бере шлях від файлу з цим реченням, а в діалозі — від поточної теки.");
  std::println(
    "Включення, «прочитати файл» і «записати» лишаються в теці програми.");
  std::println("Під час налагодження команди лишаються на терміналі, а «прочитати» бере");
  std::println("окремий файл, якщо його задано через --введення.");
  std::println("Ctrl+C зупиняє виконання програми.");
}

[[nodiscard]] std::string_view trimView(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
    text.remove_suffix(1);
  }
  return text;
}

[[nodiscard]] std::optional<int> positiveLine(std::string_view text) {
  if (text.empty()) {
    return std::nullopt;
  }
  int value = 0;
  const char *begin = text.data();
  const char *end = text.data() + text.size();
  const auto parsed = std::from_chars(begin, end, value);
  if (parsed.ec != std::errc{} || parsed.ptr != end || value < 1) {
    return std::nullopt;
  }
  return value;
}

void printDebugLocation(const ngl::core::DebugSnapshot &snapshot) {
  std::println("Пауза: {}рядок {}, стовпець {}", snapshot.path.empty() ? "" : snapshot.path + ", ",
               snapshot.line, snapshot.column);
}

void printDebugValues(const ngl::core::DebugSnapshot &snapshot) {
  std::println("Значення:");
  for (const auto &variable : snapshot.globals) {
    std::println("  {}: {} ({})", variable.name, variable.value, variable.type);
  }
}

void printDebugStack(const ngl::core::DebugSnapshot &snapshot) {
  std::println("Стік викликів:");
  for (const auto &frame : snapshot.stack) {
    std::println("  {}: рядок {}, виклик на рядку {}", frame.name, frame.line, frame.callLine);
    for (const auto &variable : frame.locals) {
      std::println("    {}: {} ({})", variable.name, variable.value, variable.type);
    }
  }
}

void printDebugHelp() {
  std::println("Команди налагоджувача:");
  std::println("  допомога          цей список");
  std::println("  продовжити, c     виконувати далі до точки або кінця");
  std::println("  крок, n           наступне речення на цій глибині");
  std::println("  усередину, i      зайти в дію");
  std::println("  зупинити, s       перервати запуск");
  std::println("  де                рядок і стовпець паузи");
  std::println("  змінні            значення");
  std::println("  стек              виклики");
  std::println("  точки             перелік точок зупину");
  std::println("  точка N           додати точку на рядку N");
  std::println("  прибрати N        прибрати точку");
  std::println("  до N              виконувати, доки виконання не стане на рядку N");
  std::println("Порожній рядок повторює останній рух.");
  std::println("Стрілки гортають історію команд, Tab доповнює команду.");
}

void printBreakpoints(const std::vector<int> &points) {
  if (points.empty()) {
    std::println("Точок зупину немає.");
    return;
  }
  std::print("Точки зупину:");
  for (const int line : points) {
    std::print(" {}", line);
  }
  std::println("");
}

[[nodiscard]] bool addBreakpoint(std::vector<int> &points, int line) {
  if (std::find(points.begin(), points.end(), line) != points.end()) {
    return false;
  }
  points.push_back(line);
  return true;
}

[[nodiscard]] std::optional<ngl::core::DebugCommand>
takeDebugCommand(std::string_view text, ngl::core::DebugOptions &options,
                 const ngl::core::DebugSnapshot &snapshot, std::string &repeat) {
  std::string current(trimView(text));
  if (current.empty()) {
    if (repeat.empty()) {
      std::println("Напишіть «допомога», щоб побачити команди.");
      return std::nullopt;
    }
    current = repeat;
  }
  const std::string_view command = current;
  const auto gap = command.find_first_of(" \t");
  const std::string_view head = gap == std::string_view::npos ? command : command.substr(0, gap);
  const std::string_view tail =
    gap == std::string_view::npos ? std::string_view{} : trimView(command.substr(gap));
  const auto motion = [&](ngl::core::DebugCommand action) {
    repeat = current;
    return std::optional<ngl::core::DebugCommand>{action};
  };

  if (head == "допомога" || head == "?") {
    printDebugHelp();
    return std::nullopt;
  }
  if (head == "продовжити" || head == "c") {
    return motion(ngl::core::DebugCommand::Continue);
  }
  if (head == "крок" || head == "n") {
    return motion(ngl::core::DebugCommand::StepSentence);
  }
  if (head == "усередину" || head == "i") {
    return motion(ngl::core::DebugCommand::StepInto);
  }
  if (head == "зупинити" || head == "s") {
    return motion(ngl::core::DebugCommand::Stop);
  }
  if (head == "де") {
    printDebugLocation(snapshot);
    return std::nullopt;
  }
  if (head == "змінні") {
    printDebugValues(snapshot);
    return std::nullopt;
  }
  if (head == "стек") {
    printDebugStack(snapshot);
    return std::nullopt;
  }
  if (head == "точки") {
    printBreakpoints(options.breakpoints);
    return std::nullopt;
  }
  if (head == "точка" || head == "прибрати" || head == "до") {
    const auto line = positiveLine(tail);
    if (!line) {
      std::println("Після «{}» потрібен номер рядка від 1.", head);
      return std::nullopt;
    }
    if (head == "прибрати") {
      const auto found = std::find(options.breakpoints.begin(), options.breakpoints.end(), *line);
      if (found == options.breakpoints.end()) {
        std::println("Точки {} немає.", *line);
      } else {
        options.breakpoints.erase(found);
        std::println("Точку {} прибрано.", *line);
      }
      return std::nullopt;
    }
    if (addBreakpoint(options.breakpoints, *line)) {
      std::println("Точку {} додано.", *line);
    } else if (head == "точка") {
      std::println("Точка {} уже є.", *line);
    }
    if (head == "до") {
      std::println("Виконувати до рядка {}.", *line);
      return motion(ngl::core::DebugCommand::Continue);
    }
    return std::nullopt;
  }
  std::println("Невідома команда. Напишіть «допомога».");
  return std::nullopt;
}

void printDialogueHelp() {
  std::println("Діалог приймає речення мови по одному рядку.");
  std::println("Незавершений блок чекає наступних рядків; запрошення тоді «…».");
  std::println("  скасувати    відкинути незавершене речення");
  std::println("  допомога     цей текст");
  std::println("Кінець введення завершує діалог.");
  std::println("У терміналі стрілки вгору і вниз гортають історію, Tab доповнює слово.");
  std::println("Історія зберігається між запусками, коли введення з термінала.");
}

[[nodiscard]] std::vector<std::string> dialogueWords(const ngl::core::Engine &engine,
                                                     std::string_view source) {
  std::vector<std::string> words = engine.keywords();
  words.emplace_back("скасувати");
  words.emplace_back("допомога");
  words.emplace_back("кроком");
  const ngl::core::RunResult checked = engine.check(source);
  for (const ngl::core::Symbol &symbol : checked.symbols) {
    if (symbol.name.empty() || symbol.name.front() == '$') {
      continue;
    }
    words.push_back(symbol.name);
  }
  std::sort(words.begin(), words.end());
  words.erase(std::unique(words.begin(), words.end()), words.end());
  return words;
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
  interrupted.store(false, std::memory_order_relaxed);
  const ngl::core::RunResult result =
    ngl::core::isBytecode(raw)
      ? engine.runBytecode(raw, std::cout, &interrupted, input, &drawing)
      : engine.run(withoutBom(raw), std::cout, &interrupted, input, path, &drawing);
  printDiagnostics(result);
  if (result.status == ngl::core::RunStatus::Stopped) {
    std::println(std::cerr, "Зупинено.");
    return 1;
  }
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
  const bool bytecode = ngl::core::isBytecode(raw);
  const std::string source = bytecode ? std::string{} : withoutBom(raw);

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
  Console console(Console::Kind::Command, "debug");
  console.setWords({"допомога", "?", "продовжити", "c", "крок", "n", "усередину", "i", "зупинити",
                    "s", "де", "змінні", "стек", "точки", "точка", "прибрати", "до"});
  std::string repeat;
  const ngl::core::DebugCallback prompt = [&console, &debugOptions,
                                           &repeat](const ngl::core::DebugSnapshot &snapshot) {
    printDebugLocation(snapshot);
    printDebugValues(snapshot);
    printDebugStack(snapshot);
    while (true) {
      const std::optional<std::string> command = console.read("налагоджувач> ");
      if (!command) {
        return ngl::core::DebugCommand::Stop;
      }
      if (const std::optional<ngl::core::DebugCommand> action =
            takeDebugCommand(*command, debugOptions, snapshot, repeat)) {
        return *action;
      }
    }
  };
  interrupted.store(false, std::memory_order_relaxed);
  const auto result =
    bytecode ? engine.runDebugBytecode(raw, std::cout, debugOptions, prompt, &interrupted, input)
             : engine.runDebug(source, std::cout, debugOptions, prompt, &interrupted, input, path);
  printDiagnostics(result);
  if (result.status == ngl::core::RunStatus::Stopped) {
    std::println(std::cerr, "Зупинено.");
    return 1;
  }
  return result.status == ngl::core::RunStatus::Ok ? 0 : 1;
}

int repl() {
  std::println("Соловей. Введіть речення. «скасувати» відкидає незавершене, «допомога» показує "
               "підказку, кінець введення — вихід.");
  ngl::core::Engine engine;
  ngl::core::Session session;
  Console console(Console::Kind::Source, "dialog");
  std::string accepted;
  std::string pending;
  const auto refresh = [&] { console.setWords(dialogueWords(engine, accepted + pending)); };
  refresh();
  bool waiting = false;
  while (true) {
    const std::optional<std::string> line = console.read(waiting ? "… " : "> ");
    if (!line) {
      std::println("");
      break;
    }
    const std::string_view trimmed = trimView(*line);
    if (trimmed == "скасувати") {
      session.clearPending();
      pending.clear();
      waiting = false;
      refresh();
      continue;
    }
    if (trimmed == "допомога" || trimmed == "?") {
      printDialogueHelp();
      continue;
    }
    interrupted.store(false, std::memory_order_relaxed);
    const auto result = engine.evaluate(*line, session, std::cout, &interrupted);
    if (result.status == ngl::core::RunStatus::Incomplete) {
      pending.append(*line);
      pending.push_back('\n');
      waiting = true;
      refresh();
      continue;
    }
    if (result.status == ngl::core::RunStatus::Error ||
        result.status == ngl::core::RunStatus::Stopped) {
      pending.clear();
    } else {
      accepted.append(pending);
      accepted.append(*line);
      accepted.push_back('\n');
      pending.clear();
    }
    waiting = false;
    printDiagnostics(result);
    if (result.status == ngl::core::RunStatus::Stopped) {
      std::println(std::cerr, "Зупинено.");
    }
    refresh();
  }
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  installInterrupt();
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
