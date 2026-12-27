#include "core/lexer.hpp"

#include "internal/unicode.hpp"

#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace ngl::core {
namespace {

struct Cursor {
  std::u32string text;
  std::size_t index = 0;
  int line = 1;
  int column = 1;
};

[[nodiscard]] bool isWordPart(char32_t codePoint) {
  return isLetter(codePoint) || isDigit(codePoint) || isApostrophe(codePoint) || codePoint == U'-';
}

void advance(Cursor &cursor) {
  if (cursor.index >= cursor.text.size()) {
    return;
  }
  if (cursor.text[cursor.index] == U'\n') {
    ++cursor.line;
    cursor.column = 1;
  } else {
    ++cursor.column;
  }
  ++cursor.index;
}

[[nodiscard]] char32_t peek(const Cursor &cursor, std::size_t offset = 0) {
  const std::size_t index = cursor.index + offset;
  if (index >= cursor.text.size()) {
    return 0;
  }
  return cursor.text[index];
}

void skipSpaceAndComments(Cursor &cursor, std::vector<Diagnostic> &diagnostics) {
  while (cursor.index < cursor.text.size()) {
    const char32_t current = peek(cursor);
    if (current == U' ' || current == U'\t' || current == U'\r' || current == U'\n') {
      if (current == U'\r' && peek(cursor, 1) == U'\n') {
        advance(cursor);
      }
      advance(cursor);
      continue;
    }
    if (current == U'/' && peek(cursor, 1) == U'/') {
      while (cursor.index < cursor.text.size() && peek(cursor) != U'\n') {
        advance(cursor);
      }
      continue;
    }
    break;
  }
  (void)diagnostics;
}

[[nodiscard]] const std::unordered_map<std::u32string, TokenKind> &keywords() {
  static const std::unordered_map<std::u32string, TokenKind> table = [] {
    std::unordered_map<std::u32string, TokenKind> map;
    const std::pair<const char *, TokenKind> entries[] = {
      {"нехай", TokenKind::Let},
      {"це", TokenKind::Is},
      {"якщо", TokenKind::If},
      {"тоді", TokenKind::Then},
      {"інакше", TokenKind::Else},
      {"кінець", TokenKind::EndBlock},
      {"поки", TokenKind::While},
      {"для", TokenKind::For},
      {"кожного", TokenKind::Each},
      {"від", TokenKind::From},
      {"до", TokenKind::To},
      {"дія", TokenKind::Action},
      {"з", TokenKind::With},
      {"та", TokenKind::AndAlso},
      {"дає", TokenKind::Gives},
      {"повернути", TokenKind::Return},
      {"зупинити", TokenKind::Break},
      {"далі", TokenKind::Continue},
      {"прибрати", TokenKind::Remove},
      {"написати", TokenKind::Print},
      {"включити", TokenKind::Include},
      {"список", TokenKind::List},
      {"елемент", TokenKind::Element},
      {"так", TokenKind::True},
      {"ні", TokenKind::False},
      {"порожнє", TokenKind::Empty},
      {"і", TokenKind::And},
      {"або", TokenKind::Or},
      {"не", TokenKind::Not},
      {"додати", TokenKind::Add},
      {"відняти", TokenKind::Sub},
      {"дорівнює", TokenKind::Equal},
    };
    for (const auto &[word, kind] : entries) {
      bool ok = true;
      map.emplace(lowerCopy(decodeUtf8(word, ok)), kind);
    }
    return map;
  }();
  return table;
}

[[nodiscard]] bool isGreaterWord(const std::u32string &word) {
  return word == U"більша" || word == U"більший" || word == U"більше";
}

[[nodiscard]] bool isLessWord(const std::u32string &word) {
  return word == U"менша" || word == U"менший" || word == U"менше";
}

[[nodiscard]] bool isComparatorTail(const std::u32string &word) {
  return word == U"за" || word == U"ніж";
}

struct Mark {
  std::size_t index = 0;
  int line = 1;
  int column = 1;
};

[[nodiscard]] Mark markOf(const Cursor &cursor) {
  return Mark{cursor.index, cursor.line, cursor.column};
}

void rewind(Cursor &cursor, Mark mark) {
  cursor.index = mark.index;
  cursor.line = mark.line;
  cursor.column = mark.column;
}

[[nodiscard]] std::u32string scanWord(Cursor &cursor) {
  std::u32string word;
  if (cursor.index < cursor.text.size() && isApostrophe(peek(cursor)) &&
      isLetter(peek(cursor, 1))) {
    word.push_back(U'\'');
    advance(cursor);
  }
  while (cursor.index < cursor.text.size() && isWordPart(peek(cursor))) {
    char32_t codePoint = peek(cursor);
    if (isApostrophe(codePoint)) {
      codePoint = U'\'';
    }
    if (codePoint == U'-' && (word.empty() || !isLetter(peek(cursor, 1)))) {
      break;
    }
    word.push_back(codePoint);
    advance(cursor);
  }
  return word;
}

[[nodiscard]] std::optional<std::u32string> lookaheadWord(Cursor &cursor) {
  const Mark mark = markOf(cursor);
  std::vector<Diagnostic> ignored;
  skipSpaceAndComments(cursor, ignored);
  if (cursor.index >= cursor.text.size() ||
      !(isLetter(peek(cursor)) || isApostrophe(peek(cursor)))) {
    rewind(cursor, mark);
    return std::nullopt;
  }
  std::u32string word = lowerCopy(scanWord(cursor));
  rewind(cursor, mark);
  return word;
}

void consumeWord(Cursor &cursor) {
  std::vector<Diagnostic> ignored;
  skipSpaceAndComments(cursor, ignored);
  (void)scanWord(cursor);
}

Token make(TokenKind kind, std::string text, int line, int column, const Cursor &end,
           double number = 0) {
  Token token;
  token.kind = kind;
  token.text = std::move(text);
  token.number = number;
  token.line = line;
  token.column = column;
  token.endLine = end.line;
  token.endColumn = end.column;
  return token;
}

void scanNumber(Cursor &cursor, std::vector<Token> &tokens, std::vector<Diagnostic> &diagnostics) {
  const int line = cursor.line;
  const int column = cursor.column;
  std::string lexeme;
  while (isDigit(peek(cursor))) {
    lexeme.push_back(static_cast<char>(peek(cursor)));
    advance(cursor);
  }
  const char32_t separator = peek(cursor);
  if ((separator == U'.' || separator == U',') && isDigit(peek(cursor, 1))) {
    lexeme.push_back(static_cast<char>(separator));
    advance(cursor);
    while (isDigit(peek(cursor))) {
      lexeme.push_back(static_cast<char>(peek(cursor)));
      advance(cursor);
    }
  }
  std::string numeric = lexeme;
  for (char &symbol : numeric) {
    if (symbol == ',') {
      symbol = '.';
    }
  }
  try {
    tokens.push_back(make(TokenKind::Number, lexeme, line, column, cursor, std::stod(numeric)));
  } catch (const std::exception &) {
    diagnostics.push_back(Diagnostic{"Число «" + lexeme + "» не вміщується.", line, column,
                                     SourceSpan{line, column, cursor.line, cursor.column}});
    tokens.push_back(make(TokenKind::Number, lexeme, line, column, cursor, 0));
  }
}

void scanString(Cursor &cursor, std::vector<Token> &tokens, std::vector<Diagnostic> &diagnostics,
                char32_t quote) {
  const int line = cursor.line;
  const int column = cursor.column;
  advance(cursor);
  std::u32string value;
  bool closed = false;
  while (cursor.index < cursor.text.size()) {
    const char32_t current = peek(cursor);
    if (current == U'\n') {
      break;
    }
    if (current == quote) {
      advance(cursor);
      closed = true;
      break;
    }
    if (quote == U'"' && current == U'\\') {
      const char32_t escaped = peek(cursor, 1);
      if (escaped == U'\\' || escaped == U'"' || escaped == U'n') {
        value.push_back(escaped == U'n' ? U'\n' : escaped);
        advance(cursor);
        advance(cursor);
        continue;
      }
    }
    value.push_back(current);
    advance(cursor);
  }
  if (!closed) {
    diagnostics.push_back(Diagnostic{"Незакритий рядок.", line, column,
                                     SourceSpan{line, column, cursor.line, cursor.column}});
  }
  tokens.push_back(make(TokenKind::String, toUtf8(value), line, column, cursor));
}

void scanIdentifier(Cursor &cursor, std::vector<Token> &tokens) {
  const int line = cursor.line;
  const int column = cursor.column;
  const std::u32string raw = scanWord(cursor);
  const std::u32string folded = lowerCopy(raw);
  const std::string text = toUtf8(raw);

  auto emitPair = [&](TokenKind kind) {
    consumeWord(cursor);
    tokens.push_back(make(kind, text, line, column, cursor));
  };

  if (const auto next = lookaheadWord(cursor)) {
    if (folded == U"помножити" && *next == U"на") {
      emitPair(TokenKind::Mul);
      return;
    }
    if (folded == U"поділити" && *next == U"на") {
      emitPair(TokenKind::Div);
      return;
    }
    if (folded == U"не" && *next == U"дорівнює") {
      emitPair(TokenKind::NotEqual);
      return;
    }
    if (folded == U"не" && (isGreaterWord(*next) || isLessWord(*next))) {
      const Mark before = markOf(cursor);
      consumeWord(cursor);
      const auto tail = lookaheadWord(cursor);
      if (tail && isComparatorTail(*tail)) {
        consumeWord(cursor);
        tokens.push_back(make(isGreaterWord(*next) ? TokenKind::LessEqual : TokenKind::GreaterEqual,
                              text, line, column, cursor));
        return;
      }
      rewind(cursor, before);
    }
    if (isGreaterWord(folded) && isComparatorTail(*next)) {
      emitPair(TokenKind::Greater);
      return;
    }
    if (isLessWord(folded) && isComparatorTail(*next)) {
      emitPair(TokenKind::Less);
      return;
    }
  }

  if (const auto found = keywords().find(folded); found != keywords().end()) {
    tokens.push_back(make(found->second, text, line, column, cursor));
    return;
  }
  tokens.push_back(make(TokenKind::Identifier, text, line, column, cursor));
}

bool scanSymbol(Cursor &cursor, std::vector<Token> &tokens) {
  const char32_t current = peek(cursor);
  const char32_t next = peek(cursor, 1);
  const int line = cursor.line;
  const int column = cursor.column;
  const auto emit = [&](TokenKind kind, const char *text, int count) {
    for (int index = 0; index < count; ++index) {
      advance(cursor);
    }
    tokens.push_back(make(kind, text, line, column, cursor));
  };
  if (current == U'*' && next == U'*') {
    emit(TokenKind::Pow, "**", 2);
    return true;
  }
  if (current == U'*') {
    emit(TokenKind::Mul, "*", 1);
    return true;
  }
  if (current == U'/') {
    emit(TokenKind::Div, "/", 1);
    return true;
  }
  if (current == U'+') {
    emit(TokenKind::Add, "+", 1);
    return true;
  }
  if (current == U'-') {
    emit(TokenKind::Sub, "-", 1);
    return true;
  }
  if (current == U'%') {
    emit(TokenKind::Rem, "%", 1);
    return true;
  }
  if (current == U'>' && next == U'=') {
    emit(TokenKind::GreaterEqual, ">=", 2);
    return true;
  }
  if (current == U'<' && next == U'=') {
    emit(TokenKind::LessEqual, "<=", 2);
    return true;
  }
  if (current == U'<' && next == U'>') {
    emit(TokenKind::NotEqual, "<>", 2);
    return true;
  }
  if (current == U'!' && next == U'=') {
    emit(TokenKind::NotEqual, "!=", 2);
    return true;
  }
  if (current == U'=' && next == U'=') {
    emit(TokenKind::Equal, "==", 2);
    return true;
  }
  if (current == U'=') {
    emit(TokenKind::Equal, "=", 1);
    return true;
  }
  if (current == U'>') {
    emit(TokenKind::Greater, ">", 1);
    return true;
  }
  if (current == U'<') {
    emit(TokenKind::Less, "<", 1);
    return true;
  }
  return false;
}

} // namespace

std::string tokenName(TokenKind kind) {
  switch (kind) {
  case TokenKind::End:
    return "кінець тексту";
  case TokenKind::Identifier:
    return "ім'я";
  case TokenKind::Number:
    return "число";
  case TokenKind::String:
    return "текст";
  case TokenKind::Period:
    return "«.»";
  case TokenKind::Comma:
    return "«,»";
  case TokenKind::LeftParen:
    return "«(»";
  case TokenKind::RightParen:
    return "«)»";
  case TokenKind::Let:
    return "«нехай»";
  case TokenKind::Is:
    return "«це»";
  case TokenKind::If:
    return "«якщо»";
  case TokenKind::Then:
    return "«тоді»";
  case TokenKind::Else:
    return "«інакше»";
  case TokenKind::EndBlock:
    return "«кінець»";
  case TokenKind::While:
    return "«поки»";
  case TokenKind::For:
    return "«для»";
  case TokenKind::Each:
    return "«кожного»";
  case TokenKind::From:
    return "«від»";
  case TokenKind::To:
    return "«до»";
  case TokenKind::Action:
    return "«дія»";
  case TokenKind::With:
    return "«з»";
  case TokenKind::AndAlso:
    return "«та»";
  case TokenKind::Gives:
    return "«дає»";
  case TokenKind::Return:
    return "«повернути»";
  case TokenKind::Break:
    return "«зупинити»";
  case TokenKind::Continue:
    return "«далі»";
  case TokenKind::Remove:
    return "«прибрати»";
  case TokenKind::Print:
    return "«написати»";
  case TokenKind::Include:
    return "«включити»";
  case TokenKind::List:
    return "«список»";
  case TokenKind::Element:
    return "«елемент»";
  case TokenKind::True:
    return "«так»";
  case TokenKind::False:
    return "«ні»";
  case TokenKind::Empty:
    return "«порожнє»";
  case TokenKind::And:
    return "«і»";
  case TokenKind::Or:
    return "«або»";
  case TokenKind::Not:
    return "«не»";
  case TokenKind::Add:
    return "«додати»";
  case TokenKind::Sub:
    return "«відняти»";
  case TokenKind::Mul:
    return "«помножити на»";
  case TokenKind::Div:
    return "«поділити на»";
  case TokenKind::Greater:
    return "«більша за»";
  case TokenKind::Less:
    return "«менша за»";
  case TokenKind::GreaterEqual:
    return "«не менша за»";
  case TokenKind::LessEqual:
    return "«не більша за»";
  case TokenKind::Equal:
    return "«дорівнює»";
  case TokenKind::NotEqual:
    return "«не дорівнює»";
  case TokenKind::Pow:
    return "«**»";
  case TokenKind::Rem:
    return "«%»";
  }
  return "лексему";
}

LexResult lex(std::string_view source) {
  LexResult result;
  bool ok = true;
  Cursor cursor;
  cursor.text = decodeUtf8(source, ok);
  if (!ok) {
    result.diagnostics.push_back(
      Diagnostic{"Текст не є коректним UTF-8.", 1, 1, SourceSpan{1, 1, 1, 1}});
  }

  while (cursor.index < cursor.text.size() && result.diagnostics.size() < 20) {
    skipSpaceAndComments(cursor, result.diagnostics);
    if (cursor.index >= cursor.text.size()) {
      break;
    }
    const int line = cursor.line;
    const int column = cursor.column;
    const char32_t current = peek(cursor);
    if (isDigit(current)) {
      scanNumber(cursor, result.tokens, result.diagnostics);
      continue;
    }
    if (current == U'«' || current == U'"') {
      scanString(cursor, result.tokens, result.diagnostics, current == U'«' ? U'»' : U'"');
      continue;
    }
    if (current == U'.') {
      advance(cursor);
      result.tokens.push_back(make(TokenKind::Period, ".", line, column, cursor));
      continue;
    }
    if (current == U',') {
      advance(cursor);
      result.tokens.push_back(make(TokenKind::Comma, ",", line, column, cursor));
      continue;
    }
    if (current == U'(' || current == U')') {
      advance(cursor);
      result.tokens.push_back(make(current == U'(' ? TokenKind::LeftParen : TokenKind::RightParen,
                                   current == U'(' ? "(" : ")", line, column, cursor));
      continue;
    }
    if (isLetter(current) || isApostrophe(current)) {
      scanIdentifier(cursor, result.tokens);
      continue;
    }
    if (scanSymbol(cursor, result.tokens)) {
      continue;
    }
    result.diagnostics.push_back(
      Diagnostic{"Неочікуваний символ «" + toUtf8(std::u32string(1, current)) + "».", line, column,
                 SourceSpan{line, column, line, column + 1}});
    advance(cursor);
  }

  const Token end = make(TokenKind::End, "", cursor.line, cursor.column, cursor);
  result.tokens.push_back(end);
  return result;
}

namespace {

const std::unordered_map<std::string, int> &highlightWords() {
  static const std::unordered_map<std::string, int> words = [] {
    std::unordered_map<std::string, int> map;
    const char *entries[] = {"нехай",
                             "це",
                             "якщо",
                             "тоді",
                             "інакше",
                             "кінець",
                             "поки",
                             "для",
                             "кожного",
                             "від",
                             "до",
                             "дія",
                             "з",
                             "та",
                             "дає",
                             "повернути",
                             "написати",
                             "список",
                             "так",
                             "ні",
                             "і",
                             "або",
                             "не",
                             "додати",
                             "відняти",
                             "дорівнює",
                             "помножити",
                             "поділити",
                             "на",
                             "більша",
                             "більший",
                             "більше",
                             "менша",
                             "менший",
                             "менше",
                             "за",
                             "ніж",
                             "зупинити",
                             "далі",
                             "порожнє",
                             "елемент",
                             "прибрати",
                             "кількість",
                             "текст",
                             "число",
                             "довжина",
                             "прочитати",
                             "запис",
                             "поле",
                             "включити",
                             "поля",
                             "літера",
                             "модуль",
                             "остача",
                             "округлити",
                             "записати",
                             "зараз",
                             "квадратний-корінь",
                             "мінімум",
                             "максимум",
                             "донизу",
                             "догори",
                             "пі",
                             "е",
                             "синус",
                             "косинус",
                             "тангенс",
                             "котангенс",
                             "арксинус",
                             "арккосинус",
                             "арктангенс",
                             "арккотангенс",
                             "радіани",
                             "градуси",
                             "експонента",
                             "натуральний-логарифм",
                             "десятковий-логарифм",
                             "логарифм",
                             "корінь",
                             "нсд",
                             "нск",
                             "факторіал",
                             "перестановки",
                             "комбінації",
                             "розміщення",
                             "знак",
                             "гіпотенуза",
                             "середнє",
                             "відсоток",
                             "випадкове",
                             "сіяти",
                             "підрядок",
                             "замінити",
                             "розділити",
                             "великими",
                             "малими",
                             "починається",
                             "закінчується",
                             "опустити",
                             "підняти",
                             "перо",
                             "пера",
                             "колір",
                             "товщина",
                             "уперед",
                             "назад",
                             "праворуч",
                             "ліворуч",
                             "додому",
                             "очистити",
                             "малюнок",
                             "полотно",
                             "себе",
                             "собі",
                             "має",
                             "відібрати",
                             "впорядкувати",
                             "перетворити",
                             "знайти",
                             "містить",
                             "обернути",
                             "з'єднати",
                             "унікальні",
                             "скласти",
                             "словник",
                             "словника",
                             "значення",
                             "ключі",
                             "ключ",
                             "усі",
                             "якесь",
                             "дією",
                             "дію",
                             "дії"};
    for (const char *entry : entries) {
      map.emplace(lowerUtf8(entry), 1);
    }
    return map;
  }();
  return words;
}

} // namespace

bool isHighlightWord(std::string_view word) { return highlightWords().contains(lowerUtf8(word)); }

std::vector<std::string> completionWords() {
  std::vector<std::string> words;
  for (const auto &[word, unused] : highlightWords()) {
    (void)unused;
    words.push_back(word);
  }
  words.push_back("прочитати файл");
  return words;
}

} // namespace ngl::core
