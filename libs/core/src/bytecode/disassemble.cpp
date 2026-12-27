#include "internal/pipeline.hpp"

#include <format>

namespace ngl::core {
namespace {

[[nodiscard]] std::string_view opName(Op op) {
  switch (op) {
  case Op::Const:
    return "CONST";
  case Op::LoadLocal:
    return "LOAD_LOCAL";
  case Op::StoreLocal:
    return "STORE_LOCAL";
  case Op::LoadGlobal:
    return "LOAD_GLOBAL";
  case Op::StoreGlobal:
    return "STORE_GLOBAL";
  case Op::Add:
    return "ADD";
  case Op::Sub:
    return "SUB";
  case Op::Mul:
    return "MUL";
  case Op::Div:
    return "DIV";
  case Op::Not:
    return "NOT";
  case Op::Equal:
    return "EQUAL";
  case Op::NotEqual:
    return "NOT_EQUAL";
  case Op::Greater:
    return "GREATER";
  case Op::Less:
    return "LESS";
  case Op::Jump:
    return "JUMP";
  case Op::JumpIfFalse:
    return "JUMP_IF_FALSE";
  case Op::Call:
    return "CALL";
  case Op::CallNative:
    return "CALL_NATIVE";
  case Op::Return:
    return "RETURN";
  case Op::Print:
    return "PRINT";
  case Op::PrintNl:
    return "PRINT_NL";
  case Op::MakeList:
    return "MAKE_LIST";
  case Op::ListElement:
    return "LIST_ELEMENT";
  case Op::TextCharacter:
    return "TEXT_CHARACTER";
  case Op::MakeRecord:
    return "MAKE_RECORD";
  case Op::RecordField:
    return "RECORD_FIELD";
  case Op::ListAppend:
    return "LIST_APPEND";
  case Op::ListRemove:
    return "LIST_REMOVE";
  case Op::Pop:
    return "POP";
  case Op::Pow:
    return "POW";
  case Op::Rem:
    return "REM";
  case Op::Neg:
    return "NEG";
  case Op::Halt:
    return "HALT";
  case Op::ListSet:
    return "LIST_SET";
  case Op::RecordSet:
    return "RECORD_SET";
  case Op::MakeShape:
    return "MAKE_SHAPE";
  case Op::CallMethod:
    return "CALL_METHOD";
  case Op::ListFilter:
    return "LIST_FILTER";
  case Op::ListMap:
    return "LIST_MAP";
  case Op::ListSort:
    return "LIST_SORT";
  case Op::ListFind:
    return "LIST_FIND";
  case Op::ListFindIndex:
    return "LIST_FIND_INDEX";
  case Op::ListIndexOf:
    return "LIST_INDEX";
  case Op::ListContains:
    return "LIST_CONTAINS";
  case Op::ListReverse:
    return "LIST_REVERSE";
  case Op::ListConcat:
    return "LIST_CONCAT";
  case Op::ListUnique:
    return "LIST_UNIQUE";
  case Op::ListFold:
    return "LIST_FOLD";
  case Op::ListEvery:
    return "LIST_EVERY";
  case Op::ListSome:
    return "LIST_SOME";
  case Op::ExpectBool:
    return "EXPECT_BOOL";
  case Op::RejectZero:
    return "REJECT_ZERO";
  case Op::MakeMap:
    return "MAKE_MAP";
  case Op::MapGet:
    return "MAP_GET";
  case Op::MapSet:
    return "MAP_SET";
  case Op::MapRemove:
    return "MAP_REMOVE";
  case Op::MapKeys:
    return "MAP_KEYS";
  case Op::MapHas:
    return "MAP_HAS";
  }
  return "OP";
}

[[nodiscard]] const char *schoolNativeName(std::uint32_t id) {
  if (id < static_cast<std::uint32_t>(NativeId::E) ||
      id > static_cast<std::uint32_t>(NativeId::Percent)) {
    return nullptr;
  }
  switch (static_cast<NativeId>(id)) {
  case NativeId::E:
    return "е";
  case NativeId::Sin:
    return "синус";
  case NativeId::Cos:
    return "косинус";
  case NativeId::Tan:
    return "тангенс";
  case NativeId::Cot:
    return "котангенс";
  case NativeId::Asin:
    return "арксинус";
  case NativeId::Acos:
    return "арккосинус";
  case NativeId::Atan:
    return "арктангенс";
  case NativeId::Acot:
    return "арккотангенс";
  case NativeId::Radians:
    return "радіани";
  case NativeId::Degrees:
    return "градуси";
  case NativeId::Exp:
    return "експонента";
  case NativeId::Ln:
    return "натуральний-логарифм";
  case NativeId::Log10:
    return "десятковий-логарифм";
  case NativeId::Log:
    return "логарифм";
  case NativeId::Root:
    return "корінь";
  case NativeId::Gcd:
    return "нсд";
  case NativeId::Lcm:
    return "нск";
  case NativeId::Factorial:
    return "факторіал";
  case NativeId::Permutations:
    return "перестановки";
  case NativeId::Combinations:
    return "комбінації";
  case NativeId::Arrangements:
    return "розміщення";
  case NativeId::Sign:
    return "знак";
  case NativeId::Hypot:
    return "гіпотенуза";
  case NativeId::Mean:
    return "середнє";
  case NativeId::Percent:
    return "відсоток";
  default:
    return nullptr;
  }
}

[[nodiscard]] std::string showConstant(const Constant &constant) {
  switch (constant.kind) {
  case ConstKind::Empty:
    return "порожнє";
  case ConstKind::Bool:
    return constant.flag ? "так" : "ні";
  case ConstKind::Number:
    return showNumber(constant.number);
  case ConstKind::String:
    return "«" + constant.text + "»";
  }
  return "";
}

[[nodiscard]] std::string operand(const CompiledProgram &program, const Chunk &chunk,
                                  const Instruction &instruction) {
  switch (instruction.op) {
  case Op::Const:
    if (instruction.a < chunk.constants.size()) {
      return std::format("{}  {}", instruction.a, showConstant(chunk.constants[instruction.a]));
    }
    return std::to_string(instruction.a);
  case Op::LoadLocal:
  case Op::StoreLocal: {
    const std::uint32_t original = instruction.b == 0 ? instruction.a : instruction.b - 1;
    if (original < chunk.localNames.size() && !chunk.localNames[original].empty()) {
      if (chunk.localNames[original].front() == '$') {
        return std::format("{}  <службове>", instruction.a);
      }
      return std::format("{}  {}", instruction.a, chunk.localNames[original]);
    }
    return std::to_string(instruction.a);
  }
  case Op::LoadGlobal:
  case Op::StoreGlobal:
    if (instruction.a < program.globalNames.size()) {
      if (!program.globalNames[instruction.a].empty() &&
          program.globalNames[instruction.a].front() == '$') {
        return std::format("{}  <службове>", instruction.a);
      }
      return std::format("{}  {}", instruction.a, program.globalNames[instruction.a]);
    }
    return std::to_string(instruction.a);
  case Op::Jump:
  case Op::JumpIfFalse:
  case Op::MakeList:
    return std::to_string(instruction.a);
  case Op::MakeRecord:
    return std::to_string(instruction.a);
  case Op::RecordField:
    if (instruction.a < chunk.fieldReferences.size()) {
      return std::format("{}  {}", instruction.a, chunk.fieldReferences[instruction.a].spelling);
    }
    return std::to_string(instruction.a);
  case Op::Call:
    if (instruction.a < program.functions.size()) {
      return std::format("{}  {}  argc {}", instruction.a, program.functions[instruction.a].name,
                         instruction.b);
    }
    return std::format("{}  argc {}", instruction.a, instruction.b);
  case Op::CallNative: {
    if (instruction.a == static_cast<std::uint32_t>(NativeId::Read)) {
      const char *mode = instruction.b == 1 ? "число" : instruction.b == 2 ? "логічне" : "текст";
      return std::format("{}  прочитати  {}", instruction.a, mode);
    }
    if (const char *school = schoolNativeName(instruction.a)) {
      return std::format("{}  {}  argc {}", instruction.a, school, instruction.b);
    }
    const char *name =
      instruction.a == static_cast<std::uint32_t>(NativeId::Length)        ? "довжина"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Read)        ? "прочитати"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Count)       ? "кількість"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Text)        ? "текст"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Number)      ? "число"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Round)       ? "округлити"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Remainder)   ? "остача"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Abs)         ? "модуль"
      : instruction.a == static_cast<std::uint32_t>(NativeId::ReadFile)    ? "прочитати файл"
      : instruction.a == static_cast<std::uint32_t>(NativeId::AppendFile)  ? "записати"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Now)         ? "зараз"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Sqrt)        ? "квадратний-корінь"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Min)         ? "мінімум"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Max)         ? "максимум"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Floor)       ? "донизу"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Ceil)        ? "догори"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Pi)          ? "пі"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Random)      ? "випадкове"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Seed)        ? "сіяти"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Slice)       ? "підрядок"
      : instruction.a == static_cast<std::uint32_t>(NativeId::ReplaceText) ? "замінити"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Split)       ? "розділити"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Upper)       ? "великими"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Lower)       ? "малими"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Starts)      ? "починається"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Ends)        ? "закінчується"
      : instruction.a == static_cast<std::uint32_t>(NativeId::PenDown)     ? "опустити"
      : instruction.a == static_cast<std::uint32_t>(NativeId::PenUp)       ? "підняти"
      : instruction.a == static_cast<std::uint32_t>(NativeId::PenColor)    ? "колір"
      : instruction.a == static_cast<std::uint32_t>(NativeId::PenWidth)    ? "товщина"
      : instruction.a == static_cast<std::uint32_t>(NativeId::PenCanvas)   ? "полотно"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Forward)     ? "уперед"
      : instruction.a == static_cast<std::uint32_t>(NativeId::Back)        ? "назад"
      : instruction.a == static_cast<std::uint32_t>(NativeId::TurnRight)   ? "праворуч"
      : instruction.a == static_cast<std::uint32_t>(NativeId::TurnLeft)    ? "ліворуч"
      : instruction.a == static_cast<std::uint32_t>(NativeId::PenHome)     ? "додому"
      : instruction.a == static_cast<std::uint32_t>(NativeId::PenClear)    ? "очистити"
                                                                           : "дія";
    return std::format("{}  {}  argc {}", instruction.a, name, instruction.b);
  }
  case Op::RecordSet:
    if (instruction.a < chunk.fieldReferences.size()) {
      return std::format("{}  {}", instruction.a, chunk.fieldReferences[instruction.a].spelling);
    }
    return std::to_string(instruction.a);
  case Op::MakeShape:
    if (instruction.b < program.shapes.size()) {
      return std::format("{}  {}", instruction.b, program.shapes[instruction.b].name);
    }
    return std::to_string(instruction.b);
  case Op::CallMethod:
    if (instruction.a < program.methodNames.size()) {
      return std::format("{}  {}  argc {}", instruction.a,
                         program.methodNames[instruction.a].spelling, instruction.b);
    }
    return std::format("{}  argc {}", instruction.a, instruction.b);
  case Op::ListFilter:
  case Op::ListMap:
  case Op::ListSort:
  case Op::ListFind:
  case Op::ListFindIndex:
  case Op::ListFold:
  case Op::ListEvery:
  case Op::ListSome: {
    const auto arity = instruction.b & kCallbackArityMask;
    const bool native = (instruction.b & kCallbackNative) != 0;
    if (!native && instruction.a < program.functions.size()) {
      return std::format("{}  {}  argc {}", instruction.a, program.functions[instruction.a].name,
                         arity);
    }
    return std::format("{}  argc {}", instruction.a, arity);
  }
  default:
    return "";
  }
}

[[nodiscard]] std::string showBytes(std::string_view bytes) {
  std::string hex;
  hex.reserve(bytes.size() * 3);
  for (const char symbol : bytes) {
    if (!hex.empty()) {
      hex.push_back(' ');
    }
    hex += std::format("{:02X}", static_cast<unsigned char>(symbol));
  }
  return hex;
}

void writeChunk(std::vector<ListingRow> &rows, const CompiledProgram &program, const Chunk &chunk,
                const std::string &title) {
  rows.push_back(ListingRow{"== " + title + " ==", {}});
  for (std::size_t index = 0; index < chunk.code.size(); ++index) {
    const Instruction &instruction = chunk.code[index];
    std::string hex = showBytes(encodeInstructionBytes(instruction));
    if (instruction.op == Op::Const && instruction.a < chunk.constants.size()) {
      hex += "  ";
      hex += showBytes(encodeConstantBytes(chunk.constants[instruction.a]));
    }
    rows.push_back(ListingRow{std::format("{:04}  {:<14} {:<24} ; рядок {}, діапазон {}:{}-{}:{}",
                                          index, opName(instruction.op),
                                          operand(program, chunk, instruction), instruction.line,
                                          instruction.span.startLine, instruction.span.startColumn,
                                          instruction.span.endLine, instruction.span.endColumn),
                              std::move(hex)});
  }
}

} // namespace

std::vector<ListingRow> bytecodeRows(const CompiledProgram &program) {
  std::vector<ListingRow> rows;
  writeChunk(rows, program, program.main, "програма");
  for (const CompiledFunction &function : program.functions) {
    writeChunk(rows, program, function.chunk,
               "дія " + function.name + " (" + std::to_string(function.arity) + ")");
  }
  return rows;
}

std::string disassemble(const CompiledProgram &program) {
  std::string out;
  for (const ListingRow &row : bytecodeRows(program)) {
    out += row.text;
    out.push_back('\n');
  }
  return out;
}

} // namespace ngl::core
