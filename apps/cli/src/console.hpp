#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Console {
public:
  enum class Kind { Source, Command };

  Console(Kind kind, std::string historyName);
  ~Console();
  Console(const Console &) = delete;
  Console &operator=(const Console &) = delete;

  [[nodiscard]] std::optional<std::string> read(std::string_view prompt);
  void setWords(std::vector<std::string> words);

private:
  struct Editor;
  void saveHistory();

  Kind kind_;
  bool interactive_ = false;
  std::string historyPath_;
  std::vector<std::string> words_;
  std::unique_ptr<Editor> editor_;
};
