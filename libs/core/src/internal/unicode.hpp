#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ngl::core {

inline void appendUtf8(std::string &out, char32_t codePoint) {
  const auto cp = static_cast<std::uint32_t>(codePoint);
  if (cp <= 0x7FU) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FFU) {
    out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
    out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
  } else if (cp <= 0xFFFFU) {
    out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
    out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
  } else {
    out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
    out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
  }
}

inline std::string toUtf8(std::u32string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char32_t codePoint : text) {
    appendUtf8(out, codePoint);
  }
  return out;
}

inline std::u32string decodeUtf8(std::string_view input, bool &ok) {
  ok = true;
  std::u32string out;
  out.reserve(input.size());
  std::size_t index = 0;
  while (index < input.size()) {
    const auto lead = static_cast<unsigned char>(input[index]);
    std::uint32_t codePoint = 0;
    std::size_t width = 1;
    if (lead <= 0x7FU) {
      codePoint = lead;
    } else if ((lead & 0xE0U) == 0xC0U) {
      width = 2;
      codePoint = lead & 0x1FU;
    } else if ((lead & 0xF0U) == 0xE0U) {
      width = 3;
      codePoint = lead & 0x0FU;
    } else if ((lead & 0xF8U) == 0xF0U) {
      width = 4;
      codePoint = lead & 0x07U;
    } else {
      ok = false;
      out.push_back(U'\uFFFD');
      ++index;
      continue;
    }
    if (index + width > input.size()) {
      ok = false;
      out.push_back(U'\uFFFD');
      break;
    }
    bool valid = width == 1 || lead >= (width == 2 ? 0xC2U : width == 3 ? 0xE0U : 0xF0U);
    for (std::size_t extra = 1; extra < width; ++extra) {
      const auto cont = static_cast<unsigned char>(input[index + extra]);
      if ((cont & 0xC0U) != 0x80U) {
        valid = false;
        break;
      }
      codePoint = (codePoint << 6U) | (cont & 0x3FU);
    }
    if (!valid || codePoint > 0x10FFFFU || (codePoint >= 0xD800U && codePoint <= 0xDFFFU)) {
      ok = false;
      out.push_back(U'\uFFFD');
      ++index;
      continue;
    }
    out.push_back(static_cast<char32_t>(codePoint));
    index += width;
  }
  return out;
}

inline char32_t upperUa(char32_t codePoint) {
  if (codePoint >= U'a' && codePoint <= U'z') {
    return static_cast<char32_t>(codePoint - U'a' + U'A');
  }
  switch (codePoint) {
  case U'\u0454':
    return U'\u0404';
  case U'\u0456':
    return U'\u0406';
  case U'\u0457':
    return U'\u0407';
  case U'\u0491':
    return U'\u0490';
  default:
    break;
  }
  if (codePoint >= 0x0430 && codePoint <= 0x044F) {
    return static_cast<char32_t>(codePoint - 0x20);
  }
  return codePoint;
}

inline char32_t lowerUa(char32_t codePoint) {
  if (codePoint >= U'A' && codePoint <= U'Z') {
    return static_cast<char32_t>(codePoint - U'A' + U'a');
  }
  switch (codePoint) {
  case U'\u0404':
    return U'\u0454';
  case U'\u0406':
    return U'\u0456';
  case U'\u0407':
    return U'\u0457';
  case U'\u0490':
    return U'\u0491';
  case U'\u2019':
  case U'\u02BC':
    return U'\'';
  default:
    break;
  }
  if (codePoint >= 0x0410 && codePoint <= 0x042F) {
    return static_cast<char32_t>(codePoint + 0x20);
  }
  return codePoint;
}

inline std::u32string lowerCopy(std::u32string_view text) {
  std::u32string out;
  out.reserve(text.size());
  for (const char32_t codePoint : text) {
    out.push_back(lowerUa(codePoint));
  }
  return out;
}

inline std::string lowerUtf8(std::string_view text) {
  bool ok = true;
  return toUtf8(lowerCopy(decodeUtf8(text, ok)));
}

inline bool isLetter(char32_t codePoint) {
  if ((codePoint >= U'A' && codePoint <= U'Z') || (codePoint >= U'a' && codePoint <= U'z')) {
    return true;
  }
  return (codePoint >= 0x0400 && codePoint <= 0x04FF) || codePoint == 0x0490 || codePoint == 0x0491;
}

inline bool isDigit(char32_t codePoint) { return codePoint >= U'0' && codePoint <= U'9'; }

inline bool isApostrophe(char32_t codePoint) {
  return codePoint == U'\'' || codePoint == U'\u2019' || codePoint == U'\u02BC';
}

} // namespace ngl::core
