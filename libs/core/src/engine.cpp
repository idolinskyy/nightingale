#include "core/engine.hpp"

#include "internal/pipeline.hpp"

#include <ostream>
#include <utility>
#include <vector>

namespace ngl::core {

struct Session::State {
  std::vector<CompiledFunction> functions;
  std::vector<std::string> globalNames;
  std::vector<std::string> fieldSymbols;
  std::vector<Value> globals;
  std::string buffer;
};

Session::Session() : state_(std::make_unique<State>()) {}

Session::~Session() = default;

Session::Session(Session &&) noexcept = default;

Session &Session::operator=(Session &&) noexcept = default;

void Session::clearPending() { state_->buffer.clear(); }

namespace {

RunResult fromCompile(const CompileResult &compiled) {
  RunResult result;
  result.diagnostics = compiled.diagnostics;
  if (compiled.incomplete) {
    result.status = RunStatus::Incomplete;
  } else if (!compiled.ok) {
    result.status = RunStatus::Error;
  }
  return result;
}

RunResult fromExec(const ExecResult &executed) {
  RunResult result;
  result.status = executed.status;
  result.diagnostics = executed.diagnostics;
  return result;
}

} // namespace

RunResult Engine::check(std::string_view source) const {
  return fromCompile(compileSource(source, nullptr, nullptr, nullptr, false, false));
}

RunResult Engine::run(std::string_view source, std::ostream &output, const std::atomic<bool> *stop,
                      std::istream *input) const {
  const CompileResult compiled = compileSource(source, nullptr, nullptr, nullptr, false, false);
  if (!compiled.ok) {
    return fromCompile(compiled);
  }
  std::vector<Value> globals(compiled.program.globalNames.size());
  return fromExec(execute(compiled.program, globals, output, input, stop));
}

RunResult Engine::evaluate(std::string_view line, Session &session, std::ostream &output,
                           const std::atomic<bool> *stop, std::istream *input) const {
  Session::State &state = *session.state_;
  state.buffer.append(line);
  if (state.buffer.empty() || state.buffer.back() != '\n') {
    state.buffer.push_back('\n');
  }
  const CompileResult compiled = compileSource(state.buffer, &state.functions, &state.globalNames,
                                               &state.fieldSymbols, true, true);
  if (compiled.incomplete) {
    return fromCompile(compiled);
  }
  if (!compiled.ok) {
    state.buffer.clear();
    return fromCompile(compiled);
  }
  if (state.globals.size() < compiled.program.globalNames.size()) {
    state.globals.resize(compiled.program.globalNames.size());
  }
  RunResult result = fromExec(execute(compiled.program, state.globals, output, input, stop));
  state.functions = compiled.program.functions;
  state.globalNames = compiled.program.globalNames;
  state.fieldSymbols = compiled.program.fieldSymbols;
  state.buffer.clear();
  return result;
}

RunResult Engine::disassemble(std::string_view source, std::ostream &output) const {
  const CompileResult compiled = compileSource(source, nullptr, nullptr, nullptr, false, false);
  if (!compiled.ok) {
    return fromCompile(compiled);
  }
  output << ::ngl::core::disassemble(compiled.program);
  RunResult result;
  result.status = RunStatus::Ok;
  return result;
}

} // namespace ngl::core
