#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ngl::core {

[[nodiscard]] std::string nounKey(std::string_view word);
[[nodiscard]] std::string lengthKey();
[[nodiscard]] std::string readKey();

struct DictionaryCandidate {
  std::string aff;
  std::string dic;
};

// Порядок: змінні NIGHTINGALE_HUNSPELL_AFF і NIGHTINGALE_HUNSPELL_DIC,
// uk_UA поруч із програмою, стандартні каталоги системи, шлях часів збірки.
[[nodiscard]] std::vector<DictionaryCandidate> ukrainianDictionaryCandidates();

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
