#pragma once

#include "core/diagnostic.hpp"

#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ngl::core {

enum class Op : std::uint8_t {
  Const,
  LoadLocal,
  StoreLocal,
  LoadGlobal,
  StoreGlobal,
  Add,
  Sub,
  Mul,
  Div,
  Not,
  Equal,
  NotEqual,
  Greater,
  Less,
  Jump,
  JumpIfFalse,
  Call,
  CallNative,
  Return,
  Print,
  PrintNl,
  MakeList,
  ListElement,
  TextCharacter,
  MakeRecord,
  RecordField,
  ListAppend,
  ListRemove,
  Pop,
  Pow,
  Rem,
  Neg,
  Halt,
  ListSet,
  RecordSet,
  MakeShape,
  CallMethod,
  ListFilter,
  ListMap,
  ListSort,
  ListFind,
  ListFindIndex,
  ListIndexOf,
  ListContains,
  ListReverse,
  ListConcat,
  ListUnique,
  ListFold,
  ListEvery,
  ListSome,
  ExpectBool,
  RejectZero,
  MakeMap,
  MapGet,
  MapSet,
  MapRemove,
  MapKeys,
  MapHas,
};

enum class NativeId : std::uint32_t {
  Length = 0,
  Read = 1,
  Count,
  Text,
  Number,
  Round,
  Remainder,
  Abs,
  ReadFile,
  AppendFile,
  Now,
  Sqrt,
  Min,
  Max,
  Floor,
  Ceil,
  Pi,
  Random,
  Seed,
  Slice,
  ReplaceText,
  Split,
  Upper,
  Lower,
  Starts,
  Ends,
  PenDown,
  PenUp,
  PenColor,
  Forward,
  Back,
  TurnRight,
  TurnLeft,
  PenHome,
  PenClear,
  PenWidth,
  PenCanvas,
  E,
  Sin,
  Cos,
  Tan,
  Cot,
  Asin,
  Acos,
  Atan,
  Acot,
  Radians,
  Degrees,
  Exp,
  Ln,
  Log10,
  Log,
  Root,
  Gcd,
  Lcm,
  Factorial,
  Permutations,
  Combinations,
  Arrangements,
  Sign,
  Hypot,
  Mean,
  Percent
};

struct Instruction {
  Op op = Op::Halt;
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  int line = 1;
  int column = 1;
  SourceSpan span;
  std::uint32_t file = 0;
};

enum class ConstKind { Empty, Bool, Number, String };

struct Constant {
  ConstKind kind = ConstKind::Empty;
  bool flag = false;
  double number = 0;
  std::string text;
};

inline constexpr std::uint32_t noFieldId = std::numeric_limits<std::uint32_t>::max();
inline constexpr std::uint32_t kNoShape = std::numeric_limits<std::uint32_t>::max();
inline constexpr std::uint32_t kCallbackNative = 1u << 31;
inline constexpr std::uint32_t kCallbackStart = 1u << 30;
inline constexpr std::uint32_t kCallbackArityMask = 0xff;

struct FieldName {
  std::string spelling;
  std::uint32_t exact = noFieldId;
  std::uint32_t key = noFieldId;
  std::vector<std::uint32_t> stems;
};

struct Chunk {
  std::vector<Instruction> code;
  std::vector<Constant> constants;
  std::vector<std::string> localNames;
  std::vector<std::vector<FieldName>> recordFields;
  std::vector<FieldName> fieldReferences;
};

struct MethodRef {
  std::string name;
  FieldName field;
  std::uint32_t function = 0;
};

struct RecordShape {
  std::string name;
  std::string key;
  std::vector<MethodRef> methods;
  std::vector<std::string> fields;
  std::vector<Constant> defaults;
  std::vector<unsigned char> defaultKnown;
  int line = 1;
};

struct CompiledFunction {
  std::string name;
  std::string key;
  int arity = 0;
  std::vector<std::string> parameters;
  Chunk chunk;
  std::uint32_t localCount = 0;
  std::string origin;
  int line = 1;
};

struct CompiledProgram {
  Chunk main;
  std::vector<CompiledFunction> functions;
  std::vector<std::string> globalNames;
  std::vector<std::string> fieldSymbols;
  std::vector<std::string> files;
  std::vector<FieldName> methodNames;
  std::vector<RecordShape> shapes;
};

enum class ValueKind { Empty, Bool, Number, Whole, String, List, Record, Map };

struct Record;
struct Map;

struct Value {
  ValueKind kind = ValueKind::Empty;
  bool flag = false;
  double number = 0;
  std::string text;
  std::shared_ptr<std::vector<Value>> list;
  std::shared_ptr<Record> record;
  std::shared_ptr<Map> map;
};

struct Record {
  std::vector<FieldName> names;
  std::vector<Value> values;
  std::unordered_map<std::uint32_t, std::size_t> exact;
  std::unordered_map<std::uint32_t, std::size_t> keys;
  std::unordered_map<std::uint32_t, std::size_t> stems;
  std::uint32_t shape = kNoShape;
};

struct Map {
  std::vector<Value> keys;
  std::vector<Value> values;
};

[[nodiscard]] inline std::string showNumber(double number) {
  if (std::isfinite(number) && number == std::trunc(number) && std::abs(number) < 1e15) {
    return std::format("{}", static_cast<long long>(number));
  }
  return std::format("{}", number);
}

[[nodiscard]] inline std::string typeName(ValueKind kind) {
  switch (kind) {
  case ValueKind::Empty:
    return "порожнє";
  case ValueKind::Bool:
    return "логічне";
  case ValueKind::Number:
  case ValueKind::Whole:
    return "число";
  case ValueKind::String:
    return "текст";
  case ValueKind::List:
    return "список";
  case ValueKind::Record:
    return "запис";
  case ValueKind::Map:
    return "словник";
  }
  return "значення";
}

} // namespace ngl::core
