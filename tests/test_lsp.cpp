#include <catch2/catch_test_macros.hpp>

#ifndef NIGHTINGALE_LSP_PATH
#define NIGHTINGALE_LSP_PATH ""
#endif

#include <core/engine.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

class Session {
public:
  explicit Session(int delayMs = 20) {
    int toChild[2] = {-1, -1};
    int fromChild[2] = {-1, -1};
    REQUIRE(pipe(toChild) == 0);
    REQUIRE(pipe(fromChild) == 0);
    pid_ = fork();
    REQUIRE(pid_ >= 0);
    if (pid_ == 0) {
      dup2(toChild[0], STDIN_FILENO);
      dup2(fromChild[1], STDOUT_FILENO);
      close(toChild[0]);
      close(toChild[1]);
      close(fromChild[0]);
      close(fromChild[1]);
      const std::string delay = std::to_string(delayMs);
      setenv("NIGHTINGALE_LSP_DELAY_MS", delay.c_str(), 1);
      execl(NIGHTINGALE_LSP_PATH, "nightingale-lsp", nullptr);
      _exit(127);
    }
    close(toChild[0]);
    close(fromChild[1]);
    input_ = toChild[1];
    output_ = fromChild[0];
  }

  Session(const Session &) = delete;
  Session &operator=(const Session &) = delete;

  ~Session() {
    if (input_ >= 0) {
      close(input_);
    }
    if (output_ >= 0) {
      close(output_);
    }
    if (pid_ > 0) {
      int status = 0;
      if (waitpid(pid_, &status, WNOHANG) == 0) {
        kill(pid_, SIGTERM);
        waitpid(pid_, &status, 0);
      }
    }
  }

  void send(std::string_view body) {
    const std::string header = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    REQUIRE(write(input_, header.data(), header.size()) == static_cast<ssize_t>(header.size()));
    REQUIRE(write(input_, body.data(), body.size()) == static_cast<ssize_t>(body.size()));
  }

  [[nodiscard]] std::string readMatching(std::string_view token, int attempts = 6) {
    for (int attempt = 0; attempt < attempts; ++attempt) {
      const auto message = read();
      REQUIRE(message);
      if (message->find(token) != std::string::npos) {
        return *message;
      }
    }
    FAIL("Немає відповіді із «" + std::string(token) + "».");
    return {};
  }

  [[nodiscard]] std::optional<std::string> read(int timeoutMs = 2000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
      if (auto message = take()) {
        return message;
      }
      const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                          deadline - std::chrono::steady_clock::now())
                          .count();
      pollfd poller{output_, POLLIN, 0};
      if (::poll(&poller, 1, static_cast<int>(std::max<std::int64_t>(left, 0))) <= 0) {
        break;
      }
      char chunk[4096];
      const ssize_t count = ::read(output_, chunk, sizeof(chunk));
      if (count <= 0) {
        break;
      }
      buffer_.append(chunk, static_cast<std::size_t>(count));
    }
    return take();
  }

  [[nodiscard]] int finish() {
    send(R"({"jsonrpc":"2.0","method":"exit"})");
    close(input_);
    input_ = -1;
    int status = 0;
    REQUIRE(waitpid(pid_, &status, 0) == pid_);
    pid_ = -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  }

private:
  [[nodiscard]] std::optional<std::string> take() {
    std::size_t headerEnd = buffer_.find("\r\n\r\n");
    std::size_t separator = 4;
    if (headerEnd == std::string::npos) {
      headerEnd = buffer_.find("\n\n");
      separator = 2;
    }
    if (headerEnd == std::string::npos) {
      return std::nullopt;
    }
    const std::string header = buffer_.substr(0, headerEnd);
    const auto mark = header.find("Content-Length:");
    if (mark == std::string::npos) {
      return std::nullopt;
    }
    const std::size_t length = static_cast<std::size_t>(std::stoul(header.substr(mark + 15)));
    if (buffer_.size() < headerEnd + separator + length) {
      return std::nullopt;
    }
    std::string body = buffer_.substr(headerEnd + separator, length);
    buffer_.erase(0, headerEnd + separator + length);
    return body;
  }

  pid_t pid_ = -1;
  int input_ = -1;
  int output_ = -1;
  std::string buffer_;
};

void initialize(Session &session) {
  session.send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"processId":null}})");
}

[[nodiscard]] std::string jsonString(std::string_view text) {
  std::string out = "\"";
  for (const char current : text) {
    if (current == '\\' || current == '"') {
      out.push_back('\\');
    }
    if (current == '\n') {
      out += "\\n";
      continue;
    }
    if (current == '\t') {
      out += "\\t";
      continue;
    }
    out.push_back(current);
  }
  out.push_back('"');
  return out;
}

} // namespace

TEST_CASE("Language server answers initialization and rejects an unknown request", "[lsp]") {
  REQUIRE(std::string(NIGHTINGALE_LSP_PATH).size() > 0);
  Session session;
  initialize(session);
  const auto reply = session.read();
  REQUIRE(reply);
  REQUIRE(reply->find("\"id\":1") != std::string::npos);
  REQUIRE(reply->find("\"name\":\"nightingale-lsp\"") != std::string::npos);
  REQUIRE(reply->find("\"positionEncoding\":\"utf-16\"") != std::string::npos);
  REQUIRE(reply->find("\"textDocumentSync\":1") != std::string::npos);
  REQUIRE(reply->find("\"definitionProvider\":true") != std::string::npos);
  REQUIRE(reply->find("\"hoverProvider\":true") != std::string::npos);
  REQUIRE(reply->find("\"documentFormattingProvider\":true") != std::string::npos);
  session.send(R"({"jsonrpc":"2.0","id":9,"method":"textDocument/rename"})");
  const auto unknown = session.read();
  REQUIRE(unknown);
  REQUIRE(unknown->find("\"code\":-32601") != std::string::npos);
  session.send(R"({"jsonrpc":"2.0","id":3,"method":"shutdown"})");
  REQUIRE(session.read());
  REQUIRE(session.finish() == 0);
}

TEST_CASE("Language server publishes diagnostics in UTF-16 columns", "[lsp]") {
  Session session;
  initialize(session);
  REQUIRE(session.read());
  const std::string source = "нехай x це 1 👍\n";
  session.send(
    "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
    "\"uri\":\"file:///tmp/lsp-column.слв\",\"text\":" +
    jsonString(source) + "}}}");
  const auto note = session.read();
  REQUIRE(note);
  REQUIRE(note->find("publishDiagnostics") != std::string::npos);
  REQUIRE(note->find("Неочікуваний символ") != std::string::npos);
  ngl::core::Engine engine;
  std::ostringstream ignored;
  const auto checked = engine.check(source);
  REQUIRE_FALSE(checked.diagnostics.empty());
  const auto &diagnostic = checked.diagnostics.front();
  const std::string prefix = source.substr(0, source.find("👍"));
  int units = 0;
  for (const char raw : prefix) {
    if ((static_cast<unsigned char>(raw) & 0xC0U) != 0x80U) {
      ++units;
    }
  }
  REQUIRE(note->find("\"character\":" + std::to_string(units)) != std::string::npos);
  REQUIRE(note->find("\"character\":" + std::to_string(units + 2)) != std::string::npos);
  REQUIRE(diagnostic.column == units + 1);
  session.send(R"({"jsonrpc":"2.0","id":3,"method":"shutdown"})");
  REQUIRE(session.read());
  REQUIRE(session.finish() == 0);
}

TEST_CASE("Language server discards a diagnostic from an older edit", "[lsp]") {
  Session session(80);
  initialize(session);
  REQUIRE(session.read());
  const std::string uri = "file:///tmp/lsp-stale.слв";
  session.send(
    "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
    "\"uri\":\"" +
    uri + "\",\"text\":" + jsonString("нехай x це .\n") + "}}}");
  session.send(
    "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{\"textDocument\":{"
    "\"uri\":\"" +
    uri + "\"},\"contentChanges\":[{\"text\":" + jsonString("нехай x це 1.\n") + "}]}}");
  std::vector<std::string> notes;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
  while (std::chrono::steady_clock::now() < deadline) {
    if (auto note = session.read(50)) {
      if (note->find("publishDiagnostics") != std::string::npos) {
        notes.push_back(*note);
      }
    }
  }
  REQUIRE(notes.size() == 1);
  REQUIRE(notes.front().find("\"diagnostics\":[]") != std::string::npos);
  session.send(R"({"jsonrpc":"2.0","id":3,"method":"shutdown"})");
  REQUIRE(session.read());
  REQUIRE(session.finish() == 0);
}

TEST_CASE("Language server completes, defines, hovers and formats", "[lsp]") {
  Session session;
  initialize(session);
  REQUIRE(session.read());
  const std::string uri = "file:///tmp/lsp-edit.слв";
  const std::string source = "дія площа з шириною та висотою дає\n"
                             "    повернути ширина * висота.\n"
                             "кінець.\n"
                             "нехай поле це площа з 2 та 3.\n";
  session.send(
    "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
    "\"uri\":\"" +
    uri + "\",\"text\":" + jsonString(source) + "}}}");
  REQUIRE(session.read()->find("publishDiagnostics") != std::string::npos);
  const auto call = source.find("площа з 2");
  int character = 0;
  for (std::size_t index = source.rfind('\n', call) + 1; index < call + 1; ++index) {
    if ((static_cast<unsigned char>(source[index]) & 0xC0U) != 0x80U) {
      ++character;
    }
  }
  session.send("{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/definition\",\"params\":{"
               "\"textDocument\":{\"uri\":\"" +
               uri + "\"},\"position\":{\"line\":3,\"character\":" + std::to_string(character) +
               "}}}");
  const auto definition = session.read();
  REQUIRE(definition);
  REQUIRE(definition->find(uri) != std::string::npos);
  REQUIRE(definition->find("\"line\":0") != std::string::npos);
  REQUIRE(definition->find("\"character\":4") != std::string::npos);
  REQUIRE(definition->find("\"character\":9") != std::string::npos);
  session.send("{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"textDocument/hover\",\"params\":{"
               "\"textDocument\":{\"uri\":\"" +
               uri + "\"},\"position\":{\"line\":3,\"character\":" + std::to_string(character) +
               "}}}");
  const auto hover = session.read();
  REQUIRE(hover);
  REQUIRE(hover->find("Дія площа") != std::string::npos);
  REQUIRE(hover->find("шириною") != std::string::npos);
  REQUIRE(hover->find("висотою") != std::string::npos);
  session.send("{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"textDocument/completion\",\"params\":{"
               "\"textDocument\":{\"uri\":\"" +
               uri + "\"},\"position\":{\"line\":3,\"character\":" + std::to_string(character) +
               "}}}");
  const auto completion = session.read();
  REQUIRE(completion);
  REQUIRE(completion->find("площа з шириною та висотою") != std::string::npos);
  REQUIRE(completion->find("\"insertText\":\"площа\"") != std::string::npos);
  const std::string unformatted = "якщо x тоді\nнаписати x.\nкінець.\n";
  session.send("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{"
               "\"textDocument\":{\"uri\":\"" +
               uri + "\"},\"contentChanges\":[{\"text\":" + jsonString(unformatted) + "}]}}");
  session.send("{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"textDocument/formatting\",\"params\":{"
               "\"textDocument\":{\"uri\":\"" +
               uri + "\"},\"options\":{\"tabSize\":4,\"insertSpaces\":false}}}");
  const auto tabs = session.readMatching("\"id\":7");
  REQUIRE(tabs.find("\\tнаписати x.") != std::string::npos);
  session.send("{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"textDocument/formatting\",\"params\":{"
               "\"textDocument\":{\"uri\":\"" +
               uri + "\"},\"options\":{\"tabSize\":2,\"insertSpaces\":true}}}");
  const auto spaces = session.readMatching("\"id\":8");
  REQUIRE(spaces.find("\\n  написати x.") != std::string::npos);
  session.send(R"({"jsonrpc":"2.0","id":3,"method":"shutdown"})");
  REQUIRE(session.read());
  REQUIRE(session.finish() == 0);
}

TEST_CASE("Language server keeps an included file on its own diagnostic", "[lsp]") {
  const auto directory = std::filesystem::temp_directory_path() / "nightingale-lsp-include";
  std::filesystem::remove_all(directory);
  std::filesystem::create_directories(directory);
  const auto included = directory / "бік.слв";
  const auto entry = directory / "вхід.слв";
  {
    std::ofstream child(included);
    child << "нехай x це .\n";
    std::ofstream parent(entry);
    parent << "включити «бік.слв».\nнаписати 1.\n";
  }
  Session session;
  initialize(session);
  REQUIRE(session.read());
  const std::string uri = "file://" + entry.string();
  std::ifstream input(entry);
  const std::string source((std::istreambuf_iterator<char>(input)), {});
  session.send(
    "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
    "\"uri\":\"" +
    uri + "\",\"text\":" + jsonString(source) + "}}}");
  bool sawIncluded = false;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
  while (std::chrono::steady_clock::now() < deadline && !sawIncluded) {
    const auto note = session.read(200);
    if (!note || note->find("publishDiagnostics") == std::string::npos) {
      continue;
    }
    if (note->find("%D0%B1%D1%96%D0%BA.%D1%81%D0%BB%D0%B2") != std::string::npos &&
        note->find("Очікувався вираз") != std::string::npos) {
      sawIncluded = true;
    }
  }
  REQUIRE(sawIncluded);
  {
    std::ofstream child(included);
    child << "нехай y це .\n";
  }
  std::filesystem::last_write_time(included, std::filesystem::file_time_type::clock::now() +
                                               std::chrono::seconds(2));
  bool sawRewrite = false;
  const auto later = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
  while (std::chrono::steady_clock::now() < later && !sawRewrite) {
    const auto note = session.read(200);
    if (!note || note->find("publishDiagnostics") == std::string::npos) {
      continue;
    }
    if (note->find("%D0%B1%D1%96%D0%BA.%D1%81%D0%BB%D0%B2") != std::string::npos &&
        note->find("Очікувався вираз") != std::string::npos) {
      sawRewrite = true;
    }
  }
  REQUIRE(sawRewrite);
  session.send(R"({"jsonrpc":"2.0","id":3,"method":"shutdown"})");
  REQUIRE(session.read());
  REQUIRE(session.finish() == 0);
  std::filesystem::remove_all(directory);
}

TEST_CASE("Language server exits with an error when shutdown was skipped", "[lsp]") {
  Session session;
  initialize(session);
  REQUIRE(session.read());
  REQUIRE(session.finish() == 1);
}
