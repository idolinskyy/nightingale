#pragma once

#include <cmath>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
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
  ListAppend,
  ListRemove,
  Pop,
  Halt,
};

enum class NativeId : std::uint32_t { Length = 0, Read = 1, Count, Text, Number };

struct Instruction {
  Op op = Op::Halt;
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  int line = 1;
  int column = 1;
};

enum class ConstKind { Empty, Bool, Number, String };

struct Constant {
  ConstKind kind = ConstKind::Empty;
  bool flag = false;
  double number = 0;
  std::string text;
};

struct Chunk {
  std::vector<Instruction> code;
  std::vector<Constant> constants;
  std::vector<std::string> localNames;
};

struct CompiledFunction {
  std::string name;
  std::string key;
  int arity = 0;
  Chunk chunk;
  std::uint32_t localCount = 0;
};

struct CompiledProgram {
  Chunk main;
  std::vector<CompiledFunction> functions;
  std::vector<std::string> globalNames;
};

enum class ValueKind { Empty, Bool, Number, String, List };

struct Value {
  ValueKind kind = ValueKind::Empty;
  bool flag = false;
  double number = 0;
  std::string text;
  std::shared_ptr<std::vector<Value>> list;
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
    return "число";
  case ValueKind::String:
    return "текст";
  case ValueKind::List:
    return "список";
  }
  return "значення";
}

} // namespace ngl::core
