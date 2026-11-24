#pragma once

#include "internal/unicode.hpp"

#include <string>
#include <string_view>

namespace ngl::core {

[[nodiscard]] inline bool endsWith(std::u32string_view word, std::u32string_view suffix) {
  return word.size() >= suffix.size() &&
         word.compare(word.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// Спільний ключ відмінкових форм одного слова: ім'я/імені, шириною/ширину, числа/число.
[[nodiscard]] inline std::string nounKey(std::string_view word) {
  bool ok = true;
  std::u32string folded = lowerCopy(decodeUtf8(word, ok));
  for (char32_t &codePoint : folded) {
    if (codePoint == U'\u2019' || codePoint == U'\u02BC') {
      codePoint = U'\'';
    }
  }
  if (!folded.empty() && folded.front() == U'$') {
    return toUtf8(folded);
  }

  auto cut = [&](std::size_t size) {
    folded.resize(folded.size() - size);
    return toUtf8(folded);
  };

  if (endsWith(folded, U"'я") && folded.size() > 2) {
    return cut(2);
  }
  if (endsWith(folded, U"'ям") && folded.size() > 3) {
    return cut(3);
  }
  if (endsWith(folded, U"енем") && folded.size() >= 6) {
    return cut(4);
  }
  if (endsWith(folded, U"ені") && folded.size() >= 5) {
    return cut(3);
  }

  static constexpr std::u32string_view suffixes[] = {
    U"ою", U"ею", U"ами", U"ями", U"ах", U"ях", U"ів", U"ові", U"еві", U"ом",
    U"ем", U"у",  U"ю",   U"и",   U"і",  U"а",  U"я",  U"е",   U"є",   U"о"};
  for (const std::u32string_view suffix : suffixes) {
    if (endsWith(folded, suffix) && folded.size() - suffix.size() >= 3) {
      return cut(suffix.size());
    }
  }
  return toUtf8(folded);
}

[[nodiscard]] inline std::string lengthKey() {
  static const std::string key = nounKey("довжина");
  return key;
}

[[nodiscard]] inline std::string readKey() {
  static const std::string key = nounKey("прочитати");
  return key;
}

} // namespace ngl::core
