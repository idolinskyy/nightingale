#pragma once

#include "core/diagnostic.hpp"
#include "internal/program.hpp"

#include <atomic>
#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

namespace ngl::core {

struct CompileResult {
  bool ok = false;
  bool incomplete = false;
  std::vector<Diagnostic> diagnostics;
  std::vector<Symbol> symbols;
  CompiledProgram program;
};

[[nodiscard]] CompileResult compileSource(std::string_view source,
                                          const std::vector<CompiledFunction> *previousFunctions,
                                          const std::vector<std::string> *previousGlobals,
                                          const std::vector<std::string> *previousFieldSymbols,
                                          bool echo, bool allowIncomplete);

[[nodiscard]] std::string disassemble(const CompiledProgram &program);

struct ExecResult {
  RunStatus status = RunStatus::Ok;
  std::vector<Diagnostic> diagnostics;
};

[[nodiscard]] ExecResult execute(const CompiledProgram &program, std::vector<Value> &globals,
                                 std::ostream &output, std::istream *input,
                                 const std::atomic<bool> *stop);

[[nodiscard]] ExecResult executeDebug(const CompiledProgram &program, std::vector<Value> &globals,
                                      std::ostream &output, std::istream *input,
                                      const std::atomic<bool> *stop, const DebugOptions &options,
                                      DebugCallback callback);

} // namespace ngl::core
