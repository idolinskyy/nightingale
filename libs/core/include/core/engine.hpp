#pragma once

#include "core/diagnostic.hpp"
#include "core/drawing.hpp"

#include <atomic>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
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

struct IndentStyle {
  bool tabs = false;
  int spaces = 4;
};

struct FormatResult {
  RunStatus status = RunStatus::Ok;
  std::vector<Diagnostic> diagnostics;
  std::string text;
};

struct BytecodeResult {
  RunStatus status = RunStatus::Ok;
  std::string message;
  std::vector<Diagnostic> diagnostics;
  std::string bytes;
};

struct BytecodeRow {
  std::string text;
  std::string hex;
};

struct BytecodeListing {
  RunStatus status = RunStatus::Ok;
  std::string message;
  std::vector<BytecodeRow> rows;
};

class Engine {
public:
  [[nodiscard]] RunResult check(std::string_view source, std::string_view entryPath = {}) const;
  [[nodiscard]] bool dictionaryActive() const;
  [[nodiscard]] std::vector<std::string> keywords() const;
  [[nodiscard]] FormatResult format(std::string_view source, IndentStyle indent = {}) const;

  [[nodiscard]] std::optional<Symbol> declaration(std::string_view source, int line, int column,
                                                  std::string_view entryPath = {}) const;

  [[nodiscard]] RunResult run(std::string_view source, std::ostream &output,
                              const std::atomic<bool> *stop = nullptr,
                              std::istream *input = nullptr, std::string_view entryPath = {},
                              Drawing *drawing = nullptr) const;

  [[nodiscard]] RunResult runDebug(std::string_view source, std::ostream &output,
                                   const DebugOptions &options, DebugCallback callback,
                                   const std::atomic<bool> *stop = nullptr,
                                   std::istream *input = nullptr, std::string_view entryPath = {},
                                   Drawing *drawing = nullptr) const;

  [[nodiscard]] RunResult runDebugBytecode(std::string_view bytes, std::ostream &output,
                                           const DebugOptions &options, DebugCallback callback,
                                           const std::atomic<bool> *stop = nullptr,
                                           std::istream *input = nullptr,
                                           Drawing *drawing = nullptr) const;

  [[nodiscard]] RunResult evaluate(std::string_view line, Session &session, std::ostream &output,
                                   const std::atomic<bool> *stop = nullptr,
                                   std::istream *input = nullptr, Drawing *drawing = nullptr) const;

  [[nodiscard]] RunResult disassemble(std::string_view source, std::ostream &output,
                                      std::string_view entryPath = {}) const;

  [[nodiscard]] BytecodeResult buildBytecode(std::string_view source,
                                             std::string_view entryPath = {}) const;
  [[nodiscard]] RunResult runBytecode(std::string_view bytes, std::ostream &output,
                                      const std::atomic<bool> *stop = nullptr,
                                      std::istream *input = nullptr,
                                      Drawing *drawing = nullptr) const;
  [[nodiscard]] RunResult disassembleBytecode(std::string_view bytes, std::ostream &output) const;
  [[nodiscard]] BytecodeListing listBytecode(std::string_view bytes) const;
};

inline constexpr std::uint32_t kBytecodeVersion = 1;
inline constexpr std::uint32_t kBytecodeCompressedVersion = 2;
inline constexpr std::uint32_t kBytecodeShapeVersion = 3;
inline constexpr std::string_view kBytecodeMagic = "SLVB";

[[nodiscard]] inline bool isBytecode(std::string_view bytes) {
  return bytes.size() >= kBytecodeMagic.size() &&
         bytes.substr(0, kBytecodeMagic.size()) == kBytecodeMagic;
}

// «програма.слв» стає «програма.слвб» у тій самій теці.
[[nodiscard]] inline std::string bytecodePathFor(std::string_view sourcePath) {
  constexpr std::string_view sourceSuffix = ".слв";
  std::string path(sourcePath);
  if (path.size() >= sourceSuffix.size() &&
      path.compare(path.size() - sourceSuffix.size(), sourceSuffix.size(), sourceSuffix) == 0) {
    path += "б";
    return path;
  }
  path += ".слвб";
  return path;
}

} // namespace ngl::core
