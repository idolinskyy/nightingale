#include <core/engine.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <unistd.h>

namespace {
namespace json {

void appendUtf8(std::string &text, char32_t code);

struct Value {
  enum class Kind { Null, Bool, Number, String, Array, Object };
  Kind kind = Kind::Null;
  bool flag = false;
  std::int64_t integer = 0;
  bool whole = true;
  double number = 0;
  std::string text;
  std::vector<Value> array;
  std::vector<std::pair<std::string, Value>> fields;

  [[nodiscard]] const Value *field(std::string_view name) const {
    for (const auto &entry : fields) {
      if (entry.first == name) {
        return &entry.second;
      }
    }
    return nullptr;
  }

  [[nodiscard]] std::string fieldText(std::string_view name) const {
    const Value *value = field(name);
    return value != nullptr && value->kind == Kind::String ? value->text : std::string{};
  }
};

class Parser {
public:
  explicit Parser(std::string_view text) : text_(text) {}

  [[nodiscard]] std::optional<Value> parse() {
    skip();
    auto value = parseValue();
    return value;
  }

private:
  std::string_view text_;
  std::size_t index_ = 0;

  void skip() {
    while (index_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[index_])) != 0) {
      ++index_;
    }
  }

  [[nodiscard]] bool take(char expected) {
    skip();
    if (index_ < text_.size() && text_[index_] == expected) {
      ++index_;
      return true;
    }
    return false;
  }

  [[nodiscard]] std::optional<Value> parseValue() {
    skip();
    if (index_ >= text_.size()) {
      return std::nullopt;
    }
    const char current = text_[index_];
    if (current == '{') {
      return parseObject();
    }
    if (current == '[') {
      return parseArray();
    }
    if (current == '"') {
      auto text = parseString();
      if (!text) {
        return std::nullopt;
      }
      Value value;
      value.kind = Value::Kind::String;
      value.text = std::move(*text);
      return value;
    }
    if (current == 't' || current == 'f') {
      return parseBool();
    }
    if (current == 'n') {
      return parseNull();
    }
    if (current == '-' || (current >= '0' && current <= '9')) {
      return parseNumber();
    }
    return std::nullopt;
  }

  [[nodiscard]] std::optional<Value> parseObject() {
    if (!take('{')) {
      return std::nullopt;
    }
    Value value;
    value.kind = Value::Kind::Object;
    skip();
    if (take('}')) {
      return value;
    }
    while (index_ < text_.size()) {
      auto key = parseString();
      if (!key || !take(':')) {
        return std::nullopt;
      }
      auto child = parseValue();
      if (!child) {
        return std::nullopt;
      }
      value.fields.emplace_back(std::move(*key), std::move(*child));
      skip();
      if (take('}')) {
        return value;
      }
      if (!take(',')) {
        return std::nullopt;
      }
    }
    return std::nullopt;
  }

  [[nodiscard]] std::optional<Value> parseArray() {
    if (!take('[')) {
      return std::nullopt;
    }
    Value value;
    value.kind = Value::Kind::Array;
    skip();
    if (take(']')) {
      return value;
    }
    while (index_ < text_.size()) {
      auto child = parseValue();
      if (!child) {
        return std::nullopt;
      }
      value.array.push_back(std::move(*child));
      skip();
      if (take(']')) {
        return value;
      }
      if (!take(',')) {
        return std::nullopt;
      }
    }
    return std::nullopt;
  }

  [[nodiscard]] std::optional<std::string> parseString() {
    skip();
    if (!take('"')) {
      return std::nullopt;
    }
    std::string text;
    while (index_ < text_.size()) {
      const char current = text_[index_++];
      if (current == '"') {
        return text;
      }
      if (current != '\\') {
        text.push_back(current);
        continue;
      }
      if (index_ >= text_.size()) {
        return std::nullopt;
      }
      const char escaped = text_[index_++];
      switch (escaped) {
      case '"':
      case '\\':
      case '/':
        text.push_back(escaped);
        break;
      case 'b':
        text.push_back('\b');
        break;
      case 'f':
        text.push_back('\f');
        break;
      case 'n':
        text.push_back('\n');
        break;
      case 'r':
        text.push_back('\r');
        break;
      case 't':
        text.push_back('\t');
        break;
      case 'u':
        if (!appendUnicode(text)) {
          return std::nullopt;
        }
        break;
      default:
        return std::nullopt;
      }
    }
    return std::nullopt;
  }

  [[nodiscard]] bool appendUnicode(std::string &text) {
    const auto unit = readHex();
    if (!unit) {
      return false;
    }
    char32_t code = *unit;
    if (code >= 0xD800 && code <= 0xDBFF && index_ + 2 < text_.size() && text_[index_] == '\\' &&
        text_[index_ + 1] == 'u') {
      index_ += 2;
      const auto low = readHex();
      if (!low || *low < 0xDC00 || *low > 0xDFFF) {
        return false;
      }
      code = 0x10000 + (((code - 0xD800) << 10) | (*low - 0xDC00));
    }
    appendUtf8(text, code);
    return true;
  }

  [[nodiscard]] std::optional<char32_t> readHex() {
    if (index_ + 4 > text_.size()) {
      return std::nullopt;
    }
    char32_t value = 0;
    for (int place = 0; place < 4; ++place) {
      const char digit = text_[index_++];
      value <<= 4;
      if (digit >= '0' && digit <= '9') {
        value |= static_cast<char32_t>(digit - '0');
      } else if (digit >= 'a' && digit <= 'f') {
        value |= static_cast<char32_t>(digit - 'a' + 10);
      } else if (digit >= 'A' && digit <= 'F') {
        value |= static_cast<char32_t>(digit - 'A' + 10);
      } else {
        return std::nullopt;
      }
    }
    return value;
  }

  [[nodiscard]] std::optional<Value> parseBool() {
    if (text_.substr(index_, 4) == "true") {
      index_ += 4;
      Value value;
      value.kind = Value::Kind::Bool;
      value.flag = true;
      return value;
    }
    if (text_.substr(index_, 5) == "false") {
      index_ += 5;
      Value value;
      value.kind = Value::Kind::Bool;
      value.flag = false;
      return value;
    }
    return std::nullopt;
  }

  [[nodiscard]] std::optional<Value> parseNull() {
    if (text_.substr(index_, 4) != "null") {
      return std::nullopt;
    }
    index_ += 4;
    return Value{};
  }

  [[nodiscard]] std::optional<Value> parseNumber() {
    const std::size_t begin = index_;
    if (text_[index_] == '-') {
      ++index_;
    }
    if (index_ >= text_.size() || std::isdigit(static_cast<unsigned char>(text_[index_])) == 0) {
      return std::nullopt;
    }
    while (index_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[index_])) != 0) {
      ++index_;
    }
    bool whole = true;
    if (index_ < text_.size() && text_[index_] == '.') {
      whole = false;
      ++index_;
      while (index_ < text_.size() &&
             std::isdigit(static_cast<unsigned char>(text_[index_])) != 0) {
        ++index_;
      }
    }
    if (index_ < text_.size() && (text_[index_] == 'e' || text_[index_] == 'E')) {
      whole = false;
      ++index_;
      if (index_ < text_.size() && (text_[index_] == '+' || text_[index_] == '-')) {
        ++index_;
      }
      while (index_ < text_.size() &&
             std::isdigit(static_cast<unsigned char>(text_[index_])) != 0) {
        ++index_;
      }
    }
    const std::string token(text_.substr(begin, index_ - begin));
    Value value;
    value.kind = Value::Kind::Number;
    value.whole = whole;
    if (whole) {
      std::int64_t integer = 0;
      const auto parsed = std::from_chars(token.data(), token.data() + token.size(), integer);
      if (parsed.ec != std::errc{}) {
        return std::nullopt;
      }
      value.integer = integer;
      value.number = static_cast<double>(integer);
    } else {
      value.number = std::strtod(token.c_str(), nullptr);
    }
    return value;
  }
};

void appendUtf8(std::string &text, char32_t code) {
  if (code <= 0x7F) {
    text.push_back(static_cast<char>(code));
  } else if (code <= 0x7FF) {
    text.push_back(static_cast<char>(0xC0 | (code >> 6)));
    text.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  } else if (code <= 0xFFFF) {
    text.push_back(static_cast<char>(0xE0 | (code >> 12)));
    text.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    text.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  } else {
    text.push_back(static_cast<char>(0xF0 | (code >> 18)));
    text.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
    text.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    text.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  }
}

[[nodiscard]] std::string escape(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char raw : text) {
    const auto current = static_cast<unsigned char>(raw);
    switch (current) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (current < 0x20) {
        constexpr char digits[] = "0123456789abcdef";
        out += "\\u00";
        out.push_back(digits[current >> 4]);
        out.push_back(digits[current & 0x0F]);
      } else {
        out.push_back(static_cast<char>(current));
      }
      break;
    }
  }
  return out;
}

void write(std::ostream &out, const Value &value) {
  switch (value.kind) {
  case Value::Kind::Null:
    out << "null";
    break;
  case Value::Kind::Bool:
    out << (value.flag ? "true" : "false");
    break;
  case Value::Kind::Number:
    if (value.whole) {
      out << value.integer;
    } else {
      out << value.number;
    }
    break;
  case Value::Kind::String:
    out << '"' << escape(value.text) << '"';
    break;
  case Value::Kind::Array:
    out << '[';
    for (std::size_t index = 0; index < value.array.size(); ++index) {
      if (index != 0) {
        out << ',';
      }
      write(out, value.array[index]);
    }
    out << ']';
    break;
  case Value::Kind::Object:
    out << '{';
    for (std::size_t index = 0; index < value.fields.size(); ++index) {
      if (index != 0) {
        out << ',';
      }
      out << '"' << escape(value.fields[index].first) << "\":";
      write(out, value.fields[index].second);
    }
    out << '}';
    break;
  }
}

[[nodiscard]] Value string(std::string text) {
  Value value;
  value.kind = Value::Kind::String;
  value.text = std::move(text);
  return value;
}

[[nodiscard]] Value boolean(bool flag) {
  Value value;
  value.kind = Value::Kind::Bool;
  value.flag = flag;
  return value;
}

[[nodiscard]] Value integer(std::int64_t number) {
  Value value;
  value.kind = Value::Kind::Number;
  value.whole = true;
  value.integer = number;
  value.number = static_cast<double>(number);
  return value;
}

[[nodiscard]] Value array(std::vector<Value> values = {}) {
  Value value;
  value.kind = Value::Kind::Array;
  value.array = std::move(values);
  return value;
}

[[nodiscard]] Value object(std::vector<std::pair<std::string, Value>> fields = {}) {
  Value value;
  value.kind = Value::Kind::Object;
  value.fields = std::move(fields);
  return value;
}

} // namespace json

[[nodiscard]] int delayMilliseconds() {
  const char *text = std::getenv("NIGHTINGALE_LSP_DELAY_MS");
  if (text == nullptr || text[0] == '\0') {
    return 350;
  }
  int value = 350;
  const auto parsed = std::from_chars(text, text + std::char_traits<char>::length(text), value);
  if (parsed.ec != std::errc{} || value < 0) {
    return 350;
  }
  return value;
}

[[nodiscard]] std::string percentDecode(std::string_view text) {
  std::string out;
  for (std::size_t index = 0; index < text.size(); ++index) {
    if (text[index] == '%' && index + 2 < text.size()) {
      auto hex = [](char digit) -> int {
        if (digit >= '0' && digit <= '9') {
          return digit - '0';
        }
        if (digit >= 'a' && digit <= 'f') {
          return digit - 'a' + 10;
        }
        if (digit >= 'A' && digit <= 'F') {
          return digit - 'A' + 10;
        }
        return -1;
      };
      const int high = hex(text[index + 1]);
      const int low = hex(text[index + 2]);
      if (high >= 0 && low >= 0) {
        out.push_back(static_cast<char>((high << 4) | low));
        index += 2;
        continue;
      }
    }
    out.push_back(text[index]);
  }
  return out;
}

[[nodiscard]] std::string percentEncode(std::string_view text) {
  std::string out;
  constexpr char digits[] = "0123456789ABCDEF";
  for (const char raw : text) {
    const auto current = static_cast<unsigned char>(raw);
    const bool plain = (current >= 'a' && current <= 'z') || (current >= 'A' && current <= 'Z') ||
                       (current >= '0' && current <= '9') || current == '/' || current == '-' ||
                       current == '_' || current == '.' || current == '~';
    if (plain) {
      out.push_back(static_cast<char>(current));
    } else {
      out.push_back('%');
      out.push_back(digits[current >> 4]);
      out.push_back(digits[current & 0x0F]);
    }
  }
  return out;
}

[[nodiscard]] std::string uriToPath(std::string_view uri) {
  constexpr std::string_view prefix = "file://";
  if (!uri.starts_with(prefix)) {
    return std::string(uri);
  }
  std::string_view path = uri.substr(prefix.size());
  if (path.starts_with("localhost")) {
    path.remove_prefix(std::string_view("localhost").size());
  }
  return percentDecode(path);
}

[[nodiscard]] std::string pathToUri(std::string_view path) {
  if (path.starts_with("file://")) {
    return std::string(path);
  }
  return "file://" + percentEncode(path);
}

struct CodePoint {
  char32_t code = 0;
  int utf16 = 1;
};

[[nodiscard]] std::vector<CodePoint> codePoints(std::string_view line) {
  std::vector<CodePoint> points;
  for (std::size_t index = 0; index < line.size();) {
    const auto byte = static_cast<unsigned char>(line[index]);
    char32_t code = byte;
    std::size_t width = 1;
    if ((byte & 0x80U) == 0) {
      width = 1;
    } else if ((byte & 0xE0U) == 0xC0U && index + 1 < line.size()) {
      code = (byte & 0x1FU) << 6;
      code |= static_cast<unsigned char>(line[index + 1]) & 0x3FU;
      width = 2;
    } else if ((byte & 0xF0U) == 0xE0U && index + 2 < line.size()) {
      code = (byte & 0x0FU) << 12;
      code |= (static_cast<unsigned char>(line[index + 1]) & 0x3FU) << 6;
      code |= static_cast<unsigned char>(line[index + 2]) & 0x3FU;
      width = 3;
    } else if ((byte & 0xF8U) == 0xF0U && index + 3 < line.size()) {
      code = (byte & 0x07U) << 18;
      code |= (static_cast<unsigned char>(line[index + 1]) & 0x3FU) << 12;
      code |= (static_cast<unsigned char>(line[index + 2]) & 0x3FU) << 6;
      code |= static_cast<unsigned char>(line[index + 3]) & 0x3FU;
      width = 4;
    }
    points.push_back(CodePoint{code, code > 0xFFFF ? 2 : 1});
    index += width;
  }
  return points;
}

[[nodiscard]] std::vector<std::string_view> linesOf(std::string_view text) {
  std::vector<std::string_view> lines;
  std::size_t begin = 0;
  for (std::size_t index = 0; index <= text.size(); ++index) {
    if (index == text.size() || text[index] == '\n') {
      std::size_t end = index;
      if (end > begin && text[end - 1] == '\r') {
        --end;
      }
      lines.emplace_back(text.substr(begin, end - begin));
      begin = index + 1;
    }
  }
  if (lines.empty()) {
    lines.emplace_back();
  }
  return lines;
}

[[nodiscard]] int utf16Column(std::string_view line, int codePointColumn) {
  const auto points = codePoints(line);
  const int limit = std::max(0, codePointColumn);
  int units = 0;
  for (int index = 0; index < limit && index < static_cast<int>(points.size()); ++index) {
    units += points[static_cast<std::size_t>(index)].utf16;
  }
  return units;
}

[[nodiscard]] int codePointColumn(std::string_view line, int utf16) {
  const auto points = codePoints(line);
  int consumed = 0;
  int column = 0;
  for (const CodePoint &point : points) {
    if (consumed >= utf16) {
      break;
    }
    consumed += point.utf16;
    ++column;
  }
  return column;
}

[[nodiscard]] json::Value position(std::string_view text, int line, int column) {
  const auto lines = linesOf(text);
  const int index = std::clamp(line - 1, 0, static_cast<int>(lines.size()) - 1);
  const int utf16 = utf16Column(lines[static_cast<std::size_t>(index)], std::max(0, column - 1));
  return json::object({{"line", json::integer(index)}, {"character", json::integer(utf16)}});
}

[[nodiscard]] json::Value rangeFor(std::string_view text, const ngl::core::SourceSpan &span) {
  return json::object({{"start", position(text, span.startLine, span.startColumn)},
                       {"end", position(text, span.endLine, span.endColumn)}});
}

[[nodiscard]] std::string idText(const json::Value &id) {
  if (id.kind == json::Value::Kind::Number && id.whole) {
    return std::to_string(id.integer);
  }
  if (id.kind == json::Value::Kind::String) {
    return "\"" + json::escape(id.text) + "\"";
  }
  return "null";
}

class Server {
public:
  void run() {
    worker_ = std::thread([this] { diagnosticLoop(); });
    std::string buffer;
    char chunk[4096];
    while (!stopping_) {
      const ssize_t count = ::read(0, chunk, sizeof(chunk));
      if (count <= 0) {
        break;
      }
      buffer.append(chunk, static_cast<std::size_t>(count));
      while (auto message = takeMessage(buffer)) {
        handle(*message);
      }
    }
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) {
      worker_.join();
    }
  }

private:
  struct Document {
    std::string uri;
    std::string path;
    std::string text;
  };

  std::mutex mutex_;
  std::mutex writeMutex_;
  std::condition_variable wake_;
  std::thread worker_;
  bool stopping_ = false;
  bool dirty_ = false;
  bool shutdown_ = false;
  std::uint64_t revision_ = 0;
  int delay_ = delayMilliseconds();
  std::unordered_map<std::string, Document> documents_;
  std::unordered_map<std::string, std::filesystem::file_time_type> includeTimes_;
  std::vector<std::string> published_;
  ngl::core::Engine engine_;

  [[nodiscard]] static std::optional<std::string> takeMessage(std::string &buffer) {
    std::size_t headerEnd = buffer.find("\r\n\r\n");
    std::size_t separator = 4;
    if (headerEnd == std::string::npos) {
      headerEnd = buffer.find("\n\n");
      separator = 2;
    }
    if (headerEnd == std::string::npos) {
      return std::nullopt;
    }
    const std::string header = buffer.substr(0, headerEnd);
    std::size_t length = 0;
    std::size_t cursor = 0;
    while (cursor < header.size()) {
      std::size_t lineEnd = header.find('\n', cursor);
      if (lineEnd == std::string::npos) {
        lineEnd = header.size();
      }
      std::string line = header.substr(cursor, lineEnd - cursor);
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      constexpr std::string_view key = "Content-Length:";
      if (line.size() >= key.size() &&
          std::equal(key.begin(), key.end(), line.begin(), [](char left, char right) {
            return std::tolower(static_cast<unsigned char>(left)) ==
                   std::tolower(static_cast<unsigned char>(right));
          })) {
        const char *begin = line.data() + key.size();
        const char *end = line.data() + line.size();
        while (begin < end && std::isspace(static_cast<unsigned char>(*begin)) != 0) {
          ++begin;
        }
        const auto parsed = std::from_chars(begin, end, length);
        if (parsed.ec != std::errc{}) {
          length = 0;
        }
      }
      cursor = lineEnd + 1;
    }
    if (buffer.size() < headerEnd + separator + length) {
      return std::nullopt;
    }
    std::string body = buffer.substr(headerEnd + separator, length);
    buffer.erase(0, headerEnd + separator + length);
    return body;
  }

  void send(std::string body) {
    std::lock_guard lock(writeMutex_);
    std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body;
    std::cout.flush();
  }

  void reply(const json::Value &id, const json::Value &result) {
    std::ostringstream body;
    body << "{\"jsonrpc\":\"2.0\",\"id\":" << idText(id) << ",\"result\":";
    json::write(body, result);
    body << '}';
    send(body.str());
  }

  void replyError(const json::Value &id, int code, const std::string &message) {
    std::ostringstream body;
    body << "{\"jsonrpc\":\"2.0\",\"id\":" << idText(id) << ",\"error\":{\"code\":" << code
         << ",\"message\":\"" << json::escape(message) << "\"}}";
    send(body.str());
  }

  void notify(const std::string &method, const json::Value &params) {
    std::ostringstream body;
    body << "{\"jsonrpc\":\"2.0\",\"method\":\"" << method << "\",\"params\":";
    json::write(body, params);
    body << '}';
    send(body.str());
  }

  void handle(const std::string &body) {
    json::Parser parser(body);
    const auto message = parser.parse();
    if (!message || message->kind != json::Value::Kind::Object) {
      return;
    }
    const std::string method = message->fieldText("method");
    const json::Value *id = message->field("id");
    const json::Value *params = message->field("params");
    if (method == "initialize") {
      reply(id != nullptr ? *id : json::Value{}, initializeResult());
      return;
    }
    if (method == "shutdown") {
      shutdown_ = true;
      reply(id != nullptr ? *id : json::Value{}, json::Value{});
      return;
    }
    if (method == "exit") {
      std::exit(shutdown_ ? 0 : 1);
    }
    if (id == nullptr) {
      if (method == "textDocument/didOpen" || method == "textDocument/didChange") {
        updateDocument(method, params);
      } else if (method == "textDocument/didClose") {
        closeDocument(params);
      }
      return;
    }
    if (method == "textDocument/completion") {
      reply(*id, completion(params));
      return;
    }
    if (method == "textDocument/definition") {
      reply(*id, definition(params));
      return;
    }
    if (method == "textDocument/hover") {
      reply(*id, hover(params));
      return;
    }
    if (method == "textDocument/formatting") {
      reply(*id, formatting(params));
      return;
    }
    replyError(*id, -32601, "Метод не підтримано.");
  }

  [[nodiscard]] static json::Value initializeResult() {
    return json::object(
      {{"capabilities", json::object({{"positionEncoding", json::string("utf-16")},
                                      {"textDocumentSync", json::integer(1)},
                                      {"completionProvider",
                                       json::object({{"resolveProvider", json::boolean(false)}})},
                                      {"definitionProvider", json::boolean(true)},
                                      {"hoverProvider", json::boolean(true)},
                                      {"documentFormattingProvider", json::boolean(true)}})},
       {"serverInfo", json::object({{"name", json::string("nightingale-lsp")},
                                    {"version", json::string(NIGHTINGALE_VERSION)}})}});
  }

  void updateDocument(const std::string &method, const json::Value *params) {
    if (params == nullptr) {
      return;
    }
    const json::Value *document = params->field("textDocument");
    if (document == nullptr) {
      return;
    }
    const std::string uri = document->fieldText("uri");
    std::string text;
    if (method == "textDocument/didOpen") {
      text = document->fieldText("text");
    } else if (const json::Value *changes = params->field("contentChanges");
               changes != nullptr && !changes->array.empty()) {
      text = changes->array.back().fieldText("text");
    } else {
      return;
    }
    {
      std::lock_guard lock(mutex_);
      documents_[uri] = Document{uri, uriToPath(uri), std::move(text)};
      ++revision_;
      dirty_ = true;
    }
    wake_.notify_all();
  }

  void closeDocument(const json::Value *params) {
    if (params == nullptr) {
      return;
    }
    const json::Value *document = params->field("textDocument");
    if (document == nullptr) {
      return;
    }
    const std::string uri = document->fieldText("uri");
    {
      std::lock_guard lock(mutex_);
      documents_.erase(uri);
      ++revision_;
      dirty_ = true;
    }
    wake_.notify_all();
    notify("textDocument/publishDiagnostics",
           json::object({{"uri", json::string(uri)}, {"diagnostics", json::array()}}));
  }

  [[nodiscard]] static std::filesystem::file_time_type includeStamp(const std::string &path) {
    std::error_code error;
    const auto stamp = std::filesystem::last_write_time(path, error);
    return error ? std::filesystem::file_time_type{} : stamp;
  }

  [[nodiscard]] bool includedFilesChanged() const {
    for (const auto &[path, seen] : includeTimes_) {
      if (includeStamp(path) != seen) {
        return true;
      }
    }
    return false;
  }

  void diagnosticLoop() {
    std::uint64_t seen = 0;
    while (true) {
      std::vector<std::pair<std::string, Document>> documents;
      {
        std::unique_lock lock(mutex_);
        if (!dirty_) {
          wake_.wait_for(lock, std::chrono::milliseconds(delay_),
                         [&] { return stopping_ || dirty_; });
        }
        if (stopping_) {
          return;
        }
        if (!dirty_) {
          if (!includedFilesChanged()) {
            continue;
          }
          dirty_ = true;
        }
        const std::uint64_t token = revision_;
        const bool changed = wake_.wait_for(lock, std::chrono::milliseconds(delay_),
                                            [&] { return stopping_ || revision_ != token; });
        if (stopping_) {
          return;
        }
        if (changed && revision_ != token) {
          continue;
        }
        dirty_ = false;
        seen = revision_;
        documents.assign(documents_.begin(), documents_.end());
      }
      std::vector<std::pair<std::string, json::Value>> batches;
      std::vector<std::string> touched;
      std::unordered_map<std::string, std::filesystem::file_time_type> freshTimes;
      for (const auto &[uri, document] : documents) {
        const auto result = engine_.check(document.text, document.path);
        for (const std::string &path : result.included) {
          freshTimes.insert_or_assign(path, includeStamp(path));
        }
        std::unordered_map<std::string, json::Value> byPath;
        for (const ngl::core::Diagnostic &diagnostic : result.diagnostics) {
          const std::string path = diagnostic.path.empty() ? document.path : diagnostic.path;
          auto &bucket = byPath[path];
          if (bucket.kind != json::Value::Kind::Array) {
            bucket = json::array();
          }
          const std::string shown = textFor(path, document);
          ngl::core::SourceSpan span = diagnostic.span;
          if (span.startLine <= 0) {
            span.startLine = diagnostic.line;
            span.startColumn = diagnostic.column;
            span.endLine = diagnostic.line;
            span.endColumn = diagnostic.column;
          }
          bucket.array.push_back(json::object({{"range", rangeFor(shown, span)},
                                               {"severity", json::integer(1)},
                                               {"source", json::string("Соловей")},
                                               {"message", json::string(diagnostic.message)}}));
        }
        for (auto &[path, diagnostics] : byPath) {
          const std::string uriForPath = path == document.path ? uri : pathToUri(path);
          batches.emplace_back(uriForPath, std::move(diagnostics));
          touched.push_back(uriForPath);
        }
        if (!byPath.contains(document.path)) {
          batches.emplace_back(uri, json::array());
          touched.push_back(uri);
        }
      }
      std::vector<std::string> stale;
      {
        std::lock_guard lock(mutex_);
        if (revision_ != seen) {
          dirty_ = true;
          continue;
        }
        includeTimes_ = std::move(freshTimes);
        for (const std::string &uri : published_) {
          if (std::find(touched.begin(), touched.end(), uri) == touched.end()) {
            stale.push_back(uri);
          }
        }
        published_ = std::move(touched);
      }
      for (const std::string &uri : stale) {
        notify("textDocument/publishDiagnostics",
               json::object({{"uri", json::string(uri)}, {"diagnostics", json::array()}}));
      }
      for (const auto &[uri, diagnostics] : batches) {
        notify("textDocument/publishDiagnostics",
               json::object({{"uri", json::string(uri)}, {"diagnostics", diagnostics}}));
      }
    }
  }

  [[nodiscard]] static std::string textFor(const std::string &path, const Document &document) {
    if (path.empty() || path == document.path) {
      return document.text;
    }
    std::ifstream input(path);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{}};
  }

  [[nodiscard]] std::optional<Document> documentOf(const json::Value *params) {
    if (params == nullptr) {
      return std::nullopt;
    }
    const json::Value *document = params->field("textDocument");
    if (document == nullptr) {
      return std::nullopt;
    }
    std::lock_guard lock(mutex_);
    const auto found = documents_.find(document->fieldText("uri"));
    if (found == documents_.end()) {
      return std::nullopt;
    }
    return found->second;
  }

  [[nodiscard]] static std::pair<int, int> cursor(const json::Value *params,
                                                  std::string_view text) {
    const json::Value *positionValue = params == nullptr ? nullptr : params->field("position");
    int line = 0;
    int character = 0;
    if (positionValue != nullptr) {
      if (const json::Value *lineValue = positionValue->field("line");
          lineValue != nullptr && lineValue->kind == json::Value::Kind::Number) {
        line = static_cast<int>(lineValue->integer);
      }
      if (const json::Value *characterValue = positionValue->field("character");
          characterValue != nullptr && characterValue->kind == json::Value::Kind::Number) {
        character = static_cast<int>(characterValue->integer);
      }
    }
    const auto lines = linesOf(text);
    const int safeLine = std::clamp(line, 0, static_cast<int>(lines.size()) - 1);
    const int column = codePointColumn(lines[static_cast<std::size_t>(safeLine)], character) + 1;
    return {safeLine + 1, column};
  }

  [[nodiscard]] json::Value completion(const json::Value *params) {
    const auto document = documentOf(params);
    if (!document) {
      return json::array();
    }
    const auto [line, column] = cursor(params, document->text);
    const auto checked = engine_.check(document->text, document->path);
    const std::string prefix = wordPrefix(document->text, line, column);
    std::vector<json::Value> items;
    auto matches = [&](std::string_view name) {
      return prefix.empty() ||
             (name.size() >= prefix.size() && name.substr(0, prefix.size()) == prefix);
    };
    for (const std::string &word : engine_.keywords()) {
      if (!matches(word)) {
        continue;
      }
      items.push_back(json::object({{"label", json::string(word)},
                                    {"kind", json::integer(14)},
                                    {"detail", json::string("Ключове слово")}}));
    }
    for (const ngl::core::Symbol &symbol : checked.symbols) {
      if (!matches(symbol.name)) {
        continue;
      }
      std::string detail = "Змінна";
      int kind = 6;
      std::string label = symbol.name;
      if (symbol.kind == ngl::core::SymbolKind::Action) {
        kind = 3;
        detail = symbol.parameters.empty() ? "Дія без аргументів" : "Дія";
        if (!symbol.parameters.empty()) {
          label += " з ";
          detail = "Аргументи: ";
          for (std::size_t index = 0; index < symbol.parameters.size(); ++index) {
            if (index != 0) {
              label += " та ";
              detail += ", ";
            }
            label += symbol.parameters[index];
            detail += symbol.parameters[index];
          }
        }
      } else if (symbol.kind == ngl::core::SymbolKind::Parameter) {
        detail = "Параметр";
      } else if (symbol.kind == ngl::core::SymbolKind::Record) {
        kind = 22;
        detail = "Запис";
        if (!symbol.members.empty()) {
          detail += " · поля: ";
          for (std::size_t index = 0; index < symbol.members.size(); ++index) {
            if (index != 0) {
              detail += ", ";
            }
            detail += symbol.members[index];
          }
        }
      }
      items.push_back(json::object({{"label", json::string(std::move(label))},
                                    {"kind", json::integer(kind)},
                                    {"filterText", json::string(symbol.name)},
                                    {"insertText", json::string(symbol.name)},
                                    {"detail", json::string(std::move(detail))}}));
    }
    return json::array(std::move(items));
  }

  [[nodiscard]] static std::string wordPrefix(std::string_view text, int line, int column) {
    const auto lines = linesOf(text);
    if (line < 1 || line > static_cast<int>(lines.size())) {
      return {};
    }
    const auto points = codePoints(lines[static_cast<std::size_t>(line - 1)]);
    int end = std::clamp(column - 1, 0, static_cast<int>(points.size()));
    int begin = end;
    auto word = [](char32_t code) {
      return code == U'\'' || code == U'-' || code == U'’' || (code >= U'0' && code <= U'9') ||
             (code >= U'A' && code <= U'Z') || (code >= U'a' && code <= U'z') ||
             (code >= U'а' && code <= U'я') || code == U'і' || code == U'ї' || code == U'є' ||
             code == U'ґ' || (code >= U'А' && code <= U'Я') || code == U'І' || code == U'Ї' ||
             code == U'Є' || code == U'Ґ';
    };
    while (begin > 0 && word(points[static_cast<std::size_t>(begin - 1)].code)) {
      --begin;
    }
    std::string prefix;
    for (int index = begin; index < end; ++index) {
      json::appendUtf8(prefix, points[static_cast<std::size_t>(index)].code);
    }
    return prefix;
  }

  [[nodiscard]] json::Value definition(const json::Value *params) {
    const auto document = documentOf(params);
    if (!document) {
      return json::Value{};
    }
    const auto [line, column] = cursor(params, document->text);
    const auto symbol = engine_.declaration(document->text, line, column, document->path);
    if (!symbol) {
      return json::Value{};
    }
    const std::string path = symbol->path.empty() ? document->path : symbol->path;
    const std::string uri = path == document->path ? document->uri : pathToUri(path);
    return json::object({{"uri", json::string(uri)},
                         {"range", rangeFor(textFor(path, *document), symbol->declaration)}});
  }

  [[nodiscard]] json::Value hover(const json::Value *params) {
    const auto document = documentOf(params);
    if (!document) {
      return json::Value{};
    }
    const auto [line, column] = cursor(params, document->text);
    const auto symbol = engine_.declaration(document->text, line, column, document->path);
    if (!symbol) {
      return json::Value{};
    }
    std::string text;
    if (symbol->kind == ngl::core::SymbolKind::Action) {
      text = "Дія " + symbol->name;
      if (symbol->parameters.empty()) {
        text += "\nБез аргументів";
      } else {
        text += "\nАргументи: ";
        for (std::size_t index = 0; index < symbol->parameters.size(); ++index) {
          if (index != 0) {
            text += ", ";
          }
          text += symbol->parameters[index];
        }
      }
    } else if (symbol->kind == ngl::core::SymbolKind::Parameter) {
      text = "Параметр " + symbol->name;
    } else if (symbol->kind == ngl::core::SymbolKind::Record) {
      text = "Запис " + symbol->name;
      if (!symbol->members.empty()) {
        text += "\nПоля: ";
        for (std::size_t index = 0; index < symbol->members.size(); ++index) {
          if (index != 0) {
            text += ", ";
          }
          text += symbol->members[index];
        }
      }
    } else {
      text = "Змінна " + symbol->name;
    }
    text += "\nРядок " + std::to_string(symbol->declaration.startLine);
    return json::object({{"contents", json::object({{"kind", json::string("plaintext")},
                                                    {"value", json::string(std::move(text))}})}});
  }

  [[nodiscard]] json::Value formatting(const json::Value *params) {
    const auto document = documentOf(params);
    if (!document) {
      return json::array();
    }
    ngl::core::IndentStyle indent;
    if (params != nullptr) {
      if (const json::Value *options = params->field("options"); options != nullptr) {
        if (const json::Value *tab = options->field("tabSize");
            tab != nullptr && tab->kind == json::Value::Kind::Number) {
          indent.spaces = static_cast<int>(std::clamp<std::int64_t>(tab->integer, 1, 16));
        }
        if (const json::Value *spaces = options->field("insertSpaces");
            spaces != nullptr && spaces->kind == json::Value::Kind::Bool) {
          indent.tabs = !spaces->flag;
        }
      }
    }
    const auto formatted = engine_.format(document->text, indent);
    if (formatted.status != ngl::core::RunStatus::Ok) {
      return json::array();
    }
    const auto lines = linesOf(document->text);
    const int lastLine = lines.empty() ? 0 : static_cast<int>(lines.size()) - 1;
    const int lastCharacter =
      lines.empty() ? 0
                    : utf16Column(lines.back(), static_cast<int>(codePoints(lines.back()).size()));
    return json::array({json::object(
      {{"range",
        json::object(
          {{"start", json::object({{"line", json::integer(0)}, {"character", json::integer(0)}})},
           {"end", json::object({{"line", json::integer(lastLine)},
                                 {"character", json::integer(lastCharacter)}})}})},
       {"newText", json::string(formatted.text)}})});
  }
};

} // namespace

int main() {
  std::ios::sync_with_stdio(false);
  std::signal(SIGPIPE, SIG_IGN);
  Server server;
  server.run();
  return 0;
}
