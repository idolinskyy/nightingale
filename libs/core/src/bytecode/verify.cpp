#include "internal/pipeline.hpp"

#include <cstdint>
#include <vector>

namespace ngl::core {
namespace {

constexpr std::uint32_t kMaxCount = 1'000'000;
constexpr int kMaxStack = 1'000'000;

struct Effect {
  int pops = 0;
  int pushes = 0;
  int peek = 0;
};

[[nodiscard]] bool nativeArityOk(std::uint32_t id, std::uint32_t argc) {
  if (id > static_cast<std::uint32_t>(NativeId::Percent)) {
    return false;
  }
  switch (static_cast<NativeId>(id)) {
  case NativeId::Read:
    return argc <= 2;
  case NativeId::Round:
    return argc == 1 || argc == 2;
  case NativeId::Random:
    return argc == 0 || argc == 2;
  case NativeId::Length:
  case NativeId::Count:
  case NativeId::Text:
  case NativeId::Number:
  case NativeId::Abs:
  case NativeId::ReadFile:
  case NativeId::Sqrt:
  case NativeId::Floor:
  case NativeId::Ceil:
  case NativeId::Seed:
  case NativeId::Upper:
  case NativeId::Lower:
  case NativeId::PenColor:
  case NativeId::Forward:
  case NativeId::Back:
  case NativeId::TurnRight:
  case NativeId::TurnLeft:
  case NativeId::PenWidth:
  case NativeId::Sin:
  case NativeId::Cos:
  case NativeId::Tan:
  case NativeId::Cot:
  case NativeId::Asin:
  case NativeId::Acos:
  case NativeId::Atan:
  case NativeId::Acot:
  case NativeId::Radians:
  case NativeId::Degrees:
  case NativeId::Exp:
  case NativeId::Ln:
  case NativeId::Log10:
  case NativeId::Factorial:
  case NativeId::Permutations:
  case NativeId::Sign:
  case NativeId::Mean:
    return argc == 1;
  case NativeId::Remainder:
  case NativeId::AppendFile:
  case NativeId::Min:
  case NativeId::Max:
  case NativeId::Split:
  case NativeId::Starts:
  case NativeId::Ends:
  case NativeId::PenCanvas:
  case NativeId::Log:
  case NativeId::Root:
  case NativeId::Gcd:
  case NativeId::Lcm:
  case NativeId::Combinations:
  case NativeId::Arrangements:
  case NativeId::Hypot:
  case NativeId::Percent:
    return argc == 2;
  case NativeId::Slice:
  case NativeId::ReplaceText:
    return argc == 3;
  case NativeId::Now:
  case NativeId::Pi:
  case NativeId::PenDown:
  case NativeId::PenUp:
  case NativeId::PenHome:
  case NativeId::PenClear:
  case NativeId::E:
    return argc == 0;
  }
  return false;
}

[[nodiscard]] bool callbackOk(const Instruction &instruction, const CompiledProgram &program,
                              std::uint32_t minimum, std::uint32_t maximum) {
  const std::uint32_t arity = instruction.b & kCallbackArityMask;
  if (arity < minimum || arity > maximum) {
    return false;
  }
  if ((instruction.b & kCallbackNative) != 0) {
    return nativeArityOk(instruction.a, arity);
  }
  if (instruction.a >= program.functions.size()) {
    return false;
  }
  return program.functions[instruction.a].arity == static_cast<int>(arity);
}

[[nodiscard]] bool operandsTyped(const Instruction &instruction, const Chunk &chunk,
                                 const CompiledProgram &program) {
  switch (instruction.op) {
  case Op::Call:
    return instruction.a < program.functions.size() &&
           instruction.b == static_cast<std::uint32_t>(program.functions[instruction.a].arity);
  case Op::CallNative:
    return nativeArityOk(instruction.a, instruction.b);
  case Op::CallMethod:
    return instruction.a < program.methodNames.size() && instruction.b <= kMaxCount;
  case Op::MakeShape:
    return instruction.a < chunk.recordFields.size() && instruction.b < program.shapes.size();
  case Op::MakeRecord:
    return instruction.a < chunk.recordFields.size();
  case Op::MakeList:
  case Op::MakeMap:
    return instruction.a <= kMaxCount;
  case Op::ListFilter:
  case Op::ListMap:
  case Op::ListFind:
  case Op::ListFindIndex:
  case Op::ListEvery:
  case Op::ListSome:
    return callbackOk(instruction, program, 1, 2);
  case Op::ListSort:
    return callbackOk(instruction, program, 2, 2);
  case Op::ListFold:
    return callbackOk(instruction, program, 2, 3);
  default:
    return true;
  }
}

[[nodiscard]] bool instructionEffect(const Instruction &instruction, const Chunk &chunk,
                                     Effect &effect) {
  effect = {};
  switch (instruction.op) {
  case Op::Const:
  case Op::LoadLocal:
  case Op::LoadGlobal:
    effect.pushes = 1;
    return true;
  case Op::StoreLocal:
  case Op::StoreGlobal:
  case Op::Pop:
  case Op::Print:
  case Op::Return:
    effect.pops = 1;
    return true;
  case Op::Add:
  case Op::Sub:
  case Op::Mul:
  case Op::Div:
  case Op::Pow:
  case Op::Rem:
  case Op::Equal:
  case Op::NotEqual:
  case Op::Greater:
  case Op::Less:
  case Op::ListElement:
  case Op::TextCharacter:
  case Op::ListAppend:
  case Op::ListRemove:
  case Op::RecordSet:
  case Op::ListConcat:
  case Op::ListIndexOf:
  case Op::ListContains:
    effect.pops = 2;
    effect.pushes = instruction.op == Op::ListAppend || instruction.op == Op::ListRemove ||
                        instruction.op == Op::RecordSet
                      ? 0
                      : 1;
    return true;
  case Op::RecordField:
    effect.pops = 1;
    effect.pushes = 1;
    return true;
  case Op::Not:
  case Op::Neg:
    effect.pops = 1;
    effect.pushes = 1;
    return true;
  case Op::Jump:
  case Op::PrintNl:
  case Op::Halt:
    return true;
  case Op::JumpIfFalse:
  case Op::ExpectBool:
  case Op::RejectZero:
    effect.peek = 1;
    return true;
  case Op::Call:
    effect.pops = static_cast<int>(instruction.b);
    effect.pushes = 1;
    return instruction.b <= kMaxCount;
  case Op::CallNative:
    effect.pops = instruction.a == static_cast<std::uint32_t>(NativeId::Read)
                    ? 0
                    : static_cast<int>(instruction.b);
    effect.pushes = 1;
    return instruction.b <= kMaxCount;
  case Op::CallMethod:
    if (instruction.b > kMaxCount) {
      return false;
    }
    effect.pops = static_cast<int>(instruction.b) + 1;
    effect.pushes = 1;
    return true;
  case Op::MakeList:
    effect.pops = static_cast<int>(instruction.a);
    effect.pushes = 1;
    return true;
  case Op::MakeMap:
    if (instruction.a > kMaxCount) {
      return false;
    }
    effect.pops = static_cast<int>(instruction.a) * 2;
    effect.pushes = 1;
    return true;
  case Op::MapGet:
  case Op::MapHas:
    effect.pops = 2;
    effect.pushes = 1;
    return true;
  case Op::MapSet:
    effect.pops = 3;
    return true;
  case Op::MapRemove:
    effect.pops = 2;
    return true;
  case Op::MapKeys:
    effect.pops = 1;
    effect.pushes = 1;
    return true;
  case Op::MakeRecord:
  case Op::MakeShape:
    if (instruction.a >= chunk.recordFields.size()) {
      return false;
    }
    effect.pops = static_cast<int>(chunk.recordFields[instruction.a].size());
    effect.pushes = 1;
    return true;
  case Op::ListSet:
    effect.pops = 3;
    return true;
  case Op::ListFilter:
  case Op::ListMap:
  case Op::ListSort:
  case Op::ListFind:
  case Op::ListFindIndex:
  case Op::ListReverse:
  case Op::ListUnique:
  case Op::ListEvery:
  case Op::ListSome:
    effect.pops = 1;
    effect.pushes = 1;
    return true;
  case Op::ListFold:
    effect.pops = (instruction.b & kCallbackStart) != 0 ? 2 : 1;
    effect.pushes = 1;
    return true;
  }
  return false;
}

[[nodiscard]] bool chunkStackOk(const Chunk &chunk) {
  const std::size_t count = chunk.code.size();
  std::vector<int> height(count + 1, -1);
  std::vector<std::size_t> work;
  height[0] = 0;
  work.push_back(0);
  while (!work.empty()) {
    const std::size_t position = work.back();
    work.pop_back();
    if (position >= count) {
      continue;
    }
    Effect effect;
    if (!instructionEffect(chunk.code[position], chunk, effect)) {
      return false;
    }
    const int before = height[position];
    if (before < effect.pops || before < effect.peek) {
      return false;
    }
    const int after = before - effect.pops + effect.pushes;
    if (after < 0 || after > kMaxStack) {
      return false;
    }
    const auto visit = [&](std::size_t next) {
      if (next > count) {
        return false;
      }
      if (height[next] < 0) {
        height[next] = after;
        if (next < count) {
          work.push_back(next);
        }
        return true;
      }
      return height[next] == after;
    };
    const Instruction &instruction = chunk.code[position];
    if (instruction.op == Op::Jump) {
      if (!visit(instruction.a)) {
        return false;
      }
      continue;
    }
    if (instruction.op == Op::JumpIfFalse) {
      if (!visit(instruction.a) || !visit(position + 1)) {
        return false;
      }
      continue;
    }
    if (instruction.op == Op::Return || instruction.op == Op::Halt) {
      continue;
    }
    if (!visit(position + 1)) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] bool chunkVerified(const Chunk &chunk, const CompiledProgram &program) {
  for (const Instruction &instruction : chunk.code) {
    if (!operandsTyped(instruction, chunk, program)) {
      return false;
    }
  }
  return chunkStackOk(chunk);
}

} // namespace

bool programVerified(const CompiledProgram &program) {
  if (!chunkVerified(program.main, program)) {
    return false;
  }
  for (const CompiledFunction &function : program.functions) {
    if (!chunkVerified(function.chunk, program)) {
      return false;
    }
  }
  return true;
}

} // namespace ngl::core
