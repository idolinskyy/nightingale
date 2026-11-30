#include "internal/names.hpp"

#include "core/lexer.hpp"
#include "internal/unicode.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <unordered_map>

#if defined(__linux__)
#include <unistd.h>
#endif

#ifdef NGL_USE_HUNSPELL
#include <hunspell/hunspell.hxx>
#endif

namespace ngl::core {
namespace {

[[nodiscard]] bool endsWith(std::u32string_view word, std::u32string_view suffix) {
  return word.size() >= suffix.size() &&
         word.compare(word.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

std::string nounKey(std::string_view word) {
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

std::string lengthKey() {
  static const std::string key = nounKey("довжина");
  return key;
}

std::string readKey() {
  static const std::string key = nounKey("прочитати");
  return key;
}

namespace {

[[nodiscard]] bool bothReadable(const std::string &aff, const std::string &dic) {
  const std::ifstream affFile(aff, std::ios::binary);
  const std::ifstream dicFile(dic, std::ios::binary);
  return affFile.good() && dicFile.good();
}

[[nodiscard]] std::string executableDirectory() {
#if defined(__linux__)
  std::string buffer(256, '\0');
  while (true) {
    const ssize_t length = ::readlink("/proc/self/exe", buffer.data(), buffer.size());
    if (length < 0) {
      return {};
    }
    if (static_cast<std::size_t>(length) < buffer.size()) {
      buffer.resize(static_cast<std::size_t>(length));
      break;
    }
    buffer.resize(buffer.size() * 2);
  }
  const auto slash = buffer.find_last_of('/');
  if (slash == std::string::npos) {
    return {};
  }
  return buffer.substr(0, slash);
#else
  return {};
#endif
}

void addPair(std::vector<DictionaryCandidate> &found, const std::string &aff,
             const std::string &dic) {
  if (aff.empty() || dic.empty() || !bothReadable(aff, dic)) {
    return;
  }
  for (const DictionaryCandidate &candidate : found) {
    if (candidate.aff == aff && candidate.dic == dic) {
      return;
    }
  }
  found.push_back(DictionaryCandidate{aff, dic});
}

} // namespace

std::vector<DictionaryCandidate> ukrainianDictionaryCandidates() {
  std::vector<DictionaryCandidate> found;
  const char *affEnv = std::getenv("NIGHTINGALE_HUNSPELL_AFF");
  const char *dicEnv = std::getenv("NIGHTINGALE_HUNSPELL_DIC");
  if (affEnv != nullptr && dicEnv != nullptr) {
    addPair(found, affEnv, dicEnv);
  }
  const std::string beside = executableDirectory();
  if (!beside.empty()) {
    addPair(found, beside + "/uk_UA.aff", beside + "/uk_UA.dic");
  }
  addPair(found, "/usr/share/hunspell/uk_UA.aff", "/usr/share/hunspell/uk_UA.dic");
  addPair(found, "/usr/local/share/hunspell/uk_UA.aff", "/usr/local/share/hunspell/uk_UA.dic");
  addPair(found, "/usr/share/myspell/dicts/uk_UA.aff", "/usr/share/myspell/dicts/uk_UA.dic");
#ifdef NGL_HUNSPELL_AFF
  addPair(found, NGL_HUNSPELL_AFF, NGL_HUNSPELL_DIC);
#endif
  return found;
}

#ifdef NGL_USE_HUNSPELL
namespace {

struct Dictionary {
  std::unique_ptr<Hunspell> dictionary;
  std::mutex mutex;

  Dictionary() {
    for (const DictionaryCandidate &candidate : ukrainianDictionaryCandidates()) {
      try {
        auto loaded = std::make_unique<Hunspell>(candidate.aff.c_str(), candidate.dic.c_str());
        const std::string encoding = loaded->get_dict_encoding();
        if (encoding == "UTF-8" || encoding == "utf-8") {
          dictionary = std::move(loaded);
          break;
        }
      } catch (const std::exception &) {
      }
    }
  }
};

Dictionary &sharedDictionary() {
  static Dictionary dictionary;
  return dictionary;
}

} // namespace
#endif

struct NameResolver::State {
  std::unordered_map<std::string, std::vector<std::string>> cache;
};

NameResolver::NameResolver() : state_(std::make_unique<State>()) {}

NameResolver::~NameResolver() = default;

bool NameResolver::hasDictionary() const {
#ifdef NGL_USE_HUNSPELL
  return sharedDictionary().dictionary != nullptr;
#else
  return false;
#endif
}

std::vector<std::string> NameResolver::stems(std::string_view word) {
  const std::string folded = lowerUtf8(word);
  if (const auto found = state_->cache.find(folded); found != state_->cache.end()) {
    return found->second;
  }
  std::vector<std::string> result;
#ifdef NGL_USE_HUNSPELL
  if (!folded.empty() && folded.front() != '$') {
    bool valid = true;
    const std::u32string letters = decodeUtf8(folded, valid);
    bool ukrainian = false;
    bool latin = false;
    for (const char32_t letter : letters) {
      ukrainian = ukrainian || (letter >= U'а' && letter <= U'я') || letter == U'і' ||
                  letter == U'ї' || letter == U'є' || letter == U'ґ';
      latin = latin || (letter >= U'a' && letter <= U'z');
    }
    const LexResult lexed = lex(folded);
    if (valid && ukrainian && !latin && lexed.diagnostics.empty() && lexed.tokens.size() == 2 &&
        lexed.tokens.front().kind == TokenKind::Identifier) {
      try {
        Dictionary &shared = sharedDictionary();
        std::lock_guard lock(shared.mutex);
        if (!shared.dictionary) {
          state_->cache.emplace(folded, result);
          return result;
        }
        auto stems = shared.dictionary->stem(folded);
        for (std::string &candidate : stems) {
          candidate = lowerUtf8(candidate);
        }
        std::sort(stems.begin(), stems.end());
        stems.erase(std::unique(stems.begin(), stems.end()), stems.end());
        stems.erase(std::remove(stems.begin(), stems.end(), std::string{}), stems.end());
        result = std::move(stems);
      } catch (const std::exception &) {
      }
    }
  }
#endif
  state_->cache.emplace(folded, result);
  return result;
}

} // namespace ngl::core