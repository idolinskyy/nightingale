#include "console.hpp"

#include <core/lexer.hpp>
#include <core/token.hpp>

#include <replxx.hxx>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <print>
#include <utility>

#include <unistd.h>

struct Console::Editor {
  replxx::Replxx replxx;
};

namespace {

[[nodiscard]] std::vector<std::size_t> codePointStarts(std::string_view text) {
  std::vector<std::size_t> starts;
  for (std::size_t index = 0; index < text.size();) {
    starts.push_back(index);
    const auto byte = static_cast<unsigned char>(text[index]);
    std::size_t width = 1;
    if ((byte & 0xE0U) == 0xC0U) {
      width = 2;
    } else if ((byte & 0xF0U) == 0xE0U) {
      width = 3;
    } else if ((byte & 0xF8U) == 0xF0U) {
      width = 4;
    }
    if (index + width > text.size()) {
      break;
    }
    index += width;
  }
  return starts;
}

[[nodiscard]] std::string slicePoints(std::string_view text, const std::vector<std::size_t> &starts,
                                      int begin, int end) {
  if (begin < 0) {
    begin = 0;
  }
  if (end < begin) {
    end = begin;
  }
  if (begin >= static_cast<int>(starts.size())) {
    return {};
  }
  const std::size_t from = starts[static_cast<std::size_t>(begin)];
  const std::size_t to =
    end >= static_cast<int>(starts.size()) ? text.size() : starts[static_cast<std::size_t>(end)];
  if (from > text.size() || to < from) {
    return {};
  }
  return std::string(text.substr(from, to - from));
}

[[nodiscard]] bool isByte(std::string_view text, const std::vector<std::size_t> &starts, int point,
                          char expected) {
  if (point < 0 || point >= static_cast<int>(starts.size())) {
    return false;
  }
  const std::size_t byte = starts[static_cast<std::size_t>(point)];
  return byte < text.size() && text[byte] == expected;
}

void paint(replxx::Replxx::colors_t &colors, int begin, int end, replxx::Replxx::Color color) {
  if (begin < 0) {
    begin = 0;
  }
  const int limit = static_cast<int>(colors.size());
  if (end > limit) {
    end = limit;
  }
  for (int index = begin; index < end; ++index) {
    colors[static_cast<std::size_t>(index)] = color;
  }
}

[[nodiscard]] bool wordKeyword(const ngl::core::Token &token) {
  switch (token.kind) {
  case ngl::core::TokenKind::Identifier:
  case ngl::core::TokenKind::Number:
  case ngl::core::TokenKind::String:
  case ngl::core::TokenKind::Period:
  case ngl::core::TokenKind::Comma:
  case ngl::core::TokenKind::LeftParen:
  case ngl::core::TokenKind::RightParen:
  case ngl::core::TokenKind::End:
    return false;
  default:
    break;
  }
  if (token.text.empty()) {
    return false;
  }
  const auto first = static_cast<unsigned char>(token.text[0]);
  if ((first & 0x80U) != 0U) {
    return true;
  }
  return (first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z');
}

[[nodiscard]] bool closingQuote(std::string_view text, const std::vector<std::size_t> &starts,
                                const ngl::core::Token &token) {
  if (token.endColumn <= token.column) {
    return false;
  }
  const int last = token.endColumn - 2;
  if (last < 0 || last >= static_cast<int>(starts.size())) {
    return false;
  }
  const std::size_t byte = starts[static_cast<std::size_t>(last)];
  if (byte >= text.size()) {
    return false;
  }
  if (text[byte] == '"') {
    return true;
  }
  return byte + 1 < text.size() && static_cast<unsigned char>(text[byte]) == 0xC2U &&
         static_cast<unsigned char>(text[byte + 1]) == 0xBBU;
}

[[nodiscard]] bool insideLiteral(std::string_view text) {
  const auto starts = codePointStarts(text);
  const int points = static_cast<int>(starts.size());
  const int cursor = points + 1;
  const ngl::core::LexResult lexed = ngl::core::lex(text);
  std::vector<std::pair<int, int>> strings;
  for (const ngl::core::Token &token : lexed.tokens) {
    if (token.kind != ngl::core::TokenKind::String) {
      continue;
    }
    const bool closed = closingQuote(text, starts, token);
    if (!closed && token.column < cursor && token.endColumn <= cursor) {
      return true;
    }
    if (token.column < cursor && cursor < token.endColumn) {
      return true;
    }
    strings.emplace_back(token.column, token.endColumn);
  }
  for (int index = 0; index + 1 < points; ++index) {
    if (!isByte(text, starts, index, '/') || !isByte(text, starts, index + 1, '/')) {
      continue;
    }
    const int column = index + 1;
    bool quoted = false;
    for (const auto &span : strings) {
      if (span.first <= column && column < span.second) {
        quoted = true;
      }
    }
    if (!quoted && cursor > column) {
      return true;
    }
  }
  return false;
}

void paintSource(const std::string &input, replxx::Replxx::colors_t &colors) {
  const ngl::core::LexResult lexed = ngl::core::lex(input);
  std::vector<std::pair<int, int>> strings;
  for (const ngl::core::Token &token : lexed.tokens) {
    if (token.kind == ngl::core::TokenKind::End) {
      continue;
    }
    const int begin = token.column - 1;
    const int end = token.endColumn - 1;
    if (token.kind == ngl::core::TokenKind::String) {
      paint(colors, begin, end, replxx::Replxx::Color::BRIGHTGREEN);
      strings.emplace_back(token.column, token.endColumn);
    } else if (token.kind == ngl::core::TokenKind::Number) {
      paint(colors, begin, end, replxx::Replxx::Color::YELLOW);
    } else if (wordKeyword(token)) {
      paint(colors, begin, end, replxx::Replxx::Color::BRIGHTBLUE);
    }
  }
  const auto starts = codePointStarts(input);
  const int points = static_cast<int>(starts.size());
  for (int index = 0; index + 1 < points; ++index) {
    if (!isByte(input, starts, index, '/') || !isByte(input, starts, index + 1, '/')) {
      continue;
    }
    const int column = index + 1;
    bool quoted = false;
    for (const auto &span : strings) {
      if (span.first <= column && column < span.second) {
        quoted = true;
      }
    }
    if (!quoted) {
      paint(colors, index, points, replxx::Replxx::Color::GRAY);
      break;
    }
  }
}

void paintCommand(const std::vector<std::string> &words, const std::string &input,
                  replxx::Replxx::colors_t &colors) {
  const auto starts = codePointStarts(input);
  const int count = static_cast<int>(starts.size());
  int index = 0;
  while (index < count &&
         (isByte(input, starts, index, ' ') || isByte(input, starts, index, '\t'))) {
    ++index;
  }
  const int wordBegin = index;
  while (index < count && !isByte(input, starts, index, ' ') &&
         !isByte(input, starts, index, '\t')) {
    ++index;
  }
  const std::string word = slicePoints(input, starts, wordBegin, index);
  if (std::find(words.begin(), words.end(), word) != words.end()) {
    paint(colors, wordBegin, index, replxx::Replxx::Color::BRIGHTBLUE);
  }
  while (index < count &&
         (isByte(input, starts, index, ' ') || isByte(input, starts, index, '\t'))) {
    ++index;
  }
  const int numberBegin = index;
  while (index < count) {
    const std::size_t byte = starts[static_cast<std::size_t>(index)];
    if (byte >= input.size() || input[byte] < '0' || input[byte] > '9') {
      break;
    }
    ++index;
  }
  if (index > numberBegin) {
    paint(colors, numberBegin, index, replxx::Replxx::Color::YELLOW);
  }
}

void paintInput(Console::Kind kind, const std::vector<std::string> &words, const std::string &input,
                replxx::Replxx::colors_t &colors) {
  if (kind == Console::Kind::Command) {
    paintCommand(words, input, colors);
    return;
  }
  paintSource(input, colors);
}

replxx::Replxx::completions_t completeInput(Console::Kind kind,
                                            const std::vector<std::string> &words,
                                            const std::string &input, int &contextLength) {
  replxx::Replxx::completions_t found;
  if (contextLength < 0) {
    contextLength = 0;
  }
  const auto starts = codePointStarts(input);
  if (contextLength > static_cast<int>(starts.size())) {
    contextLength = static_cast<int>(starts.size());
  }
  const int begin = static_cast<int>(starts.size()) - contextLength;
  const std::string prefix = slicePoints(input, starts, begin, static_cast<int>(starts.size()));
  if (kind == Console::Kind::Source && insideLiteral(input)) {
    return found;
  }
  for (const std::string &word : words) {
    if (word.starts_with(prefix)) {
      found.emplace_back(word);
    }
  }
  return found;
}

[[nodiscard]] bool terminalInput() { return ::isatty(STDIN_FILENO) == 1; }

[[nodiscard]] std::string stateFile(const std::string &name) {
  const char *state = std::getenv("XDG_STATE_HOME");
  std::filesystem::path base;
  if (state != nullptr && state[0] != '\0') {
    base = state;
  } else if (const char *home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
    base = std::filesystem::path(home) / ".local" / "state";
  } else {
    return {};
  }
  return (base / "nightingale" / name).string();
}

} // namespace

Console::Console(Kind kind, std::string historyName)
    : kind_(kind), interactive_(terminalInput()),
      historyPath_(interactive_ ? stateFile(std::move(historyName)) : std::string{}),
      editor_(std::make_unique<Editor>()) {
  editor_->replxx.set_unique_history(true);
  editor_->replxx.set_max_history_size(500);
  editor_->replxx.set_word_break_characters(" \t");
  editor_->replxx.set_completion_count_cutoff(100);
  editor_->replxx.set_highlighter_callback(
    [this](std::string const &input, replxx::Replxx::colors_t &colors) {
      paintInput(kind_, words_, input, colors);
    });
  editor_->replxx.set_completion_callback([this](std::string const &input, int &contextLength) {
    return completeInput(kind_, words_, input, contextLength);
  });
  if (interactive_ && !historyPath_.empty()) {
    try {
      if (std::filesystem::exists(historyPath_)) {
        editor_->replxx.history_load(historyPath_);
      }
    } catch (const std::exception &) {
    }
  }
}

void Console::saveHistory() {
  if (!interactive_ || historyPath_.empty() || editor_ == nullptr) {
    return;
  }
  try {
    const std::filesystem::path path(historyPath_);
    std::filesystem::create_directories(path.parent_path());
    editor_->replxx.history_save(historyPath_);
  } catch (const std::exception &) {
  }
}

Console::~Console() { saveHistory(); }

std::optional<std::string> Console::read(std::string_view prompt) {
  const std::string shown(prompt);
  if (!interactive_) {
    std::print("{}", shown);
    std::fflush(stdout);
  }
  const char *line = editor_->replxx.input(shown);
  if (line == nullptr) {
    return std::nullopt;
  }
  std::string text(line);
  if (interactive_ && !text.empty()) {
    editor_->replxx.history_add(text);
    saveHistory();
  }
  return text;
}

void Console::setWords(std::vector<std::string> words) { words_ = std::move(words); }
