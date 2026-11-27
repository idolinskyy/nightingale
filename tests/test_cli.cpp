#include <catch2/catch_test_macros.hpp>

#ifndef NIGHTINGALE_CLI_PATH
#define NIGHTINGALE_CLI_PATH ""
#endif

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <poll.h>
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

  std::filesystem::remove_all(root);
}
