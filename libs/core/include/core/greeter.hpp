#pragma once

#include <string>

namespace ngl::core {

class Greeter {
public:
  explicit Greeter(std::string name);
  [[nodiscard]] std::string greet() const;

private:
  std::string name_;
};

} // namespace ngl::core