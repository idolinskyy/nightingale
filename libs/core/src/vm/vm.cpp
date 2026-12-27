#include "internal/pipeline.hpp"

#include "internal/unicode.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#ifdef NGL_USE_GMP
#include <gmp.h>
#endif
#include <cmath>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <sstream>
#include <string_view>
#include <utility>

namespace ngl::core {
namespace {

constexpr std::uint32_t kMaxFrameLocals = 1'000'000;
constexpr std::uint32_t kMaxCount = 1'000'000;
constexpr std::size_t kMaxText = 16 * 1024 * 1024;
constexpr std::size_t kMaxStack = 1'000'000;

[[nodiscard]] std::optional<std::size_t> findRecordField(const Record &record,
                                                         const FieldName &field) {
  const auto find = [](const auto &map, std::uint32_t key) -> std::optional<std::size_t> {
    const auto entry = map.find(key);
    return entry == map.end() ? std::nullopt : std::optional<std::size_t>{entry->second};
  };
  auto index = find(record.exact, field.exact);
  if (!index) {
    index = find(record.keys, field.key);
  }
  if (index) {
    return index;
  }
  for (const std::uint32_t stem : field.stems) {
    const auto candidate = find(record.stems, stem);
    if (candidate) {
      if (index || *candidate == std::numeric_limits<std::size_t>::max()) {
        return std::numeric_limits<std::size_t>::max();
      }
      index = candidate;
    }
  }
  return index;
}

[[nodiscard]] std::string showValue(const Value &value) {
  switch (value.kind) {
  case ValueKind::Empty:
    return "порожнє";
  case ValueKind::Bool:
    return value.flag ? "так" : "ні";
  case ValueKind::Number:
    return showNumber(value.number);
  case ValueKind::Whole:
    return value.text;
  case ValueKind::String:
    return value.text;
  case ValueKind::List: {
    std::string text = "[";
    if (value.list) {
      for (std::size_t index = 0; index < value.list->size(); ++index) {
        if (index != 0) {
          text += ", ";
        }
        text += showValue((*value.list)[index]);
      }
    }
    text += "]";
    return text;
  }
  case ValueKind::Record: {
    std::string text = "запис";
    if (value.record && !value.record->names.empty()) {
      text += " з ";
      for (std::size_t index = 0; index < value.record->names.size(); ++index) {
        if (index != 0) {
          text += index + 1 == value.record->names.size() ? " та " : ", ";
        }
        text += value.record->names[index].spelling + " ";
        const Value &field = value.record->values[index];
        if (field.kind == ValueKind::String && field.text.find("»") == std::string::npos &&
            field.text.find('\n') == std::string::npos) {
          text += "«" + field.text + "»";
        } else if (field.kind == ValueKind::String) {
          text += '"';
          for (const char character : field.text) {
            if (character == '\\' || character == '"') {
              text += '\\';
              text += character;
            } else if (character == '\n') {
              text += "\\n";
            } else {
              text += character;
            }
          }
          text += '"';
        } else if (field.kind == ValueKind::Record) {
          text += "(" + showValue(field) + ")";
        } else {
          text += showValue(field);
        }
      }
    }
    return text;
  }
  case ValueKind::Map: {
    std::string text = "словник";
    if (value.map && !value.map->keys.empty()) {
      text += " з ";
      for (std::size_t index = 0; index < value.map->keys.size(); ++index) {
        if (index != 0) {
          text += index + 1 == value.map->keys.size() ? " та " : ", ";
        }
        const Value &key = value.map->keys[index];
        if (key.kind == ValueKind::String && key.text.find("»") == std::string::npos &&
            key.text.find('\n') == std::string::npos) {
          text += "«" + key.text + "»";
        } else {
          text += showValue(key);
        }
        text += " ";
        const Value &item = value.map->values[index];
        if (item.kind == ValueKind::String && item.text.find("»") == std::string::npos &&
            item.text.find('\n') == std::string::npos) {
          text += "«" + item.text + "»";
        } else if (item.kind == ValueKind::Record || item.kind == ValueKind::Map) {
          text += "(" + showValue(item) + ")";
        } else {
          text += showValue(item);
        }
      }
    }
    return text;
  }
  }
  return "порожнє";
}

#ifdef NGL_USE_GMP
[[nodiscard]] bool sameInteger(const Value &left, const Value &right);
#endif

[[nodiscard]] bool sameValue(const Value &left, const Value &right) {
  if (left.kind != right.kind) {
#ifdef NGL_USE_GMP
    if (left.kind == ValueKind::Whole || right.kind == ValueKind::Whole) {
      return sameInteger(left, right);
    }
#endif
    return false;
  }
  switch (left.kind) {
  case ValueKind::Empty:
    return true;
  case ValueKind::Bool:
    return left.flag == right.flag;
  case ValueKind::Number:
    return left.number == right.number;
  case ValueKind::Whole:
    return left.text == right.text;
  case ValueKind::String:
    return left.text == right.text;
  case ValueKind::List: {
    if (!left.list || !right.list) {
      return left.list == right.list;
    }
    if (left.list->size() != right.list->size()) {
      return false;
    }
    for (std::size_t index = 0; index < left.list->size(); ++index) {
      if (!sameValue((*left.list)[index], (*right.list)[index])) {
        return false;
      }
    }
    return true;
  }
  case ValueKind::Record: {
    if (!left.record || !right.record) {
      return left.record == right.record;
    }
    if (left.record->names.size() != right.record->names.size()) {
      return false;
    }
    std::vector<bool> matched(right.record->names.size(), false);
    for (std::size_t index = 0; index < left.record->names.size(); ++index) {
      const FieldName &field = left.record->names[index];
      const auto other = findRecordField(*right.record, field);
      if (!other || *other == std::numeric_limits<std::size_t>::max() || matched[*other] ||
          !sameValue(left.record->values[index], right.record->values[*other])) {
        return false;
      }
      matched[*other] = true;
    }
    return true;
  }
  case ValueKind::Map: {
    if (!left.map || !right.map) {
      return left.map == right.map;
    }
    if (left.map->keys.size() != right.map->keys.size()) {
      return false;
    }
    std::vector<bool> matched(right.map->keys.size(), false);
    for (std::size_t index = 0; index < left.map->keys.size(); ++index) {
      bool found = false;
      for (std::size_t other = 0; other < right.map->keys.size(); ++other) {
        if (!matched[other] && sameValue(left.map->keys[index], right.map->keys[other]) &&
            sameValue(left.map->values[index], right.map->values[other])) {
          matched[other] = true;
          found = true;
          break;
        }
      }
      if (!found) {
        return false;
      }
    }
    return true;
  }
  }
  return false;
}

[[nodiscard]] bool truthy(const Value &value) {
  switch (value.kind) {
  case ValueKind::Empty:
    return false;
  case ValueKind::Bool:
    return value.flag;
  case ValueKind::Number:
    return std::isfinite(value.number) && value.number != 0;
  case ValueKind::Whole:
    return value.text != "0";
  case ValueKind::String:
    return !value.text.empty();
  case ValueKind::List:
    return value.list && !value.list->empty();
  case ValueKind::Record:
    return value.record && !value.record->names.empty();
  case ValueKind::Map:
    return value.map && !value.map->keys.empty();
  }
  return false;
}

struct SchoolAnswer {
  bool known = false;
  bool ok = false;
  double number = 0;
  bool wide = false;
  std::string digits;
  std::string error;
};

[[nodiscard]] SchoolAnswer schoolFail(std::string error) {
  SchoolAnswer answer;
  answer.known = true;
  answer.error = std::move(error);
  return answer;
}

[[nodiscard]] SchoolAnswer schoolReady(double number) {
  if (!std::isfinite(number)) {
    return schoolFail("Результат не є скінченним числом.");
  }
  SchoolAnswer answer;
  answer.known = true;
  answer.ok = true;
  answer.number = number;
  return answer;
}

[[nodiscard]] SchoolAnswer schoolWhole(unsigned long long number) {
#ifdef NGL_USE_GMP
  if (number >= 1000000000000000ULL) {
    SchoolAnswer answer;
    answer.known = true;
    answer.ok = true;
    answer.wide = true;
    answer.digits = std::to_string(number);
    return answer;
  }
#endif
  return schoolReady(static_cast<double>(number));
}

#ifdef NGL_USE_GMP
struct Mpz {
  mpz_t value;
  Mpz() { mpz_init(value); }
  ~Mpz() { mpz_clear(value); }
  Mpz(const Mpz &) = delete;
  Mpz &operator=(const Mpz &) = delete;
};

struct ExactValue {
  bool ok = false;
  bool whole = false;
  double number = 0;
  std::string digits;
  std::string error;
};

constexpr std::size_t kExactDigitCap = 200000;
constexpr long long kOrdinaryLimit = 9007199254740992LL;
constexpr long long kPrintedLimit = 1000000000000000LL;

[[nodiscard]] bool parseExact(const Value &value, mpz_t out, std::string &error) {
  if (value.kind == ValueKind::Whole) {
    if (mpz_set_str(out, value.text.c_str(), 10) != 0) {
      error = "Внутрішня помилка виконання.";
      return false;
    }
    return true;
  }
  if (value.kind != ValueKind::Number || !std::isfinite(value.number) ||
      value.number != std::trunc(value.number) || std::abs(value.number) > kOrdinaryLimit) {
    error = "Очікувалося ціле число.";
    return false;
  }
  mpz_set_si(out, static_cast<long>(value.number));
  return true;
}

[[nodiscard]] ExactValue publishExact(mpz_srcptr value) {
  if (mpz_sizeinbase(value, 10) > kExactDigitCap) {
    ExactValue result;
    result.error = "Результат має надто багато цифр.";
    return result;
  }
  if (mpz_fits_slong_p(value)) {
    const long small = mpz_get_si(value);
    if (std::llabs(static_cast<long long>(small)) < kPrintedLimit) {
      ExactValue result;
      result.ok = true;
      result.number = static_cast<double>(small);
      return result;
    }
  }
  ExactValue result;
  result.ok = true;
  result.whole = true;
  const std::size_t count = mpz_sizeinbase(value, 10) + 2;
  result.digits.assign(count, '\0');
  mpz_get_str(result.digits.data(), 10, value);
  result.digits.resize(std::strlen(result.digits.c_str()));
  return result;
}

[[nodiscard]] SchoolAnswer fromExact(const ExactValue &value) {
  if (!value.ok) {
    return schoolFail(value.error.empty() ? "Результат має надто багато цифр." : value.error);
  }
  if (value.whole) {
    SchoolAnswer answer;
    answer.known = true;
    answer.ok = true;
    answer.wide = true;
    answer.digits = value.digits;
    return answer;
  }
  return schoolReady(value.number);
}

[[nodiscard]] bool sameInteger(const Value &left, const Value &right) {
  const Value &whole = left.kind == ValueKind::Whole ? left : right;
  const Value &other = left.kind == ValueKind::Whole ? right : left;
  if (whole.kind != ValueKind::Whole) {
    return false;
  }
  if (other.kind == ValueKind::Whole) {
    return whole.text == other.text;
  }
  if (other.kind != ValueKind::Number || !std::isfinite(other.number) ||
      other.number != std::trunc(other.number) || std::abs(other.number) > kOrdinaryLimit) {
    return false;
  }
  Mpz wide;
  Mpz narrow;
  if (mpz_set_str(wide.value, whole.text.c_str(), 10) != 0) {
    return false;
  }
  mpz_set_si(narrow.value, static_cast<long>(other.number));
  return mpz_cmp(wide.value, narrow.value) == 0;
}
#endif

[[nodiscard]] double tidyAt(double value, double scale) {
  if (!std::isfinite(value) || !std::isfinite(scale) || scale == 0.0) {
    return value;
  }
  const double scaled = value * scale;
  if (!std::isfinite(scaled)) {
    return value;
  }
  return std::round(scaled) / scale;
}

[[nodiscard]] double tidy(double value) { return tidyAt(value, 1e12); }

[[nodiscard]] double tidyDegrees(double value) { return tidyAt(value, 1e8); }

[[nodiscard]] double wrapDegrees(double degrees) {
  double wrapped = std::fmod(degrees, 360.0);
  if (wrapped < 0.0) {
    wrapped += 360.0;
  }
  if (wrapped == 360.0) {
    wrapped = 0.0;
  }
  return wrapped;
}

[[nodiscard]] bool requireReal(const Value &value, double &number, std::string &error) {
#ifdef NGL_USE_GMP
  if (value.kind == ValueKind::Whole) {
    Mpz wide;
    if (mpz_set_str(wide.value, value.text.c_str(), 10) != 0) {
      error = "Внутрішня помилка виконання.";
      return false;
    }
    if (mpz_fits_slong_p(wide.value) == 0) {
      error = "Число завелике для цієї дії.";
      return false;
    }
    const long small = mpz_get_si(wide.value);
    if (std::llabs(static_cast<long long>(small)) > kOrdinaryLimit) {
      error = "Число завелике для цієї дії.";
      return false;
    }
    number = static_cast<double>(small);
    return true;
  }
#endif
  if (value.kind != ValueKind::Number || !std::isfinite(value.number)) {
    error = "Очікувалося число, а є «" + typeName(value.kind) + "».";
    return false;
  }
  number = value.number;
  return true;
}

[[nodiscard]] bool requireWhole(const Value &value, long long &number, const std::string &message,
                                std::string &error) {
  double raw = 0;
  if (!requireReal(value, raw, error)) {
    return false;
  }
  constexpr double limit = 9007199254740992.0;
  if (raw != std::trunc(raw) || std::abs(raw) > limit) {
    error = message;
    return false;
  }
  number = static_cast<long long>(raw);
  return true;
}

[[nodiscard]] unsigned long long magnitudeOf(long long number) {
  return static_cast<unsigned long long>(number < 0 ? -number : number);
}

template <typename Compute>
[[nodiscard]] SchoolAnswer withReal(const std::vector<Value> &args, Compute compute) {
  if (args.size() != 1) {
    return schoolFail("Хибна кількість аргументів математичної дії.");
  }
  double number = 0;
  std::string error;
  if (!requireReal(args[0], number, error)) {
    return schoolFail(std::move(error));
  }
  return compute(number);
}

template <typename Compute>
[[nodiscard]] SchoolAnswer withPair(const std::vector<Value> &args, Compute compute) {
  if (args.size() != 2) {
    return schoolFail("Хибна кількість аргументів математичної дії.");
  }
  double first = 0;
  double second = 0;
  std::string error;
  if (!requireReal(args[0], first, error) || !requireReal(args[1], second, error)) {
    return schoolFail(std::move(error));
  }
  return compute(first, second);
}

[[nodiscard]] SchoolAnswer factorialOf(double raw, const char *domain, const char *huge) {
  constexpr double limit = 9007199254740992.0;
  if (raw != std::trunc(raw) || std::abs(raw) > limit || raw < 0.0) {
    return schoolFail(domain);
  }
#ifdef NGL_USE_GMP
  if (raw > 10000.0) {
    return schoolFail(huge);
  }
  Mpz result;
  mpz_fac_ui(result.value, static_cast<unsigned long>(raw));
  return fromExact(publishExact(result.value));
#else
  (void)huge;
  if (raw > 18.0) {
    return schoolFail(domain);
  }
  unsigned long long result = 1;
  const long long number = static_cast<long long>(raw);
  for (long long step = 2; step <= number; ++step) {
    result *= static_cast<unsigned long long>(step);
  }
  return schoolWhole(result);
#endif
}

#ifndef NGL_USE_GMP
[[nodiscard]] bool countWays(unsigned long long total, unsigned long long pick, bool arrangements,
                             unsigned long long &out, std::string &error) {
  if (pick > total) {
    error = "Друге число не може бути більшим за перше.";
    return false;
  }
  constexpr unsigned long long exactLimit = 1000000000000000ULL;
  unsigned long long result = 1;
  if (arrangements) {
    for (unsigned long long step = 0; step < pick; ++step) {
      const unsigned long long factor = total - step;
      if (factor != 0 && result > std::numeric_limits<unsigned long long>::max() / factor) {
        error = "Результат не вміщується в точне ціле число.";
        return false;
      }
      result *= factor;
    }
  } else {
    const unsigned long long choose = pick > total - pick ? total - pick : pick;
    for (unsigned long long step = 1; step <= choose; ++step) {
      unsigned long long numerator = total - choose + step;
      unsigned long long divisor = step;
      const unsigned long long first = std::gcd(numerator, divisor);
      numerator /= first;
      divisor /= first;
      const unsigned long long second = std::gcd(result, divisor);
      result /= second;
      divisor /= second;
      if (divisor != 1 ||
          (numerator != 0 && result > std::numeric_limits<unsigned long long>::max() / numerator)) {
        error = "Результат не вміщується в точне ціле число.";
        return false;
      }
      result *= numerator;
    }
  }
  if (result >= exactLimit) {
    error = "Результат не вміщується в точне ціле число.";
    return false;
  }
  out = result;
  return true;
}
#endif

#ifdef NGL_USE_GMP
[[nodiscard]] SchoolAnswer waysExact(long long total, long long pick, bool arrangements) {
  if (pick > total) {
    return schoolFail("Друге число не може бути більшим за перше.");
  }
  const long long steps = arrangements ? pick : pick > total - pick ? total - pick : pick;
  if (steps > 100000) {
    return schoolFail("Забагато множників для точного обчислення.");
  }
  Mpz result;
  mpz_set_ui(result.value, 1);
  if (arrangements) {
    for (long long step = 0; step < pick; ++step) {
      mpz_mul_ui(result.value, result.value, static_cast<unsigned long>(total - step));
      if (mpz_sizeinbase(result.value, 10) > kExactDigitCap) {
        return schoolFail("Результат має надто багато цифр.");
      }
    }
  } else {
    for (long long step = 1; step <= steps; ++step) {
      mpz_mul_ui(result.value, result.value, static_cast<unsigned long>(total - steps + step));
      mpz_divexact_ui(result.value, result.value, static_cast<unsigned long>(step));
      if (mpz_sizeinbase(result.value, 10) > kExactDigitCap) {
        return schoolFail("Результат має надто багато цифр.");
      }
    }
  }
  return fromExact(publishExact(result.value));
}

[[nodiscard]] SchoolAnswer lcmExact(long long first, long long second) {
  Mpz left;
  Mpz right;
  Mpz result;
  mpz_set_si(left.value, static_cast<long>(first));
  mpz_set_si(right.value, static_cast<long>(second));
  mpz_lcm(result.value, left.value, right.value);
  return fromExact(publishExact(result.value));
}
#endif

[[nodiscard]] SchoolAnswer inverseDegrees(double ratio) {
  if (std::abs(ratio) > 1.0) {
    if (std::abs(ratio) - 1.0 > 1e-12) {
      return {};
    }
    ratio = ratio < 0.0 ? -1.0 : 1.0;
  }
  return schoolReady(tidy(ratio));
}

[[nodiscard]] SchoolAnswer schoolMath(std::uint32_t id, const std::vector<Value> &args) {
  if (id < static_cast<std::uint32_t>(NativeId::E) ||
      id > static_cast<std::uint32_t>(NativeId::Percent)) {
    return {};
  }
  constexpr const char *arity = "Хибна кількість аргументів математичної дії.";
  switch (static_cast<NativeId>(id)) {
  case NativeId::E:
    if (!args.empty()) {
      return schoolFail(arity);
    }
    return schoolReady(std::numbers::e);
  case NativeId::Sin:
  case NativeId::Cos:
  case NativeId::Tan:
  case NativeId::Cot:
    return withReal(args, [id](double degrees) {
      const double wrapped = wrapDegrees(degrees);
      if (!std::isfinite(wrapped)) {
        return schoolFail("Результат не є скінченним числом.");
      }
      const double radians = wrapped * std::numbers::pi / 180.0;
      const double sine = std::sin(radians);
      const double cosine = std::cos(radians);
      const auto kind = static_cast<NativeId>(id);
      if (kind == NativeId::Sin) {
        return schoolReady(tidy(sine));
      }
      if (kind == NativeId::Cos) {
        return schoolReady(tidy(cosine));
      }
      if (kind == NativeId::Tan) {
        if (std::abs(cosine) <= 1e-12) {
          return schoolFail("Тангенс не визначений для цього кута.");
        }
        return schoolReady(tidy(sine / cosine));
      }
      if (std::abs(sine) <= 1e-12) {
        return schoolFail("Котангенс не визначений для цього кута.");
      }
      return schoolReady(tidy(cosine / sine));
    });
  case NativeId::Asin:
    return withReal(args, [](double number) {
      const SchoolAnswer clipped = inverseDegrees(number);
      if (!clipped.known) {
        return schoolFail("Арксинус визначений для чисел від -1 до 1.");
      }
      return schoolReady(tidyDegrees(std::asin(clipped.number) * 180.0 / std::numbers::pi));
    });
  case NativeId::Acos:
    return withReal(args, [](double number) {
      const SchoolAnswer clipped = inverseDegrees(number);
      if (!clipped.known) {
        return schoolFail("Арккосинус визначений для чисел від -1 до 1.");
      }
      return schoolReady(tidyDegrees(std::acos(clipped.number) * 180.0 / std::numbers::pi));
    });
  case NativeId::Atan:
    return withReal(args, [](double number) {
      return schoolReady(tidyDegrees(std::atan(number) * 180.0 / std::numbers::pi));
    });
  case NativeId::Acot:
    return withReal(args, [](double number) {
      if (std::abs(number) <= 1e-12) {
        return schoolReady(90.0);
      }
      double degrees = std::atan(1.0 / number) * 180.0 / std::numbers::pi;
      if (number < 0.0) {
        degrees += 180.0;
      }
      return schoolReady(tidyDegrees(degrees));
    });
  case NativeId::Radians:
    return withReal(
      args, [](double degrees) { return schoolReady(tidy(degrees * std::numbers::pi / 180.0)); });
  case NativeId::Degrees:
    return withReal(args, [](double radians) {
      return schoolReady(tidyDegrees(radians * 180.0 / std::numbers::pi));
    });
  case NativeId::Exp:
    return withReal(args, [](double number) { return schoolReady(tidy(std::exp(number))); });
  case NativeId::Ln:
    return withReal(args, [](double number) {
      if (number <= 0.0) {
        return schoolFail("Натуральний логарифм визначений лише для додатного числа.");
      }
      return schoolReady(tidy(std::log(number)));
    });
  case NativeId::Log10:
    return withReal(args, [](double number) {
      if (number <= 0.0) {
        return schoolFail("Десятковий логарифм визначений лише для додатного числа.");
      }
      return schoolReady(tidy(std::log10(number)));
    });
  case NativeId::Log:
    return withPair(args, [](double value, double base) {
      if (value <= 0.0) {
        return schoolFail("Логарифм визначений лише для додатного числа.");
      }
      if (base <= 0.0 || base == 1.0) {
        return schoolFail("Основа логарифма має бути додатною і не дорівнювати 1.");
      }
      return schoolReady(tidy(std::log(value) / std::log(base)));
    });
  case NativeId::Root: {
    if (args.size() != 2) {
      return schoolFail(arity);
    }
    double value = 0;
    long long degree = 0;
    std::string error;
    if (!requireReal(args[0], value, error)) {
      return schoolFail(std::move(error));
    }
    if (!requireWhole(args[1], degree, "Степінь кореня має бути цілим додатним числом.", error)) {
      return schoolFail(std::move(error));
    }
    if (degree < 1) {
      return schoolFail("Степінь кореня має бути цілим додатним числом.");
    }
    if (value < 0.0 && degree % 2 == 0) {
      return schoolFail("Корінь парного степеня визначений лише для невід'ємного числа.");
    }
    const double magnitude = std::pow(std::abs(value), 1.0 / static_cast<double>(degree));
    return schoolReady(tidy(value < 0.0 ? -magnitude : magnitude));
  }
  case NativeId::Gcd:
    if (args.size() != 2) {
      return schoolFail(arity);
    }
    {
      long long first = 0;
      long long second = 0;
      std::string error;
      if (!requireWhole(args[0], first, "НСД потребує два цілі числа.", error) ||
          !requireWhole(args[1], second, "НСД потребує два цілі числа.", error)) {
        return schoolFail(std::move(error));
      }
      const unsigned long long left = magnitudeOf(first);
      const unsigned long long right = magnitudeOf(second);
      if (left == 0 && right == 0) {
        return schoolFail("НСД не визначений для пари нулів.");
      }
      return schoolWhole(std::gcd(left, right));
    }
  case NativeId::Lcm:
    if (args.size() != 2) {
      return schoolFail(arity);
    }
    {
      long long first = 0;
      long long second = 0;
      std::string error;
      if (!requireWhole(args[0], first, "НСК потребує два цілі числа.", error) ||
          !requireWhole(args[1], second, "НСК потребує два цілі числа.", error)) {
        return schoolFail(std::move(error));
      }
      const unsigned long long left = magnitudeOf(first);
      const unsigned long long right = magnitudeOf(second);
      if (left == 0 || right == 0) {
        return schoolFail("НСК не визначене, коли один з аргументів нуль.");
      }
#ifdef NGL_USE_GMP
      return lcmExact(first, second);
#else
      const unsigned long long divisor = std::gcd(left, right);
      const unsigned long long reduced = left / divisor;
      constexpr unsigned long long exactLimit = 1000000000000000ULL;
      if (reduced != 0 && right > std::numeric_limits<unsigned long long>::max() / reduced) {
        return schoolFail("Результат не вміщується в точне ціле число.");
      }
      const unsigned long long value = reduced * right;
      if (value >= exactLimit) {
        return schoolFail("Результат не вміщується в точне ціле число.");
      }
      return schoolWhole(value);
#endif
    }
  case NativeId::Factorial:
    return withReal(args, [](double number) {
      return factorialOf(number, "Факторіал визначений для цілого невід'ємного числа.",
                         "Факторіал цього числа занадто великий для обчислення.");
    });
  case NativeId::Permutations:
    return withReal(args, [](double number) {
      return factorialOf(number, "Перестановки визначені для цілого невід'ємного числа.",
                         "Перестановки цього числа занадто великі для обчислення.");
    });
  case NativeId::Combinations:
  case NativeId::Arrangements: {
    if (args.size() != 2) {
      return schoolFail(arity);
    }
    const bool arrangements = static_cast<NativeId>(id) == NativeId::Arrangements;
    const char *message = arrangements ? "Розміщення потребують два цілі невід'ємні числа."
                                       : "Комбінації потребують два цілі невід'ємні числа.";
    long long first = 0;
    long long second = 0;
    std::string error;
    if (!requireWhole(args[0], first, message, error) ||
        !requireWhole(args[1], second, message, error)) {
      return schoolFail(std::move(error));
    }
    if (first < 0 || second < 0) {
      return schoolFail(message);
    }
#ifdef NGL_USE_GMP
    return waysExact(first, second, arrangements);
#else
    unsigned long long ways = 0;
    if (!countWays(static_cast<unsigned long long>(first), static_cast<unsigned long long>(second),
                   arrangements, ways, error)) {
      return schoolFail(std::move(error));
    }
    return schoolWhole(ways);
#endif
  }
  case NativeId::Sign:
    return withReal(args, [](double number) {
      const double sign = number < 0.0 ? -1.0 : number > 0.0 ? 1.0 : 0.0;
      return schoolReady(sign);
    });
  case NativeId::Hypot:
    return withPair(args, [](double first, double second) {
      return schoolReady(tidy(std::hypot(first, second)));
    });
  case NativeId::Mean: {
    if (args.size() != 1) {
      return schoolFail(arity);
    }
    if (args[0].kind != ValueKind::List || args[0].list == nullptr) {
      return schoolFail("Середнє визначене для списку чисел.");
    }
    if (args[0].list->empty()) {
      return schoolFail("Середнє визначене для непорожнього списку чисел.");
    }
    double sum = 0;
    for (const Value &item : *args[0].list) {
      double number = 0;
      std::string error;
      if (!requireReal(item, number, error)) {
        if (item.kind == ValueKind::Whole) {
          return schoolFail(std::move(error));
        }
        return schoolFail("Середнє визначене для списку чисел.");
      }
      sum += number;
    }
    return schoolReady(tidy(sum / static_cast<double>(args[0].list->size())));
  }
  case NativeId::Percent:
    return withPair(args, [](double number, double percent) {
      return schoolReady(tidy(number * percent / 100.0));
    });
  default:
    return schoolFail("Внутрішня помилка виконання.");
  }
}

struct Frame {
  const Chunk *chunk = nullptr;
  std::size_t ip = 0;
  std::vector<Value> locals;
  std::vector<bool> localInitialized;
  std::string name = "основний";
  int callLine = 1;
  int callColumn = 1;
  std::uint32_t callFile = 0;
};

[[nodiscard]] bool prepareFrameLocals(Frame &frame, const CompiledFunction &function,
                                      std::uint32_t reserved) {
  if (function.arity < 0 || function.localCount > kMaxFrameLocals) {
    return false;
  }
  const auto arity = static_cast<std::uint32_t>(function.arity);
  if (arity > kMaxFrameLocals || reserved > kMaxFrameLocals - arity ||
      function.localCount < arity + reserved) {
    return false;
  }
  frame.locals.assign(function.localCount, Value{});
  frame.localInitialized.assign(function.localCount, false);
  return true;
}

class Machine {
public:
  Machine(const CompiledProgram &program, std::vector<Value> &globals, std::ostream &output,
          std::istream *input, const std::atomic<bool> *stop,
          const DebugOptions *debugOptions = nullptr, DebugCallback debugCallback = {},
          Drawing *drawing = nullptr, const std::vector<bool> *initialized = nullptr)
      : program_(program), globals_(globals), output_(output),
        input_(input != nullptr ? input : &std::cin), stop_(stop), debugOptions_(debugOptions),
        debugCallback_(std::move(debugCallback)), globalInitialized_(globals.size(), false),
        drawing_(drawing) {
    if (initialized != nullptr) {
      const std::size_t count = std::min(initialized->size(), globalInitialized_.size());
      for (std::size_t index = 0; index < count; ++index) {
        globalInitialized_[index] = (*initialized)[index];
      }
    }
    firstPausePending_ = debugOptions_ != nullptr && debugOptions_->stopOnStart;
  }

  void storeInitialized(std::vector<bool> *initialized) const {
    if (initialized != nullptr) {
      *initialized = globalInitialized_;
    }
  }

  ExecResult run() {
    Frame main;
    main.chunk = &program_.main;
    main.localInitialized.assign(main.chunk->localNames.size(), false);
    frames_.push_back(std::move(main));
    drive(0);
    return result_;
  }

  void drive(std::size_t floor) {
    while (result_.status == RunStatus::Ok && frames_.size() > floor) {
      if (stop_ != nullptr && stop_->load(std::memory_order_relaxed)) {
        result_.status = RunStatus::Stopped;
        break;
      }
      Frame &frame = frames_.back();
      if (frame.ip >= frame.chunk->code.size()) {
        frames_.pop_back();
        if (!frames_.empty()) {
          push(Value{});
        }
        continue;
      }
      const Instruction instruction = frame.chunk->code[frame.ip];
      if (stackOverflow_ || textOverflow_ || drawingOverflow_) {
        fail(instruction, drawingOverflow_ ? "Малюнок завеликий."
                                           : stackOverflow_ ? "Завеликий стек обчислень."
                                                            : "Текст завеликий для цієї дії.");
        return;
      }
      if (debugOptions_ != nullptr && debugCallback_) {
        if (maybePause(instruction, frame)) {
          continue;
        }
      }
      ++frame.ip;
      const Chunk *chunk = frame.chunk;
      execute(instruction, *chunk);
      if (result_.status == RunStatus::Ok &&
          (stackOverflow_ || textOverflow_ || drawingOverflow_)) {
        fail(instruction, drawingOverflow_ ? "Малюнок завеликий."
                                           : stackOverflow_ ? "Завеликий стек обчислень."
                                                            : "Текст завеликий для цієї дії.");
        return;
      }
    }
  }

private:
  const CompiledProgram &program_;
  std::vector<Value> &globals_;
  std::ostream &output_;
  std::istream *input_ = nullptr;
  const std::atomic<bool> *stop_ = nullptr;
  const DebugOptions *debugOptions_ = nullptr;
  DebugCallback debugCallback_;
  std::vector<bool> globalInitialized_;
  Drawing *drawing_ = nullptr;
  bool stackOverflow_ = false;
  bool textOverflow_ = false;
  bool drawingOverflow_ = false;
  double canvasWidth_ = Drawing::defaultWidth;
  double canvasHeight_ = Drawing::defaultHeight;
  double penX_ = Drawing::defaultWidth / 2.0;
  double penY_ = Drawing::defaultHeight / 2.0;
  double heading_ = 0;
  bool penDown_ = true;
  std::uint32_t penColor_ = 0;
  double penWidth_ = 2;
  enum class StepMode { Continue, Sentence, Into };
  StepMode stepMode_ = StepMode::Continue;
  int stepLine_ = 0;
  std::size_t stepDepth_ = 0;
  bool firstPausePending_ = false;
  int suppressedLine_ = 0;
  std::size_t suppressedDepth_ = 0;
  bool suppressBreakpoint_ = false;
  std::vector<Frame> frames_;
  std::vector<Value> stack_;
  ExecResult result_;
  std::mt19937 random_{std::random_device{}()};

  void fail(const Instruction &instruction, const std::string &message) {
    if (result_.status != RunStatus::Ok) {
      return;
    }
    result_.status = RunStatus::Error;
    Diagnostic diagnostic{message, instruction.line, instruction.column, instruction.span};
    if (instruction.file < program_.files.size()) {
      diagnostic.path = program_.files[instruction.file];
    }
    for (std::size_t index = frames_.size(); index-- > 1;) {
      CallFrame call;
      call.name = frames_[index - 1].name;
      call.line = frames_[index].callLine;
      call.column = frames_[index].callColumn;
      if (frames_[index].callFile < program_.files.size()) {
        call.path = program_.files[frames_[index].callFile];
      }
      diagnostic.calls.push_back(std::move(call));
    }
    result_.diagnostics.push_back(std::move(diagnostic));
  }

  void rememberCall(Frame &frame, const Instruction &instruction) {
    frame.callLine = instruction.line;
    frame.callColumn = instruction.column;
    frame.callFile = instruction.file;
  }

  Value pop(const Instruction &instruction) {
    if (result_.status != RunStatus::Ok) {
      return {};
    }
    if (stack_.empty()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return {};
    }
    Value value = std::move(stack_.back());
    stack_.pop_back();
    return value;
  }

  void push(Value value) {
    if (stack_.size() >= kMaxStack) {
      stackOverflow_ = true;
      return;
    }
    if (value.kind == ValueKind::String && value.text.size() > kMaxText) {
      textOverflow_ = true;
      return;
    }
    stack_.push_back(std::move(value));
  }

  [[nodiscard]] DebugSnapshot snapshot(const Instruction &instruction) const {
    DebugSnapshot snapshot;
    snapshot.line = instruction.line;
    snapshot.column = instruction.column;
    if (instruction.file < program_.files.size()) {
      snapshot.path = program_.files[instruction.file];
    }
    for (std::size_t index = 0; index < globals_.size(); ++index) {
      if (index >= program_.globalNames.size()) {
        break;
      }
      if (!globalInitialized_[index]) {
        continue;
      }
      const std::string &globalName = program_.globalNames[index];
      if (globalName.empty() || globalName.front() == '$') {
        continue;
      }
      snapshot.globals.push_back(
        {globalName, typeName(globals_[index].kind), showValue(globals_[index])});
    }
    for (const Frame &frame : frames_) {
      DebugFrame debugFrame;
      debugFrame.name = frame.name;
      debugFrame.line = frame.chunk == &program_.main ? instruction.line : 1;
      debugFrame.callLine = frame.callLine;
      const std::size_t count = std::min(frame.locals.size(), frame.chunk->localNames.size());
      for (std::size_t index = 0; index < count; ++index) {
        if (index < frame.localInitialized.size() && !frame.localInitialized[index]) {
          continue;
        }
        debugFrame.locals.push_back({frame.chunk->localNames[index],
                                     typeName(frame.locals[index].kind),
                                     showValue(frame.locals[index])});
      }
      snapshot.stack.push_back(std::move(debugFrame));
    }
    if (!snapshot.stack.empty()) {
      snapshot.stack.back().line = instruction.line;
    }
    return snapshot;
  }

  [[nodiscard]] bool maybePause(const Instruction &instruction, const Frame &) {
    if (suppressBreakpoint_ &&
        (instruction.line != suppressedLine_ || frames_.size() != suppressedDepth_)) {
      suppressBreakpoint_ = false;
    }
    if (firstPausePending_) {
      firstPausePending_ = false;
      const DebugCommand command = debugCallback_(snapshot(instruction));
      if (command == DebugCommand::Stop) {
        result_.status = RunStatus::Stopped;
        return true;
      }
      if (command == DebugCommand::StepSentence) {
        stepMode_ = StepMode::Sentence;
        stepLine_ = instruction.line;
        stepDepth_ = frames_.size();
      } else if (command == DebugCommand::StepInto) {
        stepMode_ = StepMode::Into;
        stepLine_ = instruction.line;
        stepDepth_ = frames_.size();
      } else {
        stepMode_ = StepMode::Continue;
      }
      return false;
    }

    bool breakpoint = false;
    if (!suppressBreakpoint_) {
      for (const int line : debugOptions_->breakpoints) {
        if (line == instruction.line) {
          breakpoint = true;
          break;
        }
      }
    }
    const bool changedLine = stepMode_ == StepMode::Sentence
                               ? instruction.line != stepLine_ && frames_.size() == stepDepth_
                               : stepMode_ == StepMode::Into &&
                                   (instruction.line != stepLine_ || frames_.size() != stepDepth_);
    if (!breakpoint && !changedLine) {
      return false;
    }
    suppressBreakpoint_ = breakpoint;
    suppressedLine_ = instruction.line;
    suppressedDepth_ = frames_.size();
    const DebugCommand command = debugCallback_(snapshot(instruction));
    if (command == DebugCommand::Stop) {
      result_.status = RunStatus::Stopped;
      return true;
    }
    if (command == DebugCommand::StepSentence) {
      stepMode_ = StepMode::Sentence;
      stepLine_ = instruction.line;
      stepDepth_ = frames_.size();
    } else if (command == DebugCommand::StepInto) {
      stepMode_ = StepMode::Into;
      stepLine_ = instruction.line;
      stepDepth_ = frames_.size();
    } else {
      stepMode_ = StepMode::Continue;
    }
    return false;
  }

#ifdef NGL_USE_GMP
  void pushPublished(const Instruction &instruction, mpz_srcptr value) {
    const ExactValue published = publishExact(value);
    if (!published.ok) {
      fail(instruction, published.error);
      return;
    }
    Value result;
    if (published.whole) {
      result.kind = ValueKind::Whole;
      result.text = published.digits;
    } else {
      result.kind = ValueKind::Number;
      result.number = published.number;
    }
    push(std::move(result));
  }

  [[nodiscard]] bool readExact(const Instruction &instruction, const Value &value, mpz_t out) {
    std::string error;
    if (!parseExact(value, out, error)) {
      fail(instruction, error);
      return false;
    }
    return true;
  }

  void exactArithmetic(const Instruction &instruction, const Value &left, const Value &right) {
    Mpz lhs;
    Mpz rhs;
    Mpz result;
    if (!readExact(instruction, left, lhs.value) || !readExact(instruction, right, rhs.value)) {
      return;
    }
    switch (instruction.op) {
    case Op::Sub:
      mpz_sub(result.value, lhs.value, rhs.value);
      pushPublished(instruction, result.value);
      return;
    case Op::Mul:
      mpz_mul(result.value, lhs.value, rhs.value);
      pushPublished(instruction, result.value);
      return;
    case Op::Rem:
      if (mpz_sgn(rhs.value) == 0) {
        fail(instruction, "Остача від ділення на нуль.");
        return;
      }
      mpz_tdiv_r(result.value, lhs.value, rhs.value);
      pushPublished(instruction, result.value);
      return;
    case Op::Div:
      if (mpz_sgn(rhs.value) == 0) {
        fail(instruction, "Ділення на нуль.");
        return;
      }
      if (mpz_divisible_p(lhs.value, rhs.value) != 0) {
        mpz_divexact(result.value, lhs.value, rhs.value);
        pushPublished(instruction, result.value);
        return;
      }
      if (mpz_fits_slong_p(lhs.value) && mpz_fits_slong_p(rhs.value)) {
        const long dividend = mpz_get_si(lhs.value);
        const long divisor = mpz_get_si(rhs.value);
        if (std::llabs(static_cast<long long>(dividend)) <= kOrdinaryLimit &&
            std::llabs(static_cast<long long>(divisor)) <= kOrdinaryLimit) {
          Value quotient;
          quotient.kind = ValueKind::Number;
          quotient.number = static_cast<double>(dividend) / static_cast<double>(divisor);
          if (!std::isfinite(quotient.number)) {
            fail(instruction, "Результат обчислення не є числом.");
            return;
          }
          push(std::move(quotient));
          return;
        }
      }
      fail(instruction, "Ця частка не є цілим числом.");
      return;
    case Op::Pow:
      if (mpz_sgn(rhs.value) < 0 || mpz_fits_ulong_p(rhs.value) == 0) {
        if (mpz_fits_slong_p(lhs.value) && mpz_fits_slong_p(rhs.value)) {
          const long base = mpz_get_si(lhs.value);
          const long exponent = mpz_get_si(rhs.value);
          if (std::llabs(static_cast<long long>(base)) <= kOrdinaryLimit &&
              std::llabs(static_cast<long long>(exponent)) <= kOrdinaryLimit) {
            Value power;
            power.kind = ValueKind::Number;
            power.number = std::pow(static_cast<double>(base), static_cast<double>(exponent));
            if (!std::isfinite(power.number)) {
              fail(instruction, "Результат обчислення не є числом.");
              return;
            }
            push(std::move(power));
            return;
          }
        }
        fail(instruction, "Степінь цього цілого занадто великий.");
        return;
      }
      if (mpz_get_ui(rhs.value) > 100000UL) {
        fail(instruction, "Степінь цього цілого занадто великий.");
        return;
      }
      mpz_pow_ui(result.value, lhs.value, mpz_get_ui(rhs.value));
      pushPublished(instruction, result.value);
      return;
    default:
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
  }
#endif

  [[nodiscard]] bool asNumber(const Instruction &instruction, const Value &value, double &number) {
    if (value.kind == ValueKind::Whole) {
#ifdef NGL_USE_GMP
      Mpz wide;
      if (mpz_set_str(wide.value, value.text.c_str(), 10) != 0) {
        fail(instruction, "Внутрішня помилка виконання.");
        return false;
      }
      if (mpz_fits_slong_p(wide.value) == 0) {
        fail(instruction, "Число завелике для цієї дії.");
        return false;
      }
      const long small = mpz_get_si(wide.value);
      if (std::llabs(static_cast<long long>(small)) > kOrdinaryLimit) {
        fail(instruction, "Число завелике для цієї дії.");
        return false;
      }
      number = static_cast<double>(small);
      return true;
#else
      fail(instruction, "Внутрішня помилка виконання.");
      return false;
#endif
    }
    if (value.kind != ValueKind::Number || !std::isfinite(value.number)) {
      fail(instruction, "Очікувалося число, а є «" + typeName(value.kind) + "».");
      return false;
    }
    number = value.number;
    return true;
  }

  [[nodiscard]] bool asWhole(const Instruction &instruction, const Value &value, long long &number,
                             const std::string &message) {
    double raw = 0;
    if (!asNumber(instruction, value, raw)) {
      return false;
    }
    constexpr double limit = 9007199254740992.0;
    if (raw != std::trunc(raw) || std::abs(raw) > limit) {
      fail(instruction, message);
      return false;
    }
    number = static_cast<long long>(raw);
    return true;
  }

  void execute(const Instruction &instruction, const Chunk &chunk) {
    switch (instruction.op) {
    case Op::Const: {
      if (instruction.a >= chunk.constants.size()) {
        fail(instruction, "Внутрішня помилка виконання.");
        return;
      }
      const Constant &constant = chunk.constants[instruction.a];
      Value value;
      switch (constant.kind) {
      case ConstKind::Empty:
        break;
      case ConstKind::Bool:
        value.kind = ValueKind::Bool;
        value.flag = constant.flag;
        break;
      case ConstKind::Number:
        value.kind = ValueKind::Number;
        value.number = constant.number;
        break;
      case ConstKind::String:
        value.kind = ValueKind::String;
        value.text = constant.text;
        break;
      }
      push(std::move(value));
      break;
    }
    case Op::LoadLocal:
    case Op::StoreLocal:
    case Op::LoadGlobal:
    case Op::StoreGlobal:
      access(instruction);
      break;
    case Op::Add:
      add(instruction);
      break;
    case Op::Sub:
    case Op::Mul:
    case Op::Div:
    case Op::Pow:
    case Op::Rem:
      arithmetic(instruction);
      break;
    case Op::Neg: {
      Value value = pop(instruction);
#ifdef NGL_USE_GMP
      if (value.kind == ValueKind::Whole) {
        Mpz wide;
        Mpz negated;
        if (!readExact(instruction, value, wide.value)) {
          return;
        }
        mpz_neg(negated.value, wide.value);
        pushPublished(instruction, negated.value);
        break;
      }
#endif
      double number = 0;
      if (!asNumber(instruction, value, number)) {
        return;
      }
      Value result;
      result.kind = ValueKind::Number;
      result.number = -number;
      if (!std::isfinite(result.number)) {
        fail(instruction, "Результат обчислення не є числом.");
        return;
      }
      push(std::move(result));
      break;
    }
    case Op::Not: {
      const Value value = pop(instruction);
      Value result;
      result.kind = ValueKind::Bool;
      result.flag = !truthy(value);
      push(std::move(result));
      break;
    }
    case Op::Equal:
    case Op::NotEqual:
      compareEqual(instruction);
      break;
    case Op::Greater:
    case Op::Less:
      compareOrder(instruction);
      break;
    case Op::Jump:
    case Op::JumpIfFalse: {
      const Chunk *frameChunk = frames_.back().chunk;
      if (frameChunk == nullptr || instruction.a > frameChunk->code.size()) {
        fail(instruction, "Внутрішня помилка виконання.");
        return;
      }
      if (instruction.op == Op::Jump ||
          !truthy(stack_.empty() ? Value{} : stack_.back())) {
        frames_.back().ip = instruction.a;
      }
      break;
    }
    case Op::ExpectBool:
      if (stack_.empty() || stack_.back().kind != ValueKind::Bool) {
        fail(instruction, "Очікувалося так або ні.");
      }
      return;
    case Op::MakeMap:
      makeMap(instruction);
      break;
    case Op::MapGet:
      mapGet(instruction);
      break;
    case Op::MapSet:
      mapSet(instruction);
      break;
    case Op::MapRemove:
      mapRemove(instruction);
      break;
    case Op::MapKeys:
      mapKeys(instruction);
      break;
    case Op::MapHas:
      mapHas(instruction);
      break;
    case Op::RejectZero: {
      double number = 0;
      if (stack_.empty() || !asNumber(instruction, stack_.back(), number)) {
        return;
      }
      if (number == 0) {
        fail(instruction, "Крок циклу не може бути нулем.");
      }
      return;
    }
    case Op::Pop:
      (void)pop(instruction);
      break;
    case Op::Print: {
      const Value value = pop(instruction);
      if (result_.status == RunStatus::Ok) {
        output_ << showValue(value);
      }
      break;
    }
    case Op::PrintNl:
      output_.put('\n');
      output_.flush();
      break;
    case Op::MakeList:
      makeList(instruction);
      break;
    case Op::ListElement:
      listElement(instruction);
      break;
    case Op::TextCharacter:
      textCharacter(instruction);
      break;
    case Op::MakeRecord:
      makeRecord(instruction, chunk);
      break;
    case Op::RecordField:
      recordField(instruction, chunk);
      break;
    case Op::ListAppend:
    case Op::ListRemove:
      changeList(instruction);
      break;
    case Op::ListSet:
      listSet(instruction);
      break;
    case Op::RecordSet:
      recordSet(instruction, chunk);
      break;
    case Op::MakeShape:
      makeRecord(instruction, chunk);
      break;
    case Op::CallMethod:
      callMethod(instruction);
      break;
    case Op::ListFilter:
    case Op::ListMap:
    case Op::ListSort:
    case Op::ListFind:
    case Op::ListFindIndex:
    case Op::ListIndexOf:
    case Op::ListContains:
    case Op::ListReverse:
    case Op::ListConcat:
    case Op::ListUnique:
    case Op::ListFold:
    case Op::ListEvery:
    case Op::ListSome:
      listOperation(instruction);
      break;
    case Op::Call:
      call(instruction);
      break;
    case Op::CallNative:
      callNative(instruction);
      break;
    case Op::Return:
      returnFrom(instruction);
      break;
    case Op::Halt:
      result_.status = RunStatus::Ok;
      frames_.clear();
      break;
    }
  }

  void access(const Instruction &instruction) {
    const bool local = instruction.op == Op::LoadLocal || instruction.op == Op::StoreLocal;
    const bool store = instruction.op == Op::StoreLocal || instruction.op == Op::StoreGlobal;
    if (local) {
      if (frames_.empty() || instruction.a >= frames_.back().locals.size()) {
        fail(instruction, "Внутрішня помилка виконання.");
        return;
      }
      if (store) {
        frames_.back().locals[instruction.a] = pop(instruction);
        if (instruction.a < frames_.back().localInitialized.size()) {
          frames_.back().localInitialized[instruction.a] = true;
        }
      } else {
        const bool ready = instruction.a < frames_.back().localInitialized.size() &&
                           frames_.back().localInitialized[instruction.a];
        if (!ready) {
          std::string name;
          const Chunk *loaded = frames_.back().chunk;
          if (loaded != nullptr && instruction.a < loaded->localNames.size()) {
            name = loaded->localNames[instruction.a];
          }
          if (!name.empty() && name.front() == '$') {
            name.clear();
          }
          fail(instruction,
               name.empty() ? "Значення ще не задано." : "Значення «" + name + "» ще не задано.");
          return;
        }
        push(frames_.back().locals[instruction.a]);
      }
      return;
    }
    if (instruction.a >= globals_.size()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    if (store) {
      globals_[instruction.a] = pop(instruction);
      if (instruction.a < globalInitialized_.size()) {
        globalInitialized_[instruction.a] = true;
      }
    } else {
      const bool ready = instruction.a < globalInitialized_.size() &&
                         globalInitialized_[instruction.a];
      if (!ready) {
        std::string name;
        if (instruction.a < program_.globalNames.size()) {
          name = program_.globalNames[instruction.a];
        }
        if (!name.empty() && name.front() == '$') {
          name.clear();
        }
        fail(instruction,
             name.empty() ? "Значення ще не задано." : "Значення «" + name + "» ще не задано.");
        return;
      }
      push(globals_[instruction.a]);
    }
  }

  void add(const Instruction &instruction) {
    const Value right = pop(instruction);
    const Value left = pop(instruction);
    if (result_.status != RunStatus::Ok) {
      return;
    }
    if (left.kind == ValueKind::String || right.kind == ValueKind::String) {
      Value result;
      result.kind = ValueKind::String;
      result.text = showValue(left) + showValue(right);
      if (result.text.size() > kMaxText) {
        fail(instruction, "Текст завеликий для цієї дії.");
        return;
      }
      push(std::move(result));
      return;
    }
#ifdef NGL_USE_GMP
    if (left.kind == ValueKind::Whole || right.kind == ValueKind::Whole) {
      Mpz lhs;
      Mpz rhs;
      Mpz sum;
      if (!readExact(instruction, left, lhs.value) || !readExact(instruction, right, rhs.value)) {
        return;
      }
      mpz_add(sum.value, lhs.value, rhs.value);
      pushPublished(instruction, sum.value);
      return;
    }
#endif
    if (left.kind == ValueKind::Number && right.kind == ValueKind::Number) {
      if (!std::isfinite(left.number) || !std::isfinite(right.number)) {
        fail(instruction, "Очікувалося число.");
        return;
      }
      Value result;
      result.kind = ValueKind::Number;
      result.number = left.number + right.number;
      push(std::move(result));
      return;
    }
    fail(instruction,
         "Не можна додати «" + typeName(left.kind) + "» і «" + typeName(right.kind) + "».");
  }

  void arithmetic(const Instruction &instruction) {
    const Value right = pop(instruction);
    const Value left = pop(instruction);
#ifdef NGL_USE_GMP
    if (left.kind == ValueKind::Whole || right.kind == ValueKind::Whole) {
      exactArithmetic(instruction, left, right);
      return;
    }
#endif
    double lhs = 0;
    double rhs = 0;
    if (!asNumber(instruction, left, lhs) || !asNumber(instruction, right, rhs)) {
      return;
    }
    if ((instruction.op == Op::Div || instruction.op == Op::Rem) && rhs == 0) {
      fail(instruction,
           instruction.op == Op::Div ? "Ділення на нуль." : "Остача від ділення на нуль.");
      return;
    }
    Value result;
    result.kind = ValueKind::Number;
    switch (instruction.op) {
    case Op::Sub:
      result.number = lhs - rhs;
      break;
    case Op::Mul:
      result.number = lhs * rhs;
      break;
    case Op::Div:
      result.number = lhs / rhs;
      break;
    case Op::Pow:
      result.number = std::pow(lhs, rhs);
      break;
    case Op::Rem:
      result.number = std::fmod(lhs, rhs);
      break;
    default:
      break;
    }
    if (!std::isfinite(result.number)) {
      fail(instruction, "Результат обчислення не є числом.");
      return;
    }
    push(std::move(result));
  }

  void compareEqual(const Instruction &instruction) {
    const Value right = pop(instruction);
    const Value left = pop(instruction);
    Value result;
    result.kind = ValueKind::Bool;
    const bool equal = sameValue(left, right);
    result.flag = instruction.op == Op::Equal ? equal : !equal;
    push(std::move(result));
  }

  void compareOrder(const Instruction &instruction) {
    const Value right = pop(instruction);
    const Value left = pop(instruction);
#ifdef NGL_USE_GMP
    if (left.kind == ValueKind::Whole || right.kind == ValueKind::Whole) {
      Mpz lhs;
      Mpz rhs;
      if (!readExact(instruction, left, lhs.value) || !readExact(instruction, right, rhs.value)) {
        return;
      }
      const int order = mpz_cmp(lhs.value, rhs.value);
      Value result;
      result.kind = ValueKind::Bool;
      result.flag = instruction.op == Op::Greater ? order > 0 : order < 0;
      push(std::move(result));
      return;
    }
#endif
    double lhs = 0;
    double rhs = 0;
    if (!asNumber(instruction, left, lhs) || !asNumber(instruction, right, rhs)) {
      return;
    }
    Value result;
    result.kind = ValueKind::Bool;
    result.flag = instruction.op == Op::Greater ? lhs > rhs : lhs < rhs;
    push(std::move(result));
  }

  void makeList(const Instruction &instruction) {
    if (instruction.a > kMaxCount) {
      fail(instruction, "Список завеликий.");
      return;
    }
    if (stack_.size() < instruction.a) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    auto list = std::make_shared<std::vector<Value>>();
    list->resize(instruction.a);
    for (std::uint32_t index = instruction.a; index-- > 0;) {
      (*list)[index] = pop(instruction);
    }
    Value value;
    value.kind = ValueKind::List;
    value.list = std::move(list);
    push(std::move(value));
  }

  void makeRecord(const Instruction &instruction, const Chunk &chunk) {
    if (instruction.a >= chunk.recordFields.size()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    const auto &fields = chunk.recordFields[instruction.a];
    if (stack_.size() < fields.size()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    auto record = std::make_shared<Record>();
    record->names = fields;
    record->values.resize(fields.size());
    const auto addField = [](auto &map, std::uint32_t key, std::size_t index) {
      if (key == noFieldId) {
        return;
      }
      const auto [entry, inserted] = map.emplace(key, index);
      if (!inserted) {
        entry->second = std::numeric_limits<std::size_t>::max();
      }
    };
    for (std::size_t index = 0; index < fields.size(); ++index) {
      addField(record->exact, fields[index].exact, index);
      addField(record->keys, fields[index].key, index);
      for (const std::uint32_t stem : fields[index].stems) {
        addField(record->stems, stem, index);
      }
    }
    for (std::size_t index = fields.size(); index-- > 0;) {
      record->values[index] = pop(instruction);
    }
    if (instruction.op == Op::MakeShape) {
      record->shape = instruction.b;
    }
    Value value;
    value.kind = ValueKind::Record;
    value.record = std::move(record);
    push(std::move(value));
  }

  void recordField(const Instruction &instruction, const Chunk &chunk) {
    const Value value = pop(instruction);
    if (value.kind != ValueKind::Record || !value.record) {
      fail(instruction, "Очікувався запис.");
      return;
    }
    if (instruction.a >= chunk.fieldReferences.size()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    const FieldName &field = chunk.fieldReferences[instruction.a];
    const auto index = findRecordField(*value.record, field);
    if (!index) {
      fail(instruction, "Невідоме поле «" + field.spelling + "».");
      return;
    }
    if (*index == std::numeric_limits<std::size_t>::max()) {
      fail(instruction, "Неоднозначне поле «" + field.spelling + "».");
      return;
    }
    push(value.record->values[*index]);
  }

  void listElement(const Instruction &instruction) {
    const Value list = pop(instruction);
    const Value index = pop(instruction);
    if (list.kind != ValueKind::List || !list.list) {
      fail(instruction, "Очікувався список.");
      return;
    }
    if (index.kind != ValueKind::Number || !std::isfinite(index.number) || index.number < 1 ||
        index.number != std::trunc(index.number) ||
        index.number > static_cast<double>(list.list->size())) {
      fail(instruction, "Індекс списку має бути цілим числом у межах списку.");
      return;
    }
    push((*list.list)[static_cast<std::size_t>(index.number - 1)]);
  }

  void listSet(const Instruction &instruction) {
    const Value list = pop(instruction);
    const Value index = pop(instruction);
    Value value = pop(instruction);
    if (list.kind != ValueKind::List || !list.list) {
      fail(instruction, "Очікувався список.");
      return;
    }
    if (index.kind != ValueKind::Number || !std::isfinite(index.number) || index.number < 1 ||
        index.number != std::trunc(index.number) ||
        index.number > static_cast<double>(list.list->size())) {
      fail(instruction, "Індекс списку має бути цілим числом у межах списку.");
      return;
    }
    if (containsList(value, list.list)) {
      fail(instruction, "Список не може містити сам себе.");
      return;
    }
    (*list.list)[static_cast<std::size_t>(index.number - 1)] = std::move(value);
  }

  void textCharacter(const Instruction &instruction) {
    const Value text = pop(instruction);
    const Value index = pop(instruction);
    if (text.kind != ValueKind::String) {
      fail(instruction, "Очікувався текст.");
      return;
    }
    bool valid = true;
    const std::u32string letters = decodeUtf8(text.text, valid);
    if (!valid) {
      fail(instruction, "Текст не є коректним UTF-8.");
      return;
    }
    if (index.kind != ValueKind::Number || !std::isfinite(index.number) || index.number < 1 ||
        index.number != std::trunc(index.number) ||
        index.number > static_cast<double>(letters.size())) {
      fail(instruction, "Індекс літери має бути цілим числом у межах тексту.");
      return;
    }
    Value result;
    result.kind = ValueKind::String;
    result.text = toUtf8(std::u32string(1, letters[static_cast<std::size_t>(index.number - 1)]));
    push(std::move(result));
  }

  [[nodiscard]] bool containsList(const Value &value,
                                  const std::shared_ptr<std::vector<Value>> &target) const {
    if (value.kind == ValueKind::Record && value.record) {
      for (const Value &field : value.record->values) {
        if (containsList(field, target)) {
          return true;
        }
      }
      return false;
    }
    if (value.kind == ValueKind::Map && value.map) {
      for (const Value &item : value.map->values) {
        if (containsList(item, target)) {
          return true;
        }
      }
      return false;
    }
    if (value.kind != ValueKind::List || !value.list) {
      return false;
    }
    if (value.list == target) {
      return true;
    }
    for (const Value &child : *value.list) {
      if (containsList(child, target)) {
        return true;
      }
    }
    return false;
  }

  void changeList(const Instruction &instruction) {
    const Value list = pop(instruction);
    Value value = pop(instruction);
    if (list.kind != ValueKind::List || !list.list) {
      fail(instruction, "Очікувався список.");
      return;
    }
    if (instruction.op == Op::ListAppend) {
      if (containsList(value, list.list)) {
        fail(instruction, "Список не може містити сам себе.");
        return;
      }
      if (list.list->size() >= kMaxCount) {
        fail(instruction, "Список завеликий.");
        return;
      }
      list.list->push_back(std::move(value));
      return;
    }
    if (value.kind != ValueKind::Number || !std::isfinite(value.number) || value.number < 1 ||
        value.number != std::trunc(value.number) ||
        value.number > static_cast<double>(list.list->size())) {
      fail(instruction, "Індекс списку має бути цілим числом у межах списку.");
      return;
    }
    list.list->erase(list.list->begin() + static_cast<std::ptrdiff_t>(value.number - 1));
  }

  void call(const Instruction &instruction) {
    if (instruction.a >= program_.functions.size()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    if (frames_.size() >= 256) {
      fail(instruction, "Забагато вкладених викликів.");
      return;
    }
    const CompiledFunction &function = program_.functions[instruction.a];
    if (static_cast<std::uint32_t>(function.arity) != instruction.b) {
      fail(instruction, "Дія «" + function.name + "» отримала хибну кількість аргументів.");
      return;
    }
    std::vector<Value> args(instruction.b);
    for (std::uint32_t index = instruction.b; index-- > 0;) {
      args[index] = pop(instruction);
    }
    Frame frame;
    frame.chunk = &function.chunk;
    frame.name = function.name;
    rememberCall(frame, instruction);
    if (!prepareFrameLocals(frame, function, 0)) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    for (std::uint32_t index = 0; index < instruction.b && index < frame.locals.size(); ++index) {
      frame.locals[index] = std::move(args[index]);
      frame.localInitialized[index] = true;
    }
    frames_.push_back(std::move(frame));
  }

  void callNative(const Instruction &instruction) {
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Read)) {
      std::string line;
      Value result;
      result.kind = ValueKind::String;
      if (input_ != nullptr && std::getline(*input_, line)) {
        if (instruction.b == 1) {
          try {
            std::size_t used = 0;
            const double value = std::stod(line, &used);
            if (used == line.size() && std::isfinite(value)) {
              result.kind = ValueKind::Number;
              result.number = value;
              push(result);
              return;
            }
          } catch (const std::exception &) {
          }
        } else if (instruction.b == 2) {
          const std::string foldedLine = lowerUtf8(line);
          if (foldedLine == "так" || foldedLine == "ні") {
            result.kind = ValueKind::Bool;
            result.flag = foldedLine == "так";
            push(result);
            return;
          }
        }
        result.text = std::move(line);
      }
      push(std::move(result));
      return;
    }
    std::vector<Value> args(instruction.b);
    for (std::uint32_t index = instruction.b; index-- > 0;) {
      args[index] = pop(instruction);
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Length) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Count)) {
      if (args.size() != 1) {
        fail(instruction, "«довжина» очікує 1 аргумент.");
        return;
      }
      Value result;
      result.kind = ValueKind::Number;
      if (args[0].kind == ValueKind::String) {
        bool ok = true;
        result.number = static_cast<double>(decodeUtf8(args[0].text, ok).size());
      } else if (args[0].kind == ValueKind::List) {
        result.number = args[0].list ? static_cast<double>(args[0].list->size()) : 0;
      } else if (args[0].kind == ValueKind::Record) {
        result.number = args[0].record ? static_cast<double>(args[0].record->names.size()) : 0;
      } else if (args[0].kind == ValueKind::Map) {
        result.number = args[0].map ? static_cast<double>(args[0].map->keys.size()) : 0;
      } else {
        fail(instruction, "Довжина визначена для тексту, списку, запису і словника.");
        return;
      }
      push(std::move(result));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Text)) {
      if (args.size() != 1) {
        fail(instruction, "«текст» очікує 1 аргумент.");
        return;
      }
      Value result;
      result.kind = ValueKind::String;
      result.text = showValue(args[0]);
      push(std::move(result));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Number)) {
      if (args.size() != 1) {
        fail(instruction, "«число» очікує 1 аргумент.");
        return;
      }
      if (args[0].kind == ValueKind::Number && std::isfinite(args[0].number)) {
        push(std::move(args[0]));
        return;
      }
      if (args[0].kind != ValueKind::String) {
        fail(instruction, "На число можна перетворити лише текст або число.");
        return;
      }
      const std::string_view text = args[0].text;
      double number = 0;
      const auto parsed = std::from_chars(text.data(), text.data() + text.size(), number);
      if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
          !std::isfinite(number)) {
        fail(instruction, "Текст не є числом.");
        return;
      }
      Value result;
      result.kind = ValueKind::Number;
      result.number = number;
      push(std::move(result));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Round) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Abs) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Remainder) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Sqrt)) {
      const bool remainder = instruction.a == static_cast<std::uint32_t>(NativeId::Remainder);
      const bool round = instruction.a == static_cast<std::uint32_t>(NativeId::Round);
      const bool wrongCount = remainder ? args.size() != 2U
                              : round   ? args.size() != 1U && args.size() != 2U
                                        : args.size() != 1U;
      if (wrongCount) {
        fail(instruction, "Хибна кількість аргументів математичної дії.");
        return;
      }
      double first = 0;
      double second = 0;
      if (!asNumber(instruction, args[0], first) ||
          (remainder && !asNumber(instruction, args[1], second))) {
        return;
      }
      if (remainder && second == 0) {
        fail(instruction, "Ділення на нуль.");
        return;
      }
      Value result;
      result.kind = ValueKind::Number;
      if (round && args.size() == 2) {
        long long places = 0;
        if (!asWhole(instruction, args[1], places, "Кількість знаків має бути цілим числом.")) {
          return;
        }
        if (places < -12 || places > 12) {
          fail(instruction, "Кількість знаків має бути від -12 до 12.");
          return;
        }
        const double power = std::pow(10.0, static_cast<double>(places < 0 ? -places : places));
        const double scaled = places >= 0 ? first * power : first / power;
        if (!std::isfinite(power) || power == 0.0 || !std::isfinite(scaled)) {
          fail(instruction, "Результат не є скінченним числом.");
          return;
        }
        const double rounded = std::round(scaled);
        result.number = tidy(places >= 0 ? rounded / power : rounded * power);
        if (!std::isfinite(result.number)) {
          fail(instruction, "Результат не є скінченним числом.");
          return;
        }
      } else if (instruction.a == static_cast<std::uint32_t>(NativeId::Sqrt)) {
        if (first < 0) {
          fail(instruction, "Квадратний корінь визначений лише для невід'ємного числа.");
          return;
        }
        result.number = std::sqrt(first);
      } else {
        result.number = remainder ? std::fmod(first, second)
                        : instruction.a == static_cast<std::uint32_t>(NativeId::Abs)
                          ? std::abs(first)
                          : std::round(first);
      }
      push(std::move(result));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Min) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Max) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Floor) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Ceil)) {
      const bool pair = instruction.a == static_cast<std::uint32_t>(NativeId::Min) ||
                        instruction.a == static_cast<std::uint32_t>(NativeId::Max);
      if (args.size() != (pair ? 2U : 1U)) {
        fail(instruction, "Хибна кількість аргументів математичної дії.");
        return;
      }
      double first = 0;
      double second = 0;
      if (!asNumber(instruction, args[0], first) ||
          (pair && !asNumber(instruction, args[1], second))) {
        return;
      }
      Value result;
      result.kind = ValueKind::Number;
      if (instruction.a == static_cast<std::uint32_t>(NativeId::Min)) {
        result.number = first < second ? first : second;
      } else if (instruction.a == static_cast<std::uint32_t>(NativeId::Max)) {
        result.number = first > second ? first : second;
      } else if (instruction.a == static_cast<std::uint32_t>(NativeId::Floor)) {
        result.number = std::floor(first);
      } else {
        result.number = std::ceil(first);
      }
      push(std::move(result));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Pi)) {
      if (!args.empty()) {
        fail(instruction, "«пі» не має аргументів.");
        return;
      }
      Value result;
      result.kind = ValueKind::Number;
      result.number = std::numbers::pi;
      push(std::move(result));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Seed)) {
      if (args.size() != 1) {
        fail(instruction, "«сіяти» очікує 1 аргумент.");
        return;
      }
      long long seed = 0;
      if (!asWhole(instruction, args[0], seed, "Сіяти можна лише цілим невід'ємним числом.")) {
        return;
      }
      if (seed < 0 || seed > 4294967295LL) {
        fail(instruction, "Сіяти можна лише цілим невід'ємним числом.");
        return;
      }
      random_.seed(static_cast<std::mt19937::result_type>(seed));
      push(std::move(args[0]));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Random)) {
      if (args.empty()) {
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        Value result;
        result.kind = ValueKind::Number;
        result.number = unit(random_);
        push(std::move(result));
        return;
      }
      if (args.size() != 2) {
        fail(instruction, "«випадкове» очікує 0 або 2 аргументи.");
        return;
      }
      long long low = 0;
      long long high = 0;
      if (!asWhole(instruction, args[0], low, "Межі випадкового числа мають бути цілими.") ||
          !asWhole(instruction, args[1], high, "Межі випадкового числа мають бути цілими.")) {
        return;
      }
      if (low > high) {
        fail(instruction, "Нижня межа більша за верхню.");
        return;
      }
      std::uniform_int_distribution<long long> range(low, high);
      Value result;
      result.kind = ValueKind::Number;
      result.number = static_cast<double>(range(random_));
      push(std::move(result));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::ReadFile) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::AppendFile)) {
      const bool readFile = instruction.a == static_cast<std::uint32_t>(NativeId::ReadFile);
      if (args.size() != (readFile ? 1U : 2U)) {
        fail(instruction, "Хибна кількість аргументів файлової дії.");
        return;
      }
      if (args[0].kind != ValueKind::String || (!readFile && args[1].kind != ValueKind::String)) {
        fail(instruction, "Шлях і текст файлу мають бути текстом.");
        return;
      }
      const std::string &path = args[0].text;
      if (path.find('\0') != std::string::npos) {
        fail(instruction, "Шлях до файлу містить нульовий символ.");
        return;
      }
      const std::string entry = program_.files.empty() ? std::string{} : program_.files.front();
      const auto confined = confinedPath(entry, path);
      if (!confined) {
        fail(instruction, "Шлях виходить за межі теки програми.");
        return;
      }
      if (readFile) {
        std::ifstream file(*confined, std::ios::binary);
        if (!file) {
          fail(instruction, "Не вдалося прочитати файл «" + path + "».");
          return;
        }
        file.seekg(0, std::ios::end);
        const auto fileSize = file.tellg();
        if (fileSize < 0 || static_cast<std::uintmax_t>(fileSize) > kMaxText) {
          fail(instruction, "Файл «" + path + "» завеликий.");
          return;
        }
        file.seekg(0, std::ios::beg);
        try {
          Value result;
          result.kind = ValueKind::String;
          result.text.assign(std::istreambuf_iterator<char>(file),
                             std::istreambuf_iterator<char>());
          if (file.bad()) {
            fail(instruction, "Не вдалося прочитати файл «" + path + "».");
            return;
          }
          bool valid = true;
          (void)decodeUtf8(result.text, valid);
          if (!valid) {
            fail(instruction, "Файл «" + path + "» не є коректним UTF-8.");
            return;
          }
          push(std::move(result));
        } catch (const std::ios_base::failure &) {
          fail(instruction, "Не вдалося прочитати файл «" + path + "».");
        }
      } else {
        if (args[1].text.size() > kMaxText) {
          fail(instruction, "Текст завеликий для цієї дії.");
          return;
        }
        std::error_code sizeError;
        const auto existing = std::filesystem::file_size(*confined, sizeError);
        if (!sizeError && existing > kMaxText - args[1].text.size()) {
          fail(instruction, "Файл «" + path + "» завеликий.");
          return;
        }
        std::ofstream file(*confined, std::ios::binary | std::ios::app);
        if (!file) {
          fail(instruction, "Не вдалося записати файл «" + path + "».");
          return;
        }
        file.write(args[1].text.data(), static_cast<std::streamsize>(args[1].text.size()));
        file.close();
        if (!file) {
          fail(instruction, "Не вдалося записати файл «" + path + "».");
          return;
        }
        push(Value{});
      }
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Now)) {
      if (!args.empty()) {
        fail(instruction, "«зараз» не приймає аргументів.");
        return;
      }
      const std::time_t now = std::time(nullptr);
      std::tm local{};
#ifdef _WIN32
      const bool valid = now != std::time_t(-1) && localtime_s(&local, &now) == 0;
#else
      const bool valid = now != std::time_t(-1) && localtime_r(&now, &local) != nullptr;
#endif
      if (!valid) {
        fail(instruction, "Не вдалося отримати місцевий час.");
        return;
      }
      std::ostringstream stream;
      stream.imbue(std::locale::classic());
      stream << std::put_time(&local, "%Y-%m-%d %H:%M:%S");
      if (!stream) {
        fail(instruction, "Не вдалося записати місцевий час.");
        return;
      }
      Value result;
      result.kind = ValueKind::String;
      result.text = stream.str();
      push(std::move(result));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Slice) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::ReplaceText) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Split) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Upper) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Lower) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Starts) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Ends)) {
      const auto id = static_cast<NativeId>(instruction.a);
      const std::size_t expected = id == NativeId::Slice || id == NativeId::ReplaceText ? 3
                                   : id == NativeId::Upper || id == NativeId::Lower     ? 1
                                                                                        : 2;
      if (args.size() != expected) {
        fail(instruction, "Хибна кількість аргументів дії над текстом.");
        return;
      }
      std::u32string text;
      if (!decodeText(instruction, args[0], text)) {
        return;
      }
      if (id == NativeId::Upper || id == NativeId::Lower) {
        const bool upper = id == NativeId::Upper;
        for (char32_t &letter : text) {
          letter = upper ? upperUa(letter) : lowerUa(letter);
        }
        push(stringValue(toUtf8(text)));
        return;
      }
      if (id == NativeId::Slice) {
        long long start = 0;
        long long end = 0;
        if (!asWhole(instruction, args[1], start,
                     "Індекс літери має бути цілим числом у межах тексту.") ||
            !asWhole(instruction, args[2], end,
                     "Індекс літери має бути цілим числом у межах тексту.")) {
          return;
        }
        if (start < 1 || end < start || static_cast<std::size_t>(end) > text.size()) {
          fail(instruction, "Індекс літери має бути цілим числом у межах тексту.");
          return;
        }
        push(stringValue(toUtf8(text.substr(static_cast<std::size_t>(start - 1),
                                            static_cast<std::size_t>(end - start + 1)))));
        return;
      }
      std::u32string piece;
      if (!decodeText(instruction, args[1], piece)) {
        return;
      }
      if (id == NativeId::Starts || id == NativeId::Ends) {
        const bool starts = id == NativeId::Starts;
        const bool matched =
          text.size() >= piece.size() &&
          (starts ? text.compare(0, piece.size(), piece) == 0
                  : text.compare(text.size() - piece.size(), piece.size(), piece) == 0);
        push(boolValue(matched));
        return;
      }
      if (piece.empty()) {
        fail(instruction,
             id == NativeId::Split ? "Порожній роздільник." : "Порожній шуканий текст.");
        return;
      }
      if (id == NativeId::Split) {
        std::vector<Value> parts;
        std::size_t from = 0;
        while (from <= text.size()) {
          const std::size_t found = text.find(piece, from);
          if (found == std::u32string::npos) {
            parts.push_back(stringValue(toUtf8(text.substr(from))));
            break;
          }
          parts.push_back(stringValue(toUtf8(text.substr(from, found - from))));
          from = found + piece.size();
          if (from == text.size()) {
            parts.push_back(stringValue(""));
            break;
          }
        }
        if (parts.size() > kMaxCount) {
          fail(instruction, "Список завеликий.");
          return;
        }
        push(listValue(std::move(parts)));
        return;
      }
      std::u32string replacement;
      if (!decodeText(instruction, args[2], replacement)) {
        return;
      }
      std::u32string built;
      std::size_t from = 0;
      while (from <= text.size()) {
        const std::size_t found = text.find(piece, from);
        if (found == std::u32string::npos) {
          built.append(text.substr(from));
          break;
        }
        built.append(text.substr(from, found - from));
        built.append(replacement);
        from = found + piece.size();
        if (from == text.size()) {
          break;
        }
      }
      const std::string replaced = toUtf8(built);
      if (replaced.size() > kMaxText) {
        fail(instruction, "Текст завеликий для цієї дії.");
        return;
      }
      push(stringValue(replaced));
      return;
    }
    if (instruction.a == static_cast<std::uint32_t>(NativeId::PenDown) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::PenUp) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::PenHome) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::PenClear) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::PenColor) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::PenWidth) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::PenCanvas) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Forward) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::Back) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::TurnRight) ||
        instruction.a == static_cast<std::uint32_t>(NativeId::TurnLeft)) {
      const auto id = static_cast<NativeId>(instruction.a);
      const bool needsValue = id == NativeId::PenColor || id == NativeId::PenWidth ||
                              id == NativeId::Forward || id == NativeId::Back ||
                              id == NativeId::TurnRight || id == NativeId::TurnLeft;
      const std::uint32_t expected = id == NativeId::PenCanvas ? 2U : (needsValue ? 1U : 0U);
      if (instruction.b != expected || args.size() != expected) {
        fail(instruction, "Хибна кількість аргументів пера.");
        return;
      }
      Value argument;
      if (needsValue) {
        argument = args[0];
      }
      if (id == NativeId::PenDown) {
        penDown_ = true;
      } else if (id == NativeId::PenUp) {
        penDown_ = false;
      } else if (id == NativeId::PenHome) {
        homePen();
      } else if (id == NativeId::PenClear) {
        if (drawing_ != nullptr) {
          drawing_->clear();
        }
        homePen();
      } else if (id == NativeId::PenColor) {
        if (argument.kind != ValueKind::String) {
          fail(instruction, "Очікувався колір пера.");
          return;
        }
        const std::optional<std::uint32_t> color = penColor(argument.text);
        if (!color) {
          fail(instruction, "Невідомий колір пера.");
          return;
        }
        penColor_ = *color;
      } else if (id == NativeId::PenWidth) {
        double number = 0;
        if (!asNumber(instruction, argument, number)) {
          return;
        }
        if (!(number > 0)) {
          fail(instruction, "Товщина пера має бути додатним числом.");
          return;
        }
        penWidth_ = number;
      } else if (id == NativeId::PenCanvas) {
        double width = 0;
        double height = 0;
        if (!asNumber(instruction, args[0], width) || !asNumber(instruction, args[1], height)) {
          return;
        }
        if (!(width > 0) || !(height > 0) || width > 8192 || height > 8192) {
          fail(instruction,
               "Ширина і висота полотна мають бути додатними числами не більшими за 8192.");
          return;
        }
        canvasWidth_ = width;
        canvasHeight_ = height;
        if (drawing_ != nullptr) {
          drawing_->setSize(width, height);
        }
        homePen();
      } else {
        double number = 0;
        if (!asNumber(instruction, argument, number)) {
          return;
        }
        if (id == NativeId::Forward) {
          movePen(number);
        } else if (id == NativeId::Back) {
          movePen(-number);
        } else if (id == NativeId::TurnRight) {
          heading_ += number;
        } else {
          heading_ -= number;
        }
      }
      push(Value{});
      return;
    }
    const SchoolAnswer school = schoolMath(instruction.a, args);
    if (school.known) {
      if (!school.ok) {
        fail(instruction, school.error);
        return;
      }
      Value result;
      if (school.wide) {
        result.kind = ValueKind::Whole;
        result.text = school.digits;
      } else {
        result.kind = ValueKind::Number;
        result.number = school.number;
      }
      push(std::move(result));
      return;
    }
    fail(instruction, "Невідома вбудована дія.");
  }

  [[nodiscard]] static std::optional<std::uint32_t> penColor(std::string_view text) {
    const std::string name = lowerUtf8(text);
    if (name == "чорний") {
      return 0x000000;
    }
    if (name == "білий") {
      return 0xFFFFFF;
    }
    if (name == "червоний") {
      return 0xDC2626;
    }
    if (name == "зелений") {
      return 0x16A34A;
    }
    if (name == "синій") {
      return 0x2563EB;
    }
    if (name == "жовтий") {
      return 0xEAB308;
    }
    if (name.size() == 7 && name.front() == '#') {
      std::uint32_t value = 0;
      for (int index = 1; index < 7; ++index) {
        const char character = name[static_cast<std::size_t>(index)];
        int digit = -1;
        if (character >= '0' && character <= '9') {
          digit = character - '0';
        } else if (character >= 'a' && character <= 'f') {
          digit = character - 'a' + 10;
        }
        if (digit < 0) {
          return std::nullopt;
        }
        value = (value << 4U) | static_cast<std::uint32_t>(digit);
      }
      return value;
    }
    return std::nullopt;
  }

  void homePen() {
    penX_ = canvasWidth_ / 2.0;
    penY_ = canvasHeight_ / 2.0;
    heading_ = 0;
  }

  void movePen(double distance) {
    const double radians = heading_ * std::numbers::pi / 180.0;
    const double x = penX_ + std::sin(radians) * distance;
    const double y = penY_ - std::cos(radians) * distance;
    if (penDown_ && drawing_ != nullptr && distance != 0.0) {
      if (!drawing_->add(PenSegment{penX_, penY_, x, y, penColor_, penWidth_})) {
        drawingOverflow_ = true;
      }
    }
    penX_ = x;
    penY_ = y;
  }

  [[nodiscard]] bool decodeText(const Instruction &instruction, const Value &value,
                                std::u32string &letters) {
    if (value.kind != ValueKind::String) {
      fail(instruction, "Очікувався текст.");
      return false;
    }
    bool valid = true;
    letters = decodeUtf8(value.text, valid);
    if (!valid) {
      fail(instruction, "Текст не є коректним UTF-8.");
      return false;
    }
    return true;
  }

  [[nodiscard]] static Value stringValue(std::string text) {
    Value value;
    value.kind = ValueKind::String;
    value.text = std::move(text);
    return value;
  }

  void recordSet(const Instruction &instruction, const Chunk &chunk) {
    const Value record = pop(instruction);
    Value value = pop(instruction);
    if (record.kind != ValueKind::Record || !record.record) {
      fail(instruction, "Очікувався запис.");
      return;
    }
    if (instruction.a >= chunk.fieldReferences.size()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    const FieldName &field = chunk.fieldReferences[instruction.a];
    const auto index = findRecordField(*record.record, field);
    if (!index) {
      fail(instruction, "Невідоме поле «" + field.spelling + "».");
      return;
    }
    if (*index == std::numeric_limits<std::size_t>::max()) {
      fail(instruction, "Неоднозначне поле «" + field.spelling + "».");
      return;
    }
    if (containsRecord(value, record.record)) {
      fail(instruction, "Запис не може містити сам себе.");
      return;
    }
    record.record->values[*index] = std::move(value);
  }

  [[nodiscard]] bool containsRecord(const Value &value,
                                    const std::shared_ptr<Record> &target) const {
    if (value.kind == ValueKind::Record && value.record) {
      if (value.record == target) {
        return true;
      }
      for (const Value &field : value.record->values) {
        if (containsRecord(field, target)) {
          return true;
        }
      }
    }
    if (value.kind == ValueKind::List && value.list) {
      for (const Value &child : *value.list) {
        if (containsRecord(child, target)) {
          return true;
        }
      }
    }
    if (value.kind == ValueKind::Map && value.map) {
      for (const Value &item : value.map->values) {
        if (containsRecord(item, target)) {
          return true;
        }
      }
    }
    return false;
  }

  [[nodiscard]] bool allowedMapKey(const Value &value) const {
    if (value.kind == ValueKind::Number) {
      return std::isfinite(value.number);
    }
    return value.kind == ValueKind::Empty || value.kind == ValueKind::Bool ||
           value.kind == ValueKind::Whole || value.kind == ValueKind::String;
  }

  [[nodiscard]] std::optional<std::size_t> findMapKey(const Map &map, const Value &key) const {
    for (std::size_t index = 0; index < map.keys.size(); ++index) {
      if (sameValue(map.keys[index], key)) {
        return index;
      }
    }
    return std::nullopt;
  }

  [[nodiscard]] bool containsMap(const Value &value, const std::shared_ptr<Map> &target) const {
    if (value.kind == ValueKind::Map && value.map) {
      if (value.map == target) {
        return true;
      }
      for (const Value &item : value.map->values) {
        if (containsMap(item, target)) {
          return true;
        }
      }
    }
    if (value.kind == ValueKind::Record && value.record) {
      for (const Value &field : value.record->values) {
        if (containsMap(field, target)) {
          return true;
        }
      }
    }
    if (value.kind == ValueKind::List && value.list) {
      for (const Value &child : *value.list) {
        if (containsMap(child, target)) {
          return true;
        }
      }
    }
    return false;
  }

  void makeMap(const Instruction &instruction) {
    if (instruction.a > kMaxCount) {
      fail(instruction, "Словник завеликий.");
      return;
    }
    if (stack_.size() < static_cast<std::size_t>(instruction.a) * 2) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    auto map = std::make_shared<Map>();
    std::vector<Value> keys(instruction.a);
    std::vector<Value> values(instruction.a);
    for (std::uint32_t index = instruction.a; index-- > 0;) {
      values[index] = pop(instruction);
      keys[index] = pop(instruction);
    }
    for (std::uint32_t index = 0; index < instruction.a; ++index) {
      if (!allowedMapKey(keys[index])) {
        fail(instruction, "Ключ словника має бути скінченним числом, текстом, логічним або порожнім.");
        return;
      }
      const auto existing = findMapKey(*map, keys[index]);
      if (existing) {
        map->values[*existing] = std::move(values[index]);
      } else {
        map->keys.push_back(std::move(keys[index]));
        map->values.push_back(std::move(values[index]));
      }
    }
    Value value;
    value.kind = ValueKind::Map;
    value.map = std::move(map);
    push(std::move(value));
  }

  void mapGet(const Instruction &instruction) {
    const Value map = pop(instruction);
    const Value key = pop(instruction);
    if (map.kind != ValueKind::Map || !map.map) {
      fail(instruction, "Очікувався словник.");
      return;
    }
    if (!allowedMapKey(key)) {
      fail(instruction, "Ключ словника має бути скінченним числом, текстом, логічним або порожнім.");
      return;
    }
    const auto index = findMapKey(*map.map, key);
    if (!index) {
      fail(instruction, "Невідомий ключ словника.");
      return;
    }
    push(map.map->values[*index]);
  }

  void mapSet(const Instruction &instruction) {
    const Value map = pop(instruction);
    const Value key = pop(instruction);
    Value value = pop(instruction);
    if (map.kind != ValueKind::Map || !map.map) {
      fail(instruction, "Очікувався словник.");
      return;
    }
    if (!allowedMapKey(key)) {
      fail(instruction, "Ключ словника має бути скінченним числом, текстом, логічним або порожнім.");
      return;
    }
    if (containsMap(value, map.map)) {
      fail(instruction, "Словник не може містити сам себе.");
      return;
    }
    const auto index = findMapKey(*map.map, key);
    if (index) {
      map.map->values[*index] = std::move(value);
      return;
    }
    if (map.map->keys.size() >= kMaxCount) {
      fail(instruction, "Словник завеликий.");
      return;
    }
    map.map->keys.push_back(key);
    map.map->values.push_back(std::move(value));
  }

  void mapRemove(const Instruction &instruction) {
    const Value map = pop(instruction);
    const Value key = pop(instruction);
    if (map.kind != ValueKind::Map || !map.map) {
      fail(instruction, "Очікувався словник.");
      return;
    }
    if (!allowedMapKey(key)) {
      fail(instruction, "Ключ словника має бути скінченним числом, текстом, логічним або порожнім.");
      return;
    }
    const auto index = findMapKey(*map.map, key);
    if (!index) {
      fail(instruction, "Невідомий ключ словника.");
      return;
    }
    map.map->keys.erase(map.map->keys.begin() + static_cast<std::ptrdiff_t>(*index));
    map.map->values.erase(map.map->values.begin() + static_cast<std::ptrdiff_t>(*index));
  }

  void mapKeys(const Instruction &instruction) {
    const Value map = pop(instruction);
    if (map.kind != ValueKind::Map || !map.map) {
      fail(instruction, "Очікувався словник.");
      return;
    }
    push(listValue(map.map->keys));
  }

  void mapHas(const Instruction &instruction) {
    const Value map = pop(instruction);
    const Value key = pop(instruction);
    if (map.kind != ValueKind::Map || !map.map) {
      fail(instruction, "Очікувався словник.");
      return;
    }
    if (!allowedMapKey(key)) {
      fail(instruction, "Ключ словника має бути скінченним числом, текстом, логічним або порожнім.");
      return;
    }
    push(boolValue(findMapKey(*map.map, key).has_value()));
  }

  [[nodiscard]] static Value numberValue(double number) {
    Value value;
    value.kind = ValueKind::Number;
    value.number = number;
    return value;
  }

  [[nodiscard]] static Value boolValue(bool flag) {
    Value value;
    value.kind = ValueKind::Bool;
    value.flag = flag;
    return value;
  }

  [[nodiscard]] static Value listValue(std::vector<Value> items) {
    Value value;
    value.kind = ValueKind::List;
    value.list = std::make_shared<std::vector<Value>>(std::move(items));
    return value;
  }

  [[nodiscard]] std::optional<std::size_t> findMethod(const RecordShape &shape,
                                                      const FieldName &want) const {
    int best = 0;
    std::size_t method = 0;
    int count = 0;
    for (std::size_t index = 0; index < shape.methods.size(); ++index) {
      const FieldName &have = shape.methods[index].field;
      int rank = 0;
      if (want.exact != noFieldId && want.exact == have.exact) {
        rank = 3;
      } else if (want.key != noFieldId && want.key == have.key) {
        rank = 2;
      } else {
        for (const std::uint32_t stem : want.stems) {
          if (std::find(have.stems.begin(), have.stems.end(), stem) != have.stems.end()) {
            rank = 1;
            break;
          }
        }
      }
      if (rank > best) {
        best = rank;
        method = index;
        count = 1;
      } else if (rank == best && rank > 0) {
        ++count;
      }
    }
    if (best == 0) {
      return std::nullopt;
    }
    if (count > 1) {
      return std::numeric_limits<std::size_t>::max();
    }
    return method;
  }

  void callMethod(const Instruction &instruction) {
    if (instruction.a >= program_.methodNames.size() || stack_.size() < instruction.b + 1) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    const FieldName &want = program_.methodNames[instruction.a];
    const Value receiver = pop(instruction);
    std::vector<Value> args(instruction.b);
    for (std::uint32_t index = instruction.b; index-- > 0;) {
      args[index] = pop(instruction);
    }
    if (receiver.kind != ValueKind::Record || !receiver.record) {
      fail(instruction, "Очікувався запис.");
      return;
    }
    if (receiver.record->shape == kNoShape || receiver.record->shape >= program_.shapes.size()) {
      fail(instruction, "У цього запису немає дії «" + want.spelling + "».");
      return;
    }
    const RecordShape &shape = program_.shapes[receiver.record->shape];
    const auto method = findMethod(shape, want);
    if (!method) {
      fail(instruction, "У цього запису немає дії «" + want.spelling + "».");
      return;
    }
    if (*method == std::numeric_limits<std::size_t>::max()) {
      fail(instruction, "Неоднозначна дія «" + want.spelling + "».");
      return;
    }
    const MethodRef &reference = shape.methods[*method];
    if (reference.function >= program_.functions.size()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    const CompiledFunction &function = program_.functions[reference.function];
    if (static_cast<std::uint32_t>(function.arity) != instruction.b) {
      fail(instruction, "Дія «" + function.name + "» отримала хибну кількість аргументів.");
      return;
    }
    if (frames_.size() >= 256) {
      fail(instruction, "Забагато вкладених викликів.");
      return;
    }
    Frame frame;
    frame.chunk = &function.chunk;
    frame.name = function.name;
    rememberCall(frame, instruction);
    if (!prepareFrameLocals(frame, function, 1)) {
      fail(instruction, "Внутрішня помилка виконання.");
      return;
    }
    if (!frame.locals.empty()) {
      frame.locals[0] = receiver;
      frame.localInitialized[0] = true;
    }
    for (std::uint32_t index = 0; index < args.size() && index + 1 < frame.locals.size(); ++index) {
      frame.locals[index + 1] = std::move(args[index]);
      frame.localInitialized[index + 1] = true;
    }
    frames_.push_back(std::move(frame));
  }

  [[nodiscard]] std::optional<Value> invoke(std::uint32_t function, std::vector<Value> args,
                                            const Instruction &instruction) {
    if (function >= program_.functions.size()) {
      fail(instruction, "Внутрішня помилка виконання.");
      return std::nullopt;
    }
    const CompiledFunction &target = program_.functions[function];
    if (static_cast<std::uint32_t>(target.arity) != args.size()) {
      fail(instruction, "Дія «" + target.name + "» отримала хибну кількість аргументів.");
      return std::nullopt;
    }
    if (frames_.size() >= 256) {
      fail(instruction, "Забагато вкладених викликів.");
      return std::nullopt;
    }
    Frame frame;
    frame.chunk = &target.chunk;
    frame.name = target.name;
    rememberCall(frame, instruction);
    if (!prepareFrameLocals(frame, target, 0)) {
      fail(instruction, "Внутрішня помилка виконання.");
      return std::nullopt;
    }
    for (std::size_t index = 0; index < args.size() && index < frame.locals.size(); ++index) {
      frame.locals[index] = std::move(args[index]);
      frame.localInitialized[index] = true;
    }
    const std::size_t depth = frames_.size();
    frames_.push_back(std::move(frame));
    drive(depth);
    if (result_.status != RunStatus::Ok) {
      return std::nullopt;
    }
    if (stack_.empty()) {
      return Value{};
    }
    Value result = std::move(stack_.back());
    stack_.pop_back();
    return result;
  }

  [[nodiscard]] std::optional<Value> invokeNative(std::uint32_t id, std::vector<Value> args,
                                                  const Instruction &instruction) {
    Instruction native = instruction;
    native.op = Op::CallNative;
    native.a = id;
    native.b = static_cast<std::uint32_t>(args.size());
    for (Value &argument : args) {
      push(std::move(argument));
    }
    callNative(native);
    if (result_.status != RunStatus::Ok) {
      return std::nullopt;
    }
    if (stack_.empty()) {
      return Value{};
    }
    Value result = std::move(stack_.back());
    stack_.pop_back();
    return result;
  }

  [[nodiscard]] std::optional<Value> callBack(const Instruction &instruction,
                                              std::vector<Value> args) {
    const bool native = (instruction.b & kCallbackNative) != 0;
    const auto arity = instruction.b & kCallbackArityMask;
    if (args.size() != arity) {
      fail(instruction, "Внутрішня помилка виконання.");
      return std::nullopt;
    }
    if (native) {
      return invokeNative(instruction.a, std::move(args), instruction);
    }
    return invoke(instruction.a, std::move(args), instruction);
  }

  [[nodiscard]] bool requireList(const Instruction &instruction, Value &list) {
    if (list.kind == ValueKind::List && list.list) {
      return true;
    }
    fail(instruction, "Очікувався список.");
    return false;
  }

  [[nodiscard]] std::optional<bool> requireFlag(const Instruction &instruction, const Value &value,
                                                const std::string &message) {
    if (value.kind != ValueKind::Bool) {
      fail(instruction, message);
      return std::nullopt;
    }
    return value.flag;
  }

  void listOperation(const Instruction &instruction) {
    if (instruction.op == Op::ListConcat) {
      Value right = pop(instruction);
      Value left = pop(instruction);
      if (!requireList(instruction, left) || !requireList(instruction, right)) {
        return;
      }
      if (left.list->size() > kMaxCount || right.list->size() > kMaxCount - left.list->size()) {
        fail(instruction, "Список завеликий.");
        return;
      }
      std::vector<Value> items = *left.list;
      items.insert(items.end(), right.list->begin(), right.list->end());
      push(listValue(std::move(items)));
      return;
    }
    if (instruction.op == Op::ListIndexOf || instruction.op == Op::ListContains) {
      Value list = pop(instruction);
      Value value = pop(instruction);
      if (!requireList(instruction, list)) {
        return;
      }
      std::size_t found = list.list->size();
      for (std::size_t index = 0; index < list.list->size(); ++index) {
        if (sameValue((*list.list)[index], value)) {
          found = index;
          break;
        }
      }
      if (instruction.op == Op::ListContains) {
        push(boolValue(found != list.list->size()));
        return;
      }
      if (found == list.list->size()) {
        push(Value{});
        return;
      }
      push(numberValue(static_cast<double>(found + 1)));
      return;
    }
    const bool hasStart = instruction.op == Op::ListFold && (instruction.b & kCallbackStart) != 0;
    Value list = pop(instruction);
    Value start;
    if (hasStart) {
      start = pop(instruction);
    }
    if (!requireList(instruction, list)) {
      return;
    }
    const std::vector<Value> items = *list.list;
    const auto arity = instruction.b & kCallbackArityMask;
    if (instruction.op == Op::ListReverse) {
      std::vector<Value> copy(items.rbegin(), items.rend());
      push(listValue(std::move(copy)));
      return;
    }
    if (instruction.op == Op::ListUnique) {
      std::vector<Value> copy;
      for (const Value &item : items) {
        bool seen = false;
        for (const Value &kept : copy) {
          if (sameValue(kept, item)) {
            seen = true;
            break;
          }
        }
        if (!seen) {
          copy.push_back(item);
        }
      }
      push(listValue(std::move(copy)));
      return;
    }
    if (instruction.op == Op::ListFold) {
      if (!hasStart && items.empty()) {
        fail(instruction, "Скласти порожній список можна лише з початковим значенням.");
        return;
      }
      Value accumulator = hasStart ? start : items.front();
      const std::size_t begin = hasStart ? 0 : 1;
      for (std::size_t index = begin; index < items.size(); ++index) {
        std::vector<Value> args{accumulator, items[index]};
        if (arity == 3) {
          args.push_back(numberValue(static_cast<double>(index + 1)));
        }
        auto result = callBack(instruction, std::move(args));
        if (!result) {
          return;
        }
        accumulator = std::move(*result);
      }
      push(std::move(accumulator));
      return;
    }
    if (instruction.op == Op::ListSort) {
      std::vector<Value> copy = items;
      for (std::size_t index = 1; index < copy.size(); ++index) {
        Value current = copy[index];
        std::size_t hole = index;
        while (hole > 0) {
          auto result = callBack(instruction, {current, copy[hole - 1]});
          if (!result) {
            return;
          }
          const auto precedes =
            requireFlag(instruction, *result, "Дія впорядкування має повернути так або ні.");
          if (!precedes) {
            return;
          }
          if (!*precedes) {
            break;
          }
          copy[hole] = copy[hole - 1];
          --hole;
        }
        copy[hole] = std::move(current);
      }
      push(listValue(std::move(copy)));
      return;
    }
    std::vector<Value> produced;
    for (std::size_t index = 0; index < items.size(); ++index) {
      std::vector<Value> args{items[index]};
      if (arity == 2) {
        args.push_back(numberValue(static_cast<double>(index + 1)));
      }
      auto result = callBack(instruction, std::move(args));
      if (!result) {
        return;
      }
      if (instruction.op == Op::ListMap) {
        produced.push_back(std::move(*result));
        continue;
      }
      const char *message = instruction.op == Op::ListFilter
                              ? "Дія відбору має повернути так або ні."
                              : "Дія перевірки має повернути так або ні.";
      const auto flag = requireFlag(instruction, *result, message);
      if (!flag) {
        return;
      }
      if (instruction.op == Op::ListFilter) {
        if (*flag) {
          produced.push_back(items[index]);
        }
        continue;
      }
      if (instruction.op == Op::ListFind && *flag) {
        push(items[index]);
        return;
      }
      if (instruction.op == Op::ListFindIndex && *flag) {
        push(numberValue(static_cast<double>(index + 1)));
        return;
      }
      if (instruction.op == Op::ListSome && *flag) {
        push(boolValue(true));
        return;
      }
      if (instruction.op == Op::ListEvery && !*flag) {
        push(boolValue(false));
        return;
      }
    }
    if (instruction.op == Op::ListFilter || instruction.op == Op::ListMap) {
      push(listValue(std::move(produced)));
      return;
    }
    if (instruction.op == Op::ListFind || instruction.op == Op::ListFindIndex) {
      push(Value{});
      return;
    }
    if (instruction.op == Op::ListEvery) {
      push(boolValue(true));
      return;
    }
    if (instruction.op == Op::ListSome) {
      push(boolValue(false));
      return;
    }
    fail(instruction, "Внутрішня помилка виконання.");
  }

  void returnFrom(const Instruction &instruction) {
    Value value = pop(instruction);
    if (frames_.empty()) {
      return;
    }
    frames_.pop_back();
    if (frames_.empty()) {
      frames_.clear();
      return;
    }
    push(std::move(value));
  }
};

} // namespace

ExecResult execute(const CompiledProgram &program, std::vector<Value> &globals,
                   std::ostream &output, std::istream *input, const std::atomic<bool> *stop,
                   Drawing *drawing, std::vector<bool> *initialized) {
  Machine machine(program, globals, output, input, stop, nullptr, {}, drawing, initialized);
  ExecResult result = machine.run();
  machine.storeInitialized(initialized);
  return result;
}

ExecResult executeDebug(const CompiledProgram &program, std::vector<Value> &globals,
                        std::ostream &output, std::istream *input, const std::atomic<bool> *stop,
                        const DebugOptions &options, DebugCallback callback, Drawing *drawing,
                        std::vector<bool> *initialized) {
  if (!callback) {
    return execute(program, globals, output, input, stop, drawing, initialized);
  }
  Machine machine(program, globals, output, input, stop, &options, std::move(callback), drawing,
                  initialized);
  ExecResult result = machine.run();
  machine.storeInitialized(initialized);
  return result;
}

} // namespace ngl::core
