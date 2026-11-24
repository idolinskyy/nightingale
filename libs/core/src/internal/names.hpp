#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>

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
  [[nodiscard]] std::optional<std::string> stem(std::string_view word);

private:
  struct State;
  std::unique_ptr<State> state_;
};

} // namespace ngl::core
