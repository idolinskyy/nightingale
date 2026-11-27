#pragma once

#include "core/diagnostic.hpp"
#include "core/drawing.hpp"
#include "internal/program.hpp"

#include <atomic>
#include <filesystem>
#include <iosfwd>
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
                                 const std::atomic<bool> *stop, Drawing *drawing = nullptr);

[[nodiscard]] ExecResult executeDebug(const CompiledProgram &program, std::vector<Value> &globals,
                                      std::ostream &output, std::istream *input,
                                      const std::atomic<bool> *stop, const DebugOptions &options,
                                      DebugCallback callback, Drawing *drawing = nullptr);

} // namespace ngl::core
