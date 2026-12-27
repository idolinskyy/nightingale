#include <catch2/catch_test_macros.hpp>

#ifndef NIGHTINGALE_CLI_PATH
#define NIGHTINGALE_CLI_PATH ""
#endif

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <chrono>
#include <thread>

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

struct CommandResult {
  int code = 127;
  std::string output;
  std::string error;
};

CommandResult runCommand(const std::vector<std::string> &args, const std::string &input) {
  int inPipe[2] = {-1, -1};
  int outPipe[2] = {-1, -1};
  int errPipe[2] = {-1, -1};
  REQUIRE(pipe(inPipe) == 0);
  REQUIRE(pipe(outPipe) == 0);
  REQUIRE(pipe(errPipe) == 0);
  const pid_t pid = fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    dup2(inPipe[0], STDIN_FILENO);
    dup2(outPipe[1], STDOUT_FILENO);
    dup2(errPipe[1], STDERR_FILENO);
    close(inPipe[0]);
    close(inPipe[1]);
    close(outPipe[0]);
    close(outPipe[1]);
    close(errPipe[0]);
    close(errPipe[1]);
    std::vector<char *> argv;
    argv.push_back(const_cast<char *>("nightingale"));
    for (const std::string &arg : args) {
      argv.push_back(const_cast<char *>(arg.c_str()));
    }
    argv.push_back(nullptr);
    execv(NIGHTINGALE_CLI_PATH, argv.data());
    _exit(127);
  }
  close(inPipe[0]);
  close(outPipe[1]);
  close(errPipe[1]);
  if (!input.empty()) {
    const ssize_t wrote = write(inPipe[1], input.data(), input.size());
    REQUIRE(wrote == static_cast<ssize_t>(input.size()));
  }
  close(inPipe[1]);

  CommandResult result;
  bool outOpen = true;
  bool errOpen = true;
  while (outOpen || errOpen) {
    pollfd fds[2]{};
    nfds_t count = 0;
    int outIndex = -1;
    int errIndex = -1;
    if (outOpen) {
      fds[count].fd = outPipe[0];
      fds[count].events = POLLIN;
      outIndex = static_cast<int>(count);
      ++count;
    }
    if (errOpen) {
      fds[count].fd = errPipe[0];
      fds[count].events = POLLIN;
      errIndex = static_cast<int>(count);
      ++count;
    }
    REQUIRE(poll(fds, count, -1) > 0);
    const auto take = [&](int index, int fd, std::string &dest, bool &open) {
      if (index < 0) {
        return;
      }
      if ((fds[static_cast<nfds_t>(index)].revents & (POLLIN | POLLHUP | POLLERR)) == 0) {
        return;
      }
      char buffer[512];
      const ssize_t got = read(fd, buffer, sizeof(buffer));
      if (got > 0) {
        dest.append(buffer, static_cast<std::size_t>(got));
      } else {
        close(fd);
        open = false;
      }
    };
    take(outIndex, outPipe[0], result.output, outOpen);
    take(errIndex, errPipe[0], result.error, errOpen);
  }
  int status = 0;
  REQUIRE(waitpid(pid, &status, 0) == pid);
  result.code = WIFEXITED(status) ? WEXITSTATUS(status) : 127;
  return result;
}

void writeFile(const std::filesystem::path &path, const std::string &text) {
  std::ofstream output(path);
  REQUIRE(output);
  output << text;
}

} // namespace

TEST_CASE("Command checks, formats, and keeps debugger input apart", "[cli]") {
  REQUIRE(std::string(NIGHTINGALE_CLI_PATH).size() > 0);
  const auto root = std::filesystem::temp_directory_path() /
                    ("nightingale-cli-" + std::to_string(static_cast<long long>(::getpid())));
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  const auto program = root / "програма.слв";
  const auto broken = root / "зламано.слв";
  const auto answers = root / "відповіді.txt";

  writeFile(program, "якщо так тоді\nнаписати 1.\nкінець.\n");
  writeFile(broken, "написати\n");
  writeFile(answers, "Олена\n");

  const auto checked = runCommand({"--перевірити", program.string()}, "");
  REQUIRE(checked.code == 0);
  REQUIRE(checked.error.empty());

  const auto rejected = runCommand({"--перевірити", broken.string()}, "");
  REQUIRE(rejected.code == 1);
  REQUIRE(rejected.output.empty());
  REQUIRE(rejected.error.find("Очікувалося") != std::string::npos);

  const auto formatted = runCommand({"--форматувати", program.string()}, "");
  REQUIRE(formatted.code == 0);
  REQUIRE(formatted.output == "якщо так тоді\n    написати 1.\nкінець.\n");
  const auto unformatted = runCommand({"--форматувати", broken.string()}, "");
  REQUIRE(unformatted.code == 1);
  REQUIRE(unformatted.output.empty());

  const auto fed = runCommand({"--введення", answers.string(), program.string()}, "");
  REQUIRE(fed.code == 0);
  REQUIRE(fed.output == "1\n");

  writeFile(program, "написати прочитати.\n");
  const auto named = runCommand({"--введення", answers.string(), program.string()}, "");
  REQUIRE(named.code == 0);
  REQUIRE(named.output == "Олена\n");

  const auto debugged = runCommand(
    {"--налагоджувати", program.string(), "--введення", answers.string()}, "продовжити\n");
  REQUIRE(debugged.code == 0);
  REQUIRE(debugged.output.find("Олена") != std::string::npos);
  REQUIRE(debugged.output.find("продовжити") == std::string::npos);

  writeFile(program, "нехай x це 7.\nнаписати x.\n");
  const auto assembled = runCommand({"--зібрати", program.string()}, "");
  REQUIRE(assembled.code == 0);
  const auto image = std::filesystem::path(program.string() + "б");
  const auto ranImage = runCommand({image.string()}, "");
  REQUIRE(ranImage.code == 0);
  REQUIRE(ranImage.output == "7\n");
  const auto imageDebug = runCommand({"--налагоджувати", image.string()}, "крок\nзупинити\n");
  REQUIRE(imageDebug.code == 1);
  REQUIRE(imageDebug.output.find("Пауза:") != std::string::npos);
  REQUIRE(imageDebug.output.find("рядок 2") != std::string::npos);
  REQUIRE(imageDebug.error.find("не підтримується") == std::string::npos);

  const auto help = runCommand({"--допомога"}, "");
  REQUIRE(help.code == 0);
  REQUIRE(help.output.find("гортають історію") != std::string::npos);
  REQUIRE(help.output.find("точка N") != std::string::npos);
  REQUIRE(help.output.find("Tab") != std::string::npos);
  REQUIRE(help.output.find("теці програми") != std::string::npos);

  const std::string state = root.string();
  struct StateGuard {
    explicit StateGuard(const std::string &path) { setenv("XDG_STATE_HOME", path.c_str(), 1); }
    ~StateGuard() { unsetenv("XDG_STATE_HOME"); }
    StateGuard(const StateGuard &) = delete;
    StateGuard &operator=(const StateGuard &) = delete;
  };
  const StateGuard stateGuard(state);
  const auto dialogue = runCommand({}, "допомога\n"
                                       "якщо так тоді\n"
                                       "скасувати\n"
                                       "нехай x це 2.\n"
                                       "написати x.\n");
  REQUIRE(dialogue.code == 0);
  REQUIRE(dialogue.output.find("Незавершений блок") != std::string::npos);
  REQUIRE(dialogue.output.find("2\n") != std::string::npos);
  REQUIRE_FALSE(std::filesystem::exists(root / "nightingale" / "dialog"));

  writeFile(program, "нехай x це 7.\nнаписати x.\n");
  const auto commands = runCommand({"--налагоджувати", program.string()}, "немаєтакої\n"
                                                                          "допомога\n"
                                                                          "точка 4\n"
                                                                          "точки\n"
                                                                          "прибрати 4\n"
                                                                          "до 2\n"
                                                                          "змінні\n"
                                                                          "продовжити\n");
  REQUIRE(commands.code == 0);
  REQUIRE(commands.output.find("Невідома команда") != std::string::npos);
  REQUIRE(commands.output.find("Порожній рядок повторює") != std::string::npos);
  REQUIRE(commands.output.find("Точку 4 додано.") != std::string::npos);
  REQUIRE(commands.output.find("Точки зупину: 4") != std::string::npos);
  REQUIRE(commands.output.find("Точку 4 прибрано.") != std::string::npos);
  REQUIRE(commands.output.find("Виконувати до рядка 2.") != std::string::npos);
  REQUIRE(commands.output.find("рядок 2") != std::string::npos);
  REQUIRE(commands.output.find("7\n") != std::string::npos);

  const auto outsider = std::filesystem::temp_directory_path() /
                        ("nightingale-cli-out-" + std::to_string(static_cast<long long>(::getpid())));
  std::filesystem::remove_all(outsider);
  std::filesystem::create_directories(outsider);
  writeFile(outsider / "секрет.txt", "LEAK\n");
  writeFile(program, "написати прочитати файл з «" + (outsider / "секрет.txt").string() + "».\n");
  const auto escaped = runCommand({program.string()}, "");
  REQUIRE(escaped.code == 1);
  REQUIRE(escaped.output.empty());
  REQUIRE(escaped.error.find("межі теки програми") != std::string::npos);

  std::filesystem::remove_all(outsider);
  std::filesystem::remove_all(root);
}

TEST_CASE("Command reports version, listing, and missing files", "[cli]") {
  REQUIRE(std::string(NIGHTINGALE_CLI_PATH).size() > 0);
  const auto root = std::filesystem::temp_directory_path() /
                    ("nightingale-cli-flags-" + std::to_string(static_cast<long long>(::getpid())));
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  const auto program = root / "програма.слв";
  writeFile(program, "написати 1.\n");

  const auto version = runCommand({"--версія"}, "");
  REQUIRE(version.code == 0);
  REQUIRE(version.output.find("Соловей 0.3.0") != std::string::npos);
  REQUIRE(version.error.empty());

  const auto english = runCommand({"--version"}, "");
  REQUIRE(english.code == 0);
  REQUIRE(english.output == version.output);

  const auto listing = runCommand({"--розібрати", program.string()}, "");
  REQUIRE(listing.code == 0);
  REQUIRE(listing.output.find("CONST") != std::string::npos);
  REQUIRE(listing.error.empty());

  const auto assembled = runCommand({"--зібрати", program.string()}, "");
  REQUIRE(assembled.code == 0);
  const auto image = std::filesystem::path(program.string() + "б");
  const auto imageListing = runCommand({"--розібрати", image.string()}, "");
  REQUIRE(imageListing.code == 0);
  REQUIRE(imageListing.output == listing.output);

  const auto missing = runCommand({(root / "немає.слв").string()}, "");
  REQUIRE(missing.code == 1);
  REQUIRE(missing.output.empty());
  REQUIRE(missing.error.find("Не вдалося відкрити файл") != std::string::npos);

  const auto noAssemble = runCommand({"--зібрати"}, "");
  REQUIRE(noAssemble.code == 1);
  REQUIRE(noAssemble.error.find("Після --зібрати потрібен файл") != std::string::npos);

  const auto noListing = runCommand({"--розібрати"}, "");
  REQUIRE(noListing.code == 1);
  REQUIRE(noListing.error.find("Після --розібрати потрібен файл") != std::string::npos);

  const auto unknown = runCommand({"--немає", program.string()}, "");
  REQUIRE(unknown.code == 1);

  std::filesystem::remove_all(root);
}

TEST_CASE("Command stops an infinite loop on interrupt", "[cli]") {
  REQUIRE(std::string(NIGHTINGALE_CLI_PATH).size() > 0);
  const auto root = std::filesystem::temp_directory_path() /
                    ("nightingale-cli-stop-" + std::to_string(static_cast<long long>(::getpid())));
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  const auto program = root / "цикл.слв";
  writeFile(program, "поки так\n  нехай x це 1.\nкінець.\n");

  int errPipe[2] = {-1, -1};
  REQUIRE(pipe(errPipe) == 0);
  const pid_t pid = fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    dup2(errPipe[1], STDERR_FILENO);
    close(errPipe[0]);
    close(errPipe[1]);
    execl(NIGHTINGALE_CLI_PATH, "nightingale", program.string().c_str(), nullptr);
    _exit(127);
  }
  close(errPipe[1]);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  REQUIRE(kill(pid, SIGINT) == 0);

  int status = 0;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  pid_t waited = 0;
  while (std::chrono::steady_clock::now() < deadline) {
    waited = waitpid(pid, &status, WNOHANG);
    if (waited == pid) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  if (waited != pid) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    close(errPipe[0]);
    FAIL("Нескінченний цикл не зупинився після SIGINT.");
  }
  std::string error;
  char buffer[256];
  while (true) {
    const ssize_t got = read(errPipe[0], buffer, sizeof(buffer));
    if (got <= 0) {
      break;
    }
    error.append(buffer, static_cast<std::size_t>(got));
  }
  close(errPipe[0]);
  REQUIRE(WIFEXITED(status));
  REQUIRE(WEXITSTATUS(status) == 1);
  REQUIRE(error.find("Зупинено.") != std::string::npos);

  const auto help = runCommand({"--допомога"}, "");
  REQUIRE(help.output.find("Ctrl+C") != std::string::npos);

  std::filesystem::remove_all(root);
}
