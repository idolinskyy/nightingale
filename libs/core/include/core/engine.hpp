#pragma once

#include "core/diagnostic.hpp"

#include <atomic>
#include <iosfwd>
#include <memory>
#include <optional>
#include <ostream>
#include <string_view>

namespace ngl::core {

class Engine;

class Session {
public:
  Session();
  ~Session();
  Session(Session &&) noexcept;
  Session &operator=(Session &&) noexcept;
  Session(const Session &) = delete;
  Session &operator=(const Session &) = delete;

  void clearPending();

private:
  struct State;
  std::unique_ptr<State> state_;
  friend class Engine;
};

struct FormatResult {
  RunStatus status = RunStatus::Ok;
  std::vector<Diagnostic> diagnostics;
  std::string text;
};

class Engine {
public:
  [[nodiscard]] RunResult check(std::string_view source, std::string_view entryPath = {}) const;
  [[nodiscard]] std::vector<std::string> keywords() const;
  [[nodiscard]] FormatResult format(std::string_view source) const;

  [[nodiscard]] std::optional<Symbol> declaration(std::string_view source, int line, int column,
                                                  std::string_view entryPath = {}) const;

  [[nodiscard]] RunResult run(std::string_view source, std::ostream &output,
                              const std::atomic<bool> *stop = nullptr,
                              std::istream *input = nullptr, std::string_view entryPath = {}) const;

  [[nodiscard]] RunResult runDebug(std::string_view source, std::ostream &output,
                                   const DebugOptions &options, DebugCallback callback,
                                   const std::atomic<bool> *stop = nullptr,
                                   std::istream *input = nullptr,
                                   std::string_view entryPath = {}) const;

  [[nodiscard]] RunResult evaluate(std::string_view line, Session &session, std::ostream &output,
                                   const std::atomic<bool> *stop = nullptr,
                                   std::istream *input = nullptr) const;

  [[nodiscard]] RunResult disassemble(std::string_view source, std::ostream &output,
                                      std::string_view entryPath = {}) const;
};

} // namespace ngl::core
