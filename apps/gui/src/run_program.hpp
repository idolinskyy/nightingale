#pragma once

#include <core/engine.hpp>

#include <atomic>
#include <ostream>
#include <sstream>
#include <string>

[[nodiscard]] inline ngl::core::RunResult runEditorProgram(const std::string &source,
                                                           const std::string &input,
                                                           std::ostream &output,
                                                           const std::atomic<bool> *stop) {
  std::istringstream inputStream(input);
  ngl::core::Engine engine;
  return engine.run(source, output, stop, &inputStream);
}