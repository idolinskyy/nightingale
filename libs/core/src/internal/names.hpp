#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ngl::core {

[[nodiscard]] std::string nounKey(std::string_view word);
[[nodiscard]] std::string lengthKey();
[[nodiscard]] std::string readKey();

class NameResolver {
public:
  NameResolver();
  ~NameResolver();
  NameResolver(const NameResolver &) = delete;
  NameResolver &operator=(const NameResolver &) = delete;

  [[nodiscard]] bool hasDictionary() const;
  [[nodiscard]] std::vector<std::string> stems(std::string_view word);

private:
  struct State;
  std::unique_ptr<State> state_;
};

} // namespace ngl::core
