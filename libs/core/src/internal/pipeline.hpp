#pragma once

#include "core/diagnostic.hpp"
#include "core/drawing.hpp"
#include "internal/program.hpp"

#include <atomic>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ngl::core {

struct IncludeSite {
  std::string from;
  int line = 1;
  std::string path;
};

struct CompileResult {
  bool ok = false;
  bool incomplete = false;
  std::vector<Diagnostic> diagnostics;
  std::vector<Symbol> symbols;
  std::vector<IncludeSite> includeSites;
  CompiledProgram program;
};

[[nodiscard]] inline std::string canonicalFilePath(std::string_view path) {
  if (path.empty()) {
    return {};
  }
  std::error_code error;
  const std::filesystem::path raw{std::string(path)};
  const auto canonical = std::filesystem::weakly_canonical(raw, error);
  if (!error) {
    return canonical.string();
  }
  return std::filesystem::absolute(raw).lexically_normal().string();
}

[[nodiscard]] inline std::filesystem::path sandboxRoot(std::string_view entryPath) {
  if (!entryPath.empty()) {
    const std::filesystem::path entry{canonicalFilePath(entryPath)};
    if (entry.has_parent_path() && !entry.parent_path().empty()) {
      return entry.parent_path();
    }
  }
  std::error_code error;
  const std::filesystem::path cwd = std::filesystem::current_path(error);
  if (!error) {
    return cwd;
  }
  return std::filesystem::path{"."};
}

[[nodiscard]] inline bool pathInsideRoot(const std::filesystem::path &root,
                                         const std::filesystem::path &candidate) {
  std::error_code error;
  const std::filesystem::path rootCanon = std::filesystem::weakly_canonical(root, error);
  if (error) {
    return false;
  }
  const std::filesystem::path candidateCanon = std::filesystem::weakly_canonical(candidate, error);
  if (error) {
    return false;
  }
  const std::filesystem::path relative = candidateCanon.lexically_relative(rootCanon);
  if (relative.empty() || relative.is_absolute()) {
    return false;
  }
  const std::string text = relative.generic_string();
  return text != ".." && !text.starts_with("../");
}

[[nodiscard]] inline std::optional<std::string> confinedPath(std::string_view entryPath,
                                                            std::string_view requested) {
  if (requested.empty() || requested.find('\0') != std::string_view::npos) {
    return std::nullopt;
  }
  const std::filesystem::path root = sandboxRoot(entryPath);
  std::filesystem::path path{std::string(requested)};
  if (!path.is_absolute()) {
    path = root / path;
  }
  const std::string resolved = canonicalFilePath(path.string());
  if (resolved.empty() || !pathInsideRoot(root, resolved)) {
    return std::nullopt;
  }
  return resolved;
}

[[nodiscard]] CompileResult
compileSource(std::string_view source, const std::vector<CompiledFunction> *previousFunctions,
              const std::vector<std::string> *previousGlobals,
              const std::vector<std::string> *previousFieldSymbols, bool echo, bool allowIncomplete,
              std::string_view entryPath = {},
              const std::vector<RecordShape> *previousShapes = nullptr,
              const std::vector<FieldName> *previousMethodNames = nullptr);

[[nodiscard]] std::string disassemble(const CompiledProgram &program);

struct BytecodeImage {
  bool ok = false;
  std::string message;
  CompiledProgram program;
};

[[nodiscard]] std::string encodeBytecode(const CompiledProgram &program);
[[nodiscard]] BytecodeImage decodeBytecode(std::string_view bytes);
[[nodiscard]] bool programVerified(const CompiledProgram &program);
[[nodiscard]] std::string encodeInstructionBytes(const Instruction &instruction);
[[nodiscard]] std::string encodeConstantBytes(const Constant &constant);

struct ListingRow {
  std::string text;
  std::string hex;
};

[[nodiscard]] std::vector<ListingRow> bytecodeRows(const CompiledProgram &program);

struct ExecResult {
  RunStatus status = RunStatus::Ok;
  std::vector<Diagnostic> diagnostics;
};

[[nodiscard]] ExecResult execute(const CompiledProgram &program, std::vector<Value> &globals,
                                 std::ostream &output, std::istream *input,
                                 const std::atomic<bool> *stop, Drawing *drawing = nullptr,
                                 std::vector<bool> *initialized = nullptr);

[[nodiscard]] ExecResult executeDebug(const CompiledProgram &program, std::vector<Value> &globals,
                                      std::ostream &output, std::istream *input,
                                      const std::atomic<bool> *stop, const DebugOptions &options,
                                      DebugCallback callback, Drawing *drawing = nullptr,
                                      std::vector<bool> *initialized = nullptr);

} // namespace ngl::core
