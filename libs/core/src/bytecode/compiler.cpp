#include "internal/pipeline.hpp"

#include "core/parser.hpp"
#include "internal/names.hpp"
#include "internal/unicode.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <unordered_set>
#include <utility>

namespace ngl::core {
namespace {

struct Local {
  std::string name;
  std::string key;
  std::uint32_t slot = 0;
  bool visible = true;
  bool shadow = false;
  int activeLoop = -1;
  int line = 1;
};

struct GlobalBinding {
  bool visible = true;
  bool shadow = false;
  int activeLoop = -1;
  int line = 1;
};

struct LoopJumps {
  std::vector<std::uint32_t> breaks;
  std::vector<std::uint32_t> continues;
};

struct SpanScope {
  SourceSpan &current;
  SourceSpan previous;

  SpanScope(SourceSpan &target, SourceSpan next) : current(target), previous(target) {
    current = next;
  }
  ~SpanScope() { current = previous; }
};

enum class BindingKind { Missing, Ambiguous, Local, Global, Function, Native };

struct NameSite {
  std::string name;
  int line = 1;
};

struct Binding {
  Binding() = default;
  Binding(BindingKind kindIn, std::uint32_t indexIn, int arityIn, std::string nameIn,
          std::vector<NameSite> candidatesIn = {})
      : kind(kindIn), index(indexIn), arity(arityIn), name(std::move(nameIn)),
        candidates(std::move(candidatesIn)) {}

  BindingKind kind = BindingKind::Missing;
  std::uint32_t index = 0;
  int arity = 0;
  std::string name;
  std::vector<NameSite> candidates;
};

std::uint32_t reuseLocalSlots(Chunk &chunk, std::uint32_t slotCount, std::uint32_t parameterCount) {
  if (slotCount <= parameterCount || chunk.code.empty()) {
    return slotCount;
  }
  const std::size_t count = chunk.code.size();
  if (count > 10000 || slotCount > 4096 || count > 2000000 / slotCount) {
    return slotCount;
  }
  std::vector<std::vector<bool>> live(count, std::vector<bool>(slotCount, false));
  const auto outgoing = [&](std::size_t position) {
    std::vector<bool> result(slotCount, false);
    const Instruction &instruction = chunk.code[position];
    const auto merge = [&](std::size_t next) {
      if (next < count) {
        for (std::size_t slot = 0; slot < slotCount; ++slot) {
          result[slot] = result[slot] || live[next][slot];
        }
      }
    };
    if (instruction.op == Op::Jump || instruction.op == Op::JumpIfFalse) {
      merge(instruction.a);
    }
    if (instruction.op != Op::Jump && instruction.op != Op::Return && instruction.op != Op::Halt) {
      merge(position + 1);
    }
    return result;
  };
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t position = count; position-- > 0;) {
      auto incoming = outgoing(position);
      const Instruction &instruction = chunk.code[position];
      if (instruction.op == Op::StoreLocal && instruction.a < slotCount) {
        incoming[instruction.a] = false;
      } else if (instruction.op == Op::LoadLocal && instruction.a < slotCount) {
        incoming[instruction.a] = true;
      }
      if (incoming != live[position]) {
        live[position] = std::move(incoming);
        changed = true;
      }
    }
  }
  std::vector<std::unordered_set<std::uint32_t>> conflicts(slotCount);
  const auto conflict = [&](std::uint32_t left, std::uint32_t right) {
    if (left != right) {
      conflicts[left].insert(right);
      conflicts[right].insert(left);
    }
  };
  for (std::uint32_t left = 0; left < slotCount; ++left) {
    if (!live.front()[left]) {
      continue;
    }
    for (std::uint32_t right = left + 1; right < slotCount; ++right) {
      if (live.front()[right]) {
        conflict(left, right);
      }
    }
  }
  for (std::size_t position = 0; position < count; ++position) {
    const Instruction &instruction = chunk.code[position];
    if (instruction.op != Op::StoreLocal || instruction.a >= slotCount) {
      continue;
    }
    const auto after = outgoing(position);
    for (std::uint32_t slot = 0; slot < slotCount; ++slot) {
      if (after[slot]) {
        conflict(instruction.a, slot);
      }
    }
  }
  std::vector<std::uint32_t> mapping(slotCount, noFieldId);
  for (std::uint32_t slot = 0; slot < parameterCount; ++slot) {
    mapping[slot] = slot;
  }
  std::uint32_t used = parameterCount;
  for (std::uint32_t slot = parameterCount; slot < slotCount; ++slot) {
    std::uint32_t candidate = parameterCount;
    for (;; ++candidate) {
      bool available = true;
      for (const std::uint32_t neighbor : conflicts[slot]) {
        if (mapping[neighbor] == candidate) {
          available = false;
          break;
        }
      }
      if (available) {
        break;
      }
    }
    mapping[slot] = candidate;
    used = std::max(used, candidate + 1);
  }
  for (Instruction &instruction : chunk.code) {
    if ((instruction.op == Op::LoadLocal || instruction.op == Op::StoreLocal) &&
        instruction.a < slotCount) {
      instruction.b = instruction.a + 1;
      instruction.a = mapping[instruction.a];
    }
  }
  return used;
}

[[nodiscard]] bool readSourceFile(const std::filesystem::path &path, std::string &source) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    return false;
  }
  source.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
  if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF &&
      static_cast<unsigned char>(source[1]) == 0xBB &&
      static_cast<unsigned char>(source[2]) == 0xBF) {
    source.erase(0, 3);
  }
  return true;
}

[[nodiscard]] Binding lookupSchoolNative(const std::string &folded, const std::string &key) {
  struct Entry {
    const char *spelling;
    NativeId id;
    int arity;
    bool inflect;
  };
  static constexpr Entry entries[] = {
    {"е", NativeId::E, 0, false},
    {"синус", NativeId::Sin, 1, true},
    {"косинус", NativeId::Cos, 1, true},
    {"тангенс", NativeId::Tan, 1, true},
    {"котангенс", NativeId::Cot, 1, true},
    {"арксинус", NativeId::Asin, 1, true},
    {"арккосинус", NativeId::Acos, 1, true},
    {"арктангенс", NativeId::Atan, 1, true},
    {"арккотангенс", NativeId::Acot, 1, true},
    {"радіани", NativeId::Radians, 1, true},
    {"градуси", NativeId::Degrees, 1, true},
    {"експонента", NativeId::Exp, 1, true},
    {"натуральний-логарифм", NativeId::Ln, 1, false},
    {"десятковий-логарифм", NativeId::Log10, 1, false},
    {"логарифм", NativeId::Log, 2, true},
    {"корінь", NativeId::Root, 2, true},
    {"нсд", NativeId::Gcd, 2, false},
    {"нск", NativeId::Lcm, 2, false},
    {"факторіал", NativeId::Factorial, 1, true},
    {"перестановки", NativeId::Permutations, 1, true},
    {"комбінації", NativeId::Combinations, 2, true},
    {"розміщення", NativeId::Arrangements, 2, true},
    {"знак", NativeId::Sign, 1, true},
    {"гіпотенуза", NativeId::Hypot, 2, true},
    {"середнє", NativeId::Mean, 1, true},
    {"відсоток", NativeId::Percent, 2, true},
  };
  for (const Entry &entry : entries) {
    if (folded == entry.spelling) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(entry.id), entry.arity,
                     entry.spelling};
    }
  }
  for (const Entry &entry : entries) {
    if (entry.inflect && key == nounKey(entry.spelling)) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(entry.id), entry.arity,
                     entry.spelling};
    }
  }
  return {};
}

class Compiler {
public:
  Compiler(const std::vector<CompiledFunction> *previousFunctions,
           const std::vector<std::string> *previousGlobals,
           const std::vector<std::string> *previousFieldSymbols, bool echo,
           std::string entryPath = {}, const std::vector<RecordShape> *previousShapes = nullptr,
           const std::vector<FieldName> *previousMethodNames = nullptr)
      : echo_(echo), entryPath_(std::move(entryPath)) {
    if (previousFunctions != nullptr) {
      program_.functions = *previousFunctions;
    }
    if (previousGlobals != nullptr) {
      program_.globalNames = *previousGlobals;
    }
    globalBindings_.resize(program_.globalNames.size());
    if (previousFieldSymbols != nullptr) {
      program_.fieldSymbols = *previousFieldSymbols;
    }
    if (previousShapes != nullptr) {
      program_.shapes = *previousShapes;
    }
    if (previousMethodNames != nullptr) {
      program_.methodNames = *previousMethodNames;
    }
    shapeDefaults_.assign(program_.shapes.size(), nullptr);
    chunk_ = &program_.main;
  }

  CompileResult compile(const ProgramAst &ast) {
    currentOrigin_ = entryPath_;
    program_.files = {currentOrigin_};
    currentFileId_ = 0;
    if (!currentOrigin_.empty()) {
      includeStack_.push_back(currentOrigin_);
    }
    for (const auto &statement : ast.statements) {
      if (!statement) {
        continue;
      }
      if (statement->kind == StmtKind::Func) {
        hoist(*statement);
      } else if (statement->kind == StmtKind::Template) {
        hoistTemplate(*statement);
      }
    }
    bindShapeDefaults(ast.statements);
    for (const auto &statement : ast.statements) {
      if (statement) {
        compileStmt(*statement, true);
      }
    }
    emit(Op::Halt, 0, 0, 1, 1);
    CompileResult result;
    result.program = std::move(program_);
    result.diagnostics = std::move(diagnostics_);
    result.symbols = std::move(includedSymbols_);
    result.includeSites = std::move(includeSites_);
    result.ok = result.diagnostics.empty();
    return result;
  }

private:
  CompiledProgram program_;
  std::vector<Diagnostic> diagnostics_;
  bool echo_ = false;
  bool inFunction_ = false;
  bool canvasSeen_ = false;
  std::string entryPath_;
  std::string currentOrigin_;
  std::uint32_t currentFileId_ = 0;
  std::vector<std::string> includeStack_;
  std::unordered_set<std::string> included_;
  std::vector<Symbol> includedSymbols_;
  std::vector<IncludeSite> includeSites_;
  Chunk *chunk_ = nullptr;
  std::vector<Local> locals_;
  std::vector<GlobalBinding> globalBindings_;
  std::uint32_t localCount_ = 0;
  int tempSerial_ = 0;
  std::vector<LoopJumps> loops_;
  NameResolver names_;
  SourceSpan currentSpan_;
  std::vector<const Expr *> shapeDefaults_;
  std::unordered_set<const Stmt *> shapeLets_;

  void fail(int line, int column, const std::string &message) {
    if (diagnostics_.size() < 20) {
      Diagnostic diagnostic{message, line, column, currentSpan_};
      diagnostic.path = currentOrigin_;
      diagnostics_.push_back(std::move(diagnostic));
    }
  }

  std::uint32_t emit(Op op, std::uint32_t a, std::uint32_t b, int line, int column) {
    Instruction instruction;
    instruction.op = op;
    instruction.a = a;
    instruction.b = b;
    instruction.line = line;
    instruction.column = column;
    instruction.span = currentSpan_;
    instruction.file = currentFileId_;
    chunk_->code.push_back(instruction);
    return static_cast<std::uint32_t>(chunk_->code.size() - 1);
  }

  void patch(std::uint32_t ip) {
    chunk_->code[ip].a = static_cast<std::uint32_t>(chunk_->code.size());
  }

  void rememberLocal(std::uint32_t slot, const std::string &name) {
    if (chunk_->localNames.size() <= slot) {
      chunk_->localNames.resize(static_cast<std::size_t>(slot) + 1);
    }
    chunk_->localNames[slot] = name;
  }

  [[nodiscard]] int findFunction(const std::string &name) const {
    const std::string key = nounKey(name);
    for (std::size_t index = 0; index < program_.functions.size(); ++index) {
      if (program_.functions[index].key == key) {
        return static_cast<int>(index);
      }
    }
    return -1;
  }

  [[nodiscard]] bool isBuiltinKey(const std::string &key) const {
    return key == lengthKey() || key == readKey();
  }

  [[nodiscard]] static std::string argumentWord(int count) {
    const int mod10 = count % 10;
    const int mod100 = count % 100;
    if (mod10 == 1 && mod100 != 11) {
      return "аргумент";
    }
    if (mod10 >= 2 && mod10 <= 4 && (mod100 < 12 || mod100 > 14)) {
      return "аргументи";
    }
    return "аргументів";
  }

  void hoist(const Stmt &statement) {
    const SpanScope span(currentSpan_, statement.span);
    if (statement.params.size() > 255) {
      fail(statement.line, statement.column, "Забагато параметрів у дії «" + statement.name + "».");
    }
    std::vector<std::string> seen;
    for (const std::string &param : statement.params) {
      const std::string key = nounKey(param);
      if (isBuiltinKey(key)) {
        fail(statement.line, statement.column, "«" + param + "» є вбудованою назвою.");
      }
      for (const std::string &previous : seen) {
        if (nounKey(previous) == key) {
          fail(statement.line, statement.column, "Параметр «" + param + "» повторюється.");
        }
      }
      seen.push_back(param);
    }

    const std::string key = nounKey(statement.name);
    if (isBuiltinKey(key)) {
      fail(statement.line, statement.column, "«" + statement.name + "» є вбудованою назвою.");
      return;
    }
    for (const std::string &global : program_.globalNames) {
      if (!global.empty() && global.front() != '$' && nounKey(global) == key) {
        fail(statement.line, statement.column, "Назва «" + statement.name + "» уже є значенням.");
        return;
      }
    }

    const int existing = findFunction(statement.name);
    if (existing >= 0) {
      CompiledFunction &function = program_.functions[static_cast<std::size_t>(existing)];
      if (function.origin != currentOrigin_) {
        const std::string where = function.origin.empty() ? "цій програмі" : function.origin;
        fail(statement.line, statement.column,
             "Дію «" + statement.name + "» уже оголошено у «" + where + "».");
        return;
      }
      function.name = statement.name;
      function.arity = static_cast<int>(statement.params.size());
      function.parameters = statement.params;
      function.chunk = {};
      function.localCount = 0;
      return;
    }

    CompiledFunction function;
    function.name = statement.name;
    function.origin = currentOrigin_;
    function.key = key;
    function.arity = static_cast<int>(statement.params.size());
    function.parameters = statement.params;
    function.line = statement.line;
    program_.functions.push_back(std::move(function));
  }

  [[nodiscard]] bool localHidden(std::size_t index) const {
    const std::string &key = locals_[index].key;
    for (std::size_t later = index + 1; later < locals_.size(); ++later) {
      if (locals_[later].visible && locals_[later].key == key) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] bool globalHidden(std::size_t index) const {
    if (index >= program_.globalNames.size()) {
      return true;
    }
    if (index < globalBindings_.size() && !globalBindings_[index].visible) {
      return true;
    }
    const std::string &name = program_.globalNames[index];
    if (name.empty() || name.front() == '$') {
      return true;
    }
    const std::string key = nounKey(name);
    for (std::size_t later = index + 1; later < program_.globalNames.size(); ++later) {
      if (later < globalBindings_.size() && !globalBindings_[later].visible) {
        continue;
      }
      const std::string &other = program_.globalNames[later];
      if (other.empty() || other.front() == '$') {
        continue;
      }
      if (nounKey(other) == key) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] Local *findLocal(const std::string &key) {
    for (std::size_t index = locals_.size(); index-- > 0;) {
      if (locals_[index].visible && !localHidden(index) && locals_[index].key == key) {
        return &locals_[index];
      }
    }
    return nullptr;
  }

  [[nodiscard]] int findGlobal(const std::string &key) const {
    for (std::size_t index = program_.globalNames.size(); index-- > 0;) {
      if (!globalHidden(index) && nounKey(program_.globalNames[index]) == key) {
        return static_cast<int>(index);
      }
    }
    return -1;
  }

  std::uint32_t pushLocal(const std::string &name, const std::string &key, bool visible,
                          bool shadow, int activeLoop, int line = 1) {
    Local local;
    local.name = name;
    local.key = key;
    local.slot = localCount_;
    local.visible = visible;
    local.shadow = shadow;
    local.activeLoop = activeLoop;
    local.line = line;
    locals_.push_back(local);
    rememberLocal(localCount_, name);
    const std::uint32_t slot = localCount_;
    ++localCount_;
    return slot;
  }

  std::uint32_t pushGlobal(const std::string &name, bool visible, bool shadow, int activeLoop,
                           int line = 1) {
    program_.globalNames.push_back(name);
    GlobalBinding binding;
    binding.visible = visible;
    binding.shadow = shadow;
    binding.activeLoop = activeLoop;
    binding.line = line;
    globalBindings_.push_back(binding);
    return static_cast<std::uint32_t>(program_.globalNames.size() - 1);
  }

  void noteReserved(const std::string &name, int line, int column) {
    const std::string key = nounKey(name);
    if (isBuiltinKey(key)) {
      fail(line, column, "«" + name + "» є вбудованою назвою.");
    }
    if (findFunction(name) >= 0) {
      fail(line, column, "Назва «" + name + "» уже є дією.");
    }
  }

  std::uint32_t declareTemp() {
    const std::string name = "$межа" + std::to_string(tempSerial_);
    ++tempSerial_;
    if (inFunction_) {
      return pushLocal(name, name, true, false, -1);
    }
    for (std::size_t index = 0; index < program_.globalNames.size(); ++index) {
      if (program_.globalNames[index] == name) {
        return static_cast<std::uint32_t>(index);
      }
    }
    return pushGlobal(name, true, false, -1);
  }

  std::uint32_t declareName(const std::string &name, int line, int column) {
    noteReserved(name, line, column);
    const std::string key = nounKey(name);
    if (inFunction_) {
      if (Local *existing = findLocal(key)) {
        return existing->slot;
      }
      return pushLocal(name, key, true, false, -1, line);
    }
    const int existing = findGlobal(key);
    if (existing >= 0) {
      return static_cast<std::uint32_t>(existing);
    }
    return pushGlobal(name, true, false, -1, line);
  }

  std::uint32_t declareLoopCounter(const std::string &name, int line, int column, int depth) {
    noteReserved(name, line, column);
    const std::string key = nounKey(name);
    if (inFunction_) {
      if (Local *existing = findLocal(key)) {
        if (existing->activeLoop >= 0) {
          return pushLocal(name, key, true, true, depth, line);
        }
        existing->activeLoop = depth;
        return existing->slot;
      }
      return pushLocal(name, key, true, false, depth, line);
    }
    const int existing = findGlobal(key);
    if (existing >= 0) {
      GlobalBinding &binding = globalBindings_[static_cast<std::size_t>(existing)];
      if (binding.activeLoop >= 0) {
        return pushGlobal(name, true, true, depth, line);
      }
      binding.activeLoop = depth;
      return static_cast<std::uint32_t>(existing);
    }
    return pushGlobal(name, true, false, depth, line);
  }

  void releaseLoop(int depth) {
    if (inFunction_) {
      std::erase_if(
        locals_, [depth](const Local &local) { return local.shadow && local.activeLoop == depth; });
      for (Local &local : locals_) {
        if (local.activeLoop == depth) {
          local.activeLoop = -1;
        }
      }
      return;
    }
    for (GlobalBinding &binding : globalBindings_) {
      if (binding.activeLoop != depth) {
        continue;
      }
      if (binding.shadow) {
        binding.visible = false;
      }
      binding.activeLoop = -1;
      binding.shadow = false;
    }
  }

  [[nodiscard]] static std::uint32_t readMode(const std::string &name) {
    const std::string folded = lowerUtf8(name);
    if (folded.find("число") != std::string::npos ||
        folded.find("кількість") != std::string::npos ||
        folded.find("індекс") != std::string::npos || folded.find("номер") != std::string::npos) {
      return 1;
    }
    if (folded.find("так") != std::string::npos || folded.find("ні") != std::string::npos ||
        folded.find("логіч") != std::string::npos || folded.find("прапор") != std::string::npos) {
      return 2;
    }
    return 0;
  }

  [[nodiscard]] bool bareRead(const Expr *expr) {
    if (expr == nullptr) {
      return false;
    }
    if (expr->kind != ExprKind::Name && !(expr->kind == ExprKind::Call && expr->kids.empty())) {
      return false;
    }
    const Binding binding = lookup(expr->text);
    return binding.kind == BindingKind::Native &&
           binding.index == static_cast<std::uint32_t>(NativeId::Read);
  }

  [[nodiscard]] std::string explainAmbiguity(const Binding &binding) const {
    std::string message = "Неоднозначне ім'я «" + binding.name + "».";
    if (binding.candidates.empty()) {
      return message;
    }
    message += " Збіглося з ";
    for (std::size_t index = 0; index < binding.candidates.size(); ++index) {
      if (index > 0) {
        message += "; ";
      }
      const NameSite &site = binding.candidates[index];
      message += "«" + site.name + "»";
      if (site.line > 0) {
        message += ", рядок " + std::to_string(site.line);
      }
    }
    message += ".";
    return message;
  }

  [[nodiscard]] Binding lookup(const std::string &name) {
    const std::string folded = lowerUtf8(name);
    if (folded == "прочитати файл") {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::ReadFile), 1,
                     "прочитати файл"};
    }
    const std::string key = nounKey(name);
    auto matchesExact = [&](const std::string &candidate) {
      return lowerUtf8(candidate) == folded;
    };
    auto matchesKey = [&](const std::string &candidate) { return nounKey(candidate) == key; };

    if (inFunction_) {
      const Local *exact = nullptr;
      const Local *fuzzy = nullptr;
      int fuzzyCount = 0;
      for (std::size_t index = 0; index < locals_.size(); ++index) {
        const Local &local = locals_[index];
        if (!local.visible || localHidden(index)) {
          continue;
        }
        if (matchesExact(local.name)) {
          exact = &local;
        } else if (matchesKey(local.name)) {
          fuzzy = &local;
          ++fuzzyCount;
        }
      }
      if (exact != nullptr) {
        return Binding{BindingKind::Local, exact->slot, 0, exact->name};
      }
      if (fuzzyCount > 1) {
        std::vector<NameSite> sites;
        for (std::size_t index = 0; index < locals_.size(); ++index) {
          const Local &local = locals_[index];
          if (local.visible && !localHidden(index) && matchesKey(local.name)) {
            sites.push_back(NameSite{local.name, local.line});
          }
        }
        return Binding{BindingKind::Ambiguous, 0, 0, name, std::move(sites)};
      }
      if (fuzzyCount == 1 && fuzzy != nullptr) {
        return Binding{BindingKind::Local, fuzzy->slot, 0, fuzzy->name};
      }
    }

    int globalExact = -1;
    int globalFuzzy = -1;
    int globalFuzzyCount = 0;
    for (std::size_t index = 0; index < program_.globalNames.size(); ++index) {
      const std::string &global = program_.globalNames[index];
      if (globalHidden(index)) {
        continue;
      }
      if (matchesExact(global)) {
        globalExact = static_cast<int>(index);
      } else if (matchesKey(global)) {
        globalFuzzy = static_cast<int>(index);
        ++globalFuzzyCount;
      }
    }
    if (globalExact >= 0) {
      return Binding{BindingKind::Global, static_cast<std::uint32_t>(globalExact), 0,
                     program_.globalNames[static_cast<std::size_t>(globalExact)]};
    }
    if (globalFuzzyCount > 1) {
      std::vector<NameSite> sites;
      for (std::size_t index = 0; index < program_.globalNames.size(); ++index) {
        if (!globalHidden(index) && matchesKey(program_.globalNames[index])) {
          const int line = index < globalBindings_.size() ? globalBindings_[index].line : 1;
          sites.push_back(NameSite{program_.globalNames[index], line});
        }
      }
      return Binding{BindingKind::Ambiguous, 0, 0, name, std::move(sites)};
    }
    if (globalFuzzyCount == 1) {
      return Binding{BindingKind::Global, static_cast<std::uint32_t>(globalFuzzy), 0,
                     program_.globalNames[static_cast<std::size_t>(globalFuzzy)]};
    }

    int functionExact = -1;
    int functionFuzzy = -1;
    int functionFuzzyCount = 0;
    for (std::size_t index = 0; index < program_.functions.size(); ++index) {
      const CompiledFunction &function = program_.functions[index];
      if (!function.key.empty() && function.key.front() == '$') {
        continue;
      }
      if (matchesExact(function.name)) {
        functionExact = static_cast<int>(index);
      } else if (matchesKey(function.name)) {
        functionFuzzy = static_cast<int>(index);
        ++functionFuzzyCount;
      }
    }
    if (functionExact >= 0) {
      const CompiledFunction &function =
        program_.functions[static_cast<std::size_t>(functionExact)];
      return Binding{BindingKind::Function, static_cast<std::uint32_t>(functionExact),
                     function.arity, function.name};
    }
    if (functionFuzzyCount > 1) {
      std::vector<NameSite> sites;
      for (std::size_t index = 0; index < program_.functions.size(); ++index) {
        const CompiledFunction &function = program_.functions[index];
        if (!function.key.empty() && function.key.front() == '$') {
          continue;
        }
        if (matchesKey(function.name)) {
          sites.push_back(NameSite{function.name, function.line});
        }
      }
      return Binding{BindingKind::Ambiguous, 0, 0, name, std::move(sites)};
    }
    if (functionFuzzyCount == 1) {
      const CompiledFunction &function =
        program_.functions[static_cast<std::size_t>(functionFuzzy)];
      return Binding{BindingKind::Function, static_cast<std::uint32_t>(functionFuzzy),
                     function.arity, function.name};
    }

    if (matchesExact("довжина") || key == lengthKey()) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Length), 1,
                     "довжина"};
    }
    if (matchesExact("прочитати") || key == readKey()) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Read), 0,
                     "прочитати"};
    }
    if (matchesExact("кількість")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Count), 1,
                     "кількість"};
    }
    if (matchesExact("текст")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Text), 1, "текст"};
    }
    if (matchesExact("число")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Number), 1, "число"};
    }
    if (matchesExact("округлити") || key == nounKey("округлити")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Round), 1,
                     "округлити"};
    }
    if (matchesExact("остача") || key == nounKey("остача")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Remainder), 2,
                     "остача"};
    }
    if (matchesExact("модуль") || key == nounKey("модуль")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Abs), 1, "модуль"};
    }
    if (matchesExact("записати") || key == nounKey("записати")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::AppendFile), 2,
                     "записати"};
    }
    if (matchesExact("зараз") || key == nounKey("зараз")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Now), 0, "зараз"};
    }
    if (matchesExact("квадратний-корінь")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Sqrt), 1,
                     "квадратний-корінь"};
    }
    if (matchesExact("мінімум") || key == nounKey("мінімум")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Min), 2, "мінімум"};
    }
    if (matchesExact("максимум") || key == nounKey("максимум")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Max), 2, "максимум"};
    }
    if (matchesExact("донизу") || key == nounKey("донизу")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Floor), 1, "донизу"};
    }
    if (matchesExact("догори") || key == nounKey("догори")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Ceil), 1, "догори"};
    }
    if (matchesExact("пі") || key == nounKey("пі")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Pi), 0, "пі"};
    }
    if (matchesExact("випадкове") || key == nounKey("випадкове")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Random), 0,
                     "випадкове"};
    }
    if (matchesExact("сіяти") || key == nounKey("сіяти")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Seed), 1, "сіяти"};
    }
    if (const Binding school = lookupSchoolNative(folded, key);
        school.kind != BindingKind::Missing) {
      return school;
    }
    if (matchesExact("підрядок") || key == nounKey("підрядок")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Slice), 3,
                     "підрядок"};
    }
    if (matchesExact("замінити") || key == nounKey("замінити")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::ReplaceText), 3,
                     "замінити"};
    }
    if (matchesExact("розділити") || key == nounKey("розділити")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Split), 2,
                     "розділити"};
    }
    if (matchesExact("великими") || key == nounKey("великими")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Upper), 1,
                     "великими"};
    }
    if (matchesExact("малими") || key == nounKey("малими")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Lower), 1, "малими"};
    }
    if (matchesExact("починається") || key == nounKey("починається")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Starts), 2,
                     "починається"};
    }
    if (matchesExact("закінчується") || key == nounKey("закінчується")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Ends), 2,
                     "закінчується"};
    }
    if (matchesExact("опустити")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::PenDown), 0,
                     "опустити"};
    }
    if (matchesExact("підняти")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::PenUp), 0,
                     "підняти"};
    }
    if (matchesExact("колір")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::PenColor), 1,
                     "колір"};
    }
    if (matchesExact("товщина")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::PenWidth), 1,
                     "товщина"};
    }
    if (matchesExact("полотно")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::PenCanvas), 2,
                     "полотно"};
    }
    if (matchesExact("уперед")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Forward), 1,
                     "уперед"};
    }
    if (matchesExact("назад")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::Back), 1, "назад"};
    }
    if (matchesExact("праворуч")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::TurnRight), 1,
                     "праворуч"};
    }
    if (matchesExact("ліворуч")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::TurnLeft), 1,
                     "ліворуч"};
    }
    if (matchesExact("додому")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::PenHome), 0,
                     "додому"};
    }
    if (matchesExact("очистити")) {
      return Binding{BindingKind::Native, static_cast<std::uint32_t>(NativeId::PenClear), 0,
                     "очистити"};
    }
    const Binding declared = lookupDictionary(name);
    if (declared.kind != BindingKind::Missing) {
      return declared;
    }
    return lookupNativeDictionary(name);
  }

  [[nodiscard]] Binding lookupNativeDictionary(const std::string &name) {
    struct NativeEntry {
      const char *name;
      NativeId id;
      int arity;
    };
    static constexpr NativeEntry entries[] = {
      {"довжина", NativeId::Length, 1},
      {"прочитати", NativeId::Read, 0},
      {"кількість", NativeId::Count, 1},
      {"текст", NativeId::Text, 1},
      {"число", NativeId::Number, 1},
      {"округлити", NativeId::Round, 1},
      {"остача", NativeId::Remainder, 2},
      {"модуль", NativeId::Abs, 1},
      {"записати", NativeId::AppendFile, 2},
      {"зараз", NativeId::Now, 0},
      {"мінімум", NativeId::Min, 2},
      {"максимум", NativeId::Max, 2},
      {"донизу", NativeId::Floor, 1},
      {"догори", NativeId::Ceil, 1},
      {"пі", NativeId::Pi, 0},
      {"випадкове", NativeId::Random, 0},
      {"сіяти", NativeId::Seed, 1},
      {"підрядок", NativeId::Slice, 3},
      {"замінити", NativeId::ReplaceText, 3},
      {"розділити", NativeId::Split, 2},
      {"великими", NativeId::Upper, 1},
      {"малими", NativeId::Lower, 1},
      {"починається", NativeId::Starts, 2},
      {"закінчується", NativeId::Ends, 2},
      {"синус", NativeId::Sin, 1},
      {"косинус", NativeId::Cos, 1},
      {"тангенс", NativeId::Tan, 1},
      {"котангенс", NativeId::Cot, 1},
      {"арксинус", NativeId::Asin, 1},
      {"арккосинус", NativeId::Acos, 1},
      {"арктангенс", NativeId::Atan, 1},
      {"арккотангенс", NativeId::Acot, 1},
      {"радіани", NativeId::Radians, 1},
      {"градуси", NativeId::Degrees, 1},
      {"експонента", NativeId::Exp, 1},
      {"логарифм", NativeId::Log, 2},
      {"корінь", NativeId::Root, 2},
      {"факторіал", NativeId::Factorial, 1},
      {"перестановки", NativeId::Permutations, 1},
      {"комбінації", NativeId::Combinations, 2},
      {"розміщення", NativeId::Arrangements, 2},
      {"знак", NativeId::Sign, 1},
      {"гіпотенуза", NativeId::Hypot, 2},
      {"середнє", NativeId::Mean, 1},
      {"відсоток", NativeId::Percent, 2},
    };
    const auto stems = names_.stems(name);
    if (stems.empty()) {
      return Binding{};
    }
    Binding result;
    for (const NativeEntry &entry : entries) {
      const auto candidateStems = names_.stems(entry.name);
      int common = 0;
      for (const std::string &stem : stems) {
        for (const std::string &candidate : candidateStems) {
          if (stem == candidate) {
            ++common;
          }
        }
      }
      if (common == 0) {
        continue;
      }
      if (common > 1 || result.kind != BindingKind::Missing) {
        std::vector<NameSite> sites;
        if (result.kind != BindingKind::Missing) {
          sites.push_back(NameSite{result.name, 0});
        }
        sites.push_back(NameSite{entry.name, 0});
        for (const NativeEntry &later : entries) {
          if (later.name == entry.name) {
            continue;
          }
          int laterCommon = 0;
          const auto laterStems = names_.stems(later.name);
          for (const std::string &stem : stems) {
            for (const std::string &candidate : laterStems) {
              if (stem == candidate) {
                ++laterCommon;
              }
            }
          }
          if (laterCommon > 0 && later.name != sites.back().name) {
            sites.push_back(NameSite{later.name, 0});
          }
        }
        return Binding{BindingKind::Ambiguous, 0, 0, name, std::move(sites)};
      }
      result =
        Binding{BindingKind::Native, static_cast<std::uint32_t>(entry.id), entry.arity, entry.name};
    }
    return result;
  }

  [[nodiscard]] Binding lookupDictionary(const std::string &name) {
    const auto stems = names_.stems(name);
    if (stems.empty()) {
      return Binding{};
    }
    const auto matchesStem = [&](const std::string &candidate) {
      const auto candidateStems = names_.stems(candidate);
      int common = 0;
      for (const std::string &stem : stems) {
        for (const std::string &candidateStem : candidateStems) {
          if (stem == candidateStem) {
            ++common;
          }
        }
      }
      return common;
    };
    Binding result;
    if (inFunction_) {
      for (std::size_t index = 0; index < locals_.size(); ++index) {
        const Local &local = locals_[index];
        if (!local.visible || localHidden(index)) {
          continue;
        }
        const int matches = matchesStem(local.name);
        if (matches != 0) {
          if (matches > 1 || result.kind != BindingKind::Missing) {
            std::vector<NameSite> sites;
            if (result.kind != BindingKind::Missing) {
              sites.push_back(NameSite{result.name, 0});
              for (const Local &earlier : locals_) {
                if (earlier.name == result.name) {
                  sites.back().line = earlier.line;
                  break;
                }
              }
            }
            sites.push_back(NameSite{local.name, local.line});
            return Binding{BindingKind::Ambiguous, 0, 0, name, std::move(sites)};
          }
          result = Binding{BindingKind::Local, local.slot, 0, local.name};
        }
      }
      if (result.kind != BindingKind::Missing) {
        return result;
      }
    }
    for (std::size_t index = 0; index < program_.globalNames.size(); ++index) {
      const std::string &global = program_.globalNames[index];
      const int matches = globalHidden(index) ? 0 : matchesStem(global);
      if (matches != 0) {
        if (matches > 1 || result.kind != BindingKind::Missing) {
          std::vector<NameSite> sites;
          if (result.kind != BindingKind::Missing) {
            int earlierLine = 1;
            for (std::size_t earlier = 0; earlier < program_.globalNames.size(); ++earlier) {
              if (program_.globalNames[earlier] == result.name &&
                  earlier < globalBindings_.size()) {
                earlierLine = globalBindings_[earlier].line;
                break;
              }
            }
            sites.push_back(NameSite{result.name, earlierLine});
          }
          const int line = index < globalBindings_.size() ? globalBindings_[index].line : 1;
          sites.push_back(NameSite{global, line});
          return Binding{BindingKind::Ambiguous, 0, 0, name, std::move(sites)};
        }
        result = Binding{BindingKind::Global, static_cast<std::uint32_t>(index), 0, global};
      }
    }
    if (result.kind != BindingKind::Missing) {
      return result;
    }
    for (std::size_t index = 0; index < program_.functions.size(); ++index) {
      const CompiledFunction &function = program_.functions[index];
      const int matches = matchesStem(function.name);
      if (matches != 0) {
        if (matches > 1 || result.kind != BindingKind::Missing) {
          std::vector<NameSite> sites;
          if (result.kind != BindingKind::Missing) {
            int earlierLine = 1;
            for (const CompiledFunction &earlier : program_.functions) {
              if (earlier.name == result.name) {
                earlierLine = earlier.line;
                break;
              }
            }
            sites.push_back(NameSite{result.name, earlierLine});
          }
          sites.push_back(NameSite{function.name, function.line});
          return Binding{BindingKind::Ambiguous, 0, 0, name, std::move(sites)};
        }
        result = Binding{BindingKind::Function, static_cast<std::uint32_t>(index), function.arity,
                         function.name};
      }
    }
    return result;
  }

  std::uint32_t emitConst(Constant constant, int line, int column) {
    const auto index = static_cast<std::uint32_t>(chunk_->constants.size());
    chunk_->constants.push_back(std::move(constant));
    return emit(Op::Const, index, 0, line, column);
  }

  void emitNumber(double number, int line, int column) {
    Constant constant;
    constant.kind = ConstKind::Number;
    constant.number = number;
    emitConst(std::move(constant), line, column);
  }

  void emitBool(bool flag, int line, int column) {
    Constant constant;
    constant.kind = ConstKind::Bool;
    constant.flag = flag;
    emitConst(std::move(constant), line, column);
  }

  void emitEmpty(int line, int column) { emitConst(Constant{}, line, column); }

  std::uint32_t internFieldSymbol(const std::string &symbol) {
    for (std::size_t index = 0; index < program_.fieldSymbols.size(); ++index) {
      if (program_.fieldSymbols[index] == symbol) {
        return static_cast<std::uint32_t>(index);
      }
    }
    program_.fieldSymbols.push_back(symbol);
    return static_cast<std::uint32_t>(program_.fieldSymbols.size() - 1);
  }

  FieldName fieldName(const std::string &name) {
    FieldName result;
    result.spelling = name;
    result.exact = internFieldSymbol(lowerUtf8(name));
    result.key = internFieldSymbol(nounKey(name));
    for (const std::string &stem : names_.stems(name)) {
      result.stems.push_back(internFieldSymbol(stem));
    }
    return result;
  }

  void emitStore(const std::uint32_t slot, int line, int column) {
    emit(inFunction_ ? Op::StoreLocal : Op::StoreGlobal, slot, 0, line, column);
  }

  void emitLoad(const Binding &binding, int line, int column) {
    if (binding.kind == BindingKind::Local) {
      emit(Op::LoadLocal, binding.index, 0, line, column);
    } else {
      emit(Op::LoadGlobal, binding.index, 0, line, column);
    }
  }

  void exposeInclude(const std::string &from, int line, const std::string &path) {
    std::vector<IncludeSite> added;
    added.push_back(IncludeSite{from, line, path});
    for (const IncludeSite &site : includeSites_) {
      if (site.path == from) {
        added.push_back(IncludeSite{site.from, site.line, path});
      }
    }
    includeSites_.insert(includeSites_.end(), added.begin(), added.end());
  }

  void compileInclude(const Stmt &statement) {
    if (statement.name.empty()) {
      fail(statement.line, statement.column, "Очікувався шлях до файлу.");
      return;
    }
    const std::filesystem::path base = currentOrigin_.empty()
                                         ? std::filesystem::current_path()
                                         : std::filesystem::path(currentOrigin_).parent_path();
    const std::filesystem::path requested = std::filesystem::path(statement.name).is_absolute()
                                              ? std::filesystem::path(statement.name)
                                              : base / statement.name;
    const auto confined = confinedPath(entryPath_, requested.string());
    if (!confined) {
      fail(statement.line, statement.column,
           "Шлях «" + statement.name + "» виходить за межі теки програми.");
      return;
    }
    const std::string path = *confined;
    if (std::find(includeStack_.begin(), includeStack_.end(), path) != includeStack_.end()) {
      std::string chain;
      for (const std::string &item : includeStack_) {
        if (!chain.empty()) {
          chain += " → ";
        }
        chain += item;
      }
      chain += " → ";
      chain += path;
      fail(statement.line, statement.column, "Коло включень: " + chain + ".");
      return;
    }
    if (included_.contains(path)) {
      fail(statement.line, statement.column, "Файл «" + path + "» уже включено.");
      return;
    }
    std::string source;
    if (!readSourceFile(std::filesystem::path(path), source)) {
      fail(statement.line, statement.column, "Не вдалося відкрити файл «" + path + "».");
      return;
    }
    included_.insert(path);
    const ParseResult parsed = parse(source, false);
    for (Diagnostic diagnostic : parsed.diagnostics) {
      diagnostic.path = path;
      if (diagnostics_.size() < 20) {
        diagnostics_.push_back(std::move(diagnostic));
      }
    }
    for (Symbol symbol : parsed.symbols) {
      symbol.path = path;
      includedSymbols_.push_back(std::move(symbol));
    }
    exposeInclude(currentOrigin_, statement.line, path);
    const std::string parent = currentOrigin_;
    const std::uint32_t parentFile = currentFileId_;
    currentOrigin_ = path;
    program_.files.push_back(path);
    currentFileId_ = static_cast<std::uint32_t>(program_.files.size() - 1);
    includeStack_.push_back(path);
    for (const auto &nested : parsed.program.statements) {
      if (!nested) {
        continue;
      }
      if (nested->kind == StmtKind::Func) {
        hoist(*nested);
      } else if (nested->kind == StmtKind::Template) {
        hoistTemplate(*nested);
      }
    }
    bindShapeDefaults(parsed.program.statements);
    for (const auto &nested : parsed.program.statements) {
      if (nested) {
        compileStmt(*nested, true);
      }
    }
    includeStack_.pop_back();
    currentOrigin_ = parent;
    currentFileId_ = parentFile;
  }

  void compileStmt(const Stmt &statement, bool root) {
    const SpanScope span(currentSpan_, statement.span);
    switch (statement.kind) {
    case StmtKind::Let:
      if (!shapeLets_.contains(&statement)) {
        compileLet(statement);
      }
      break;
    case StmtKind::Print:
      compilePrint(statement);
      break;
    case StmtKind::Return:
      compileReturn(statement);
      break;
    case StmtKind::Break:
    case StmtKind::Continue:
      if (!statement.name.empty() && lookup(statement.name).kind != BindingKind::Missing) {
        Expr name;
        name.kind = ExprKind::Name;
        name.text = statement.name;
        name.line = statement.line;
        name.column = statement.column;
        compileName(name);
        emitExprResult(statement.line, statement.column);
        break;
      }
      if (loops_.empty()) {
        fail(statement.line, statement.column,
             statement.kind == StmtKind::Break ? "«зупинити» можна вживати лише в циклі."
                                               : "«далі» можна вживати лише в циклі.");
      } else {
        const auto jump = emit(Op::Jump, 0, 0, statement.line, statement.column);
        if (statement.kind == StmtKind::Break) {
          loops_.back().breaks.push_back(jump);
        } else {
          loops_.back().continues.push_back(jump);
        }
      }
      break;
    case StmtKind::ListAppend:
    case StmtKind::ListRemove:
      compileExpr(statement.expr.get());
      compileExpr(statement.expr2.get());
      emit(statement.kind == StmtKind::ListAppend ? Op::ListAppend : Op::ListRemove, 0, 0,
           statement.line, statement.column);
      break;
    case StmtKind::ListSet:
      compileExpr(statement.args.empty() ? nullptr : statement.args.front().get());
      compileExpr(statement.expr.get());
      compileExpr(statement.expr2.get());
      emit(Op::ListSet, 0, 0, statement.line, statement.column);
      break;
    case StmtKind::RecordSet:
      compileExpr(statement.expr.get());
      compileExpr(statement.expr2.get());
      emit(Op::RecordSet, internFieldReference(statement.name), 0, statement.line,
           statement.column);
      break;
    case StmtKind::MapSet:
      compileExpr(statement.expr.get());
      compileExpr(statement.expr3.get());
      compileExpr(statement.expr2.get());
      emit(Op::MapSet, 0, 0, statement.line, statement.column);
      break;
    case StmtKind::MapRemove:
      compileExpr(statement.expr.get());
      compileExpr(statement.expr2.get());
      emit(Op::MapRemove, 0, 0, statement.line, statement.column);
      break;
    case StmtKind::Template:
      if (!root) {
        fail(statement.line, statement.column,
             "Шаблон запису можна оголошувати лише на верхньому рівні.");
        return;
      }
      compileTemplate(statement);
      break;
    case StmtKind::If:
      compileIf(statement);
      break;
    case StmtKind::While:
      compileWhile(statement);
      break;
    case StmtKind::For:
      compileFor(statement);
      break;
    case StmtKind::Func:
      if (!root) {
        fail(statement.line, statement.column, "Дію можна оголошувати лише на верхньому рівні.");
        return;
      }
      compileFunc(statement);
      break;
    case StmtKind::Include:
      if (!root) {
        fail(statement.line, statement.column, "«включити» можна вживати лише на верхньому рівні.");
        break;
      }
      compileInclude(statement);
      break;
    case StmtKind::ExprStmt:
      compileExpr(statement.expr.get());
      emitExprResult(statement.line, statement.column);
      break;
    case StmtKind::Pen:
      compilePen(statement, root);
      break;
    }
  }

  void compilePen(const Stmt &statement, bool root) {
    const Binding binding = lookup(statement.name);
    const int argc = (statement.expr ? 1 : 0) + (statement.expr2 ? 1 : 0);
    const bool hidden = binding.kind == BindingKind::Local || binding.kind == BindingKind::Global ||
                        binding.kind == BindingKind::Function ||
                        binding.kind == BindingKind::Ambiguous;
    if (hidden) {
      if (binding.kind == BindingKind::Ambiguous) {
        fail(statement.line, statement.column, explainAmbiguity(binding));
        return;
      }
      if (binding.kind != BindingKind::Function) {
        fail(statement.line, statement.column, "«" + statement.name + "» не є дією.");
        return;
      }
      if (statement.expr) {
        compileExpr(statement.expr.get());
      }
      if (statement.expr2) {
        compileExpr(statement.expr2.get());
      }
      if (binding.arity != argc) {
        fail(statement.line, statement.column,
             "Дія «" + binding.name + "» очікує " + std::to_string(binding.arity) + " " +
               argumentWord(binding.arity) + ", а отримала " + std::to_string(argc) + ".");
        return;
      }
      emit(Op::Call, binding.index, static_cast<std::uint32_t>(argc), statement.line,
           statement.column);
      emit(Op::Pop, 0, 0, statement.line, statement.column);
      return;
    }
    const NativeId native = statement.name == "опустити"   ? NativeId::PenDown
                            : statement.name == "підняти"  ? NativeId::PenUp
                            : statement.name == "колір"    ? NativeId::PenColor
                            : statement.name == "товщина"  ? NativeId::PenWidth
                            : statement.name == "полотно"  ? NativeId::PenCanvas
                            : statement.name == "уперед"   ? NativeId::Forward
                            : statement.name == "назад"    ? NativeId::Back
                            : statement.name == "праворуч" ? NativeId::TurnRight
                            : statement.name == "ліворуч"  ? NativeId::TurnLeft
                            : statement.name == "додому"   ? NativeId::PenHome
                                                           : NativeId::PenClear;
    if (native == NativeId::PenCanvas) {
      if (canvasSeen_) {
        fail(statement.line, statement.column, "Розмір полотна можна задати лише один раз.");
        return;
      }
      if (!root) {
        fail(statement.line, statement.column,
             "Розмір полотна задають на верхньому рівні програми.");
        return;
      }
      canvasSeen_ = true;
    }
    if (statement.expr) {
      compileExpr(statement.expr.get());
    }
    if (statement.expr2) {
      compileExpr(statement.expr2.get());
    }
    emit(Op::CallNative, static_cast<std::uint32_t>(native), static_cast<std::uint32_t>(argc),
         statement.line, statement.column);
    emit(Op::Pop, 0, 0, statement.line, statement.column);
  }

  void emitExprResult(int line, int column) {
    if (echo_) {
      emit(Op::Print, 0, 0, line, column);
      emit(Op::PrintNl, 0, 0, line, column);
    } else {
      emit(Op::Pop, 0, 0, line, column);
    }
  }

  void compileLet(const Stmt &statement) {
    noteReserved(statement.name, statement.line, statement.column);
    const std::string key = nounKey(statement.name);
    const bool read = bareRead(statement.expr.get());
    std::uint32_t slot = 0;
    std::optional<std::size_t> revealLocal;
    std::optional<std::size_t> revealGlobal;
    if (inFunction_) {
      if (Local *existing = findLocal(key)) {
        slot = existing->slot;
      } else {
        slot = pushLocal(statement.name, key, false, false, -1, statement.line);
        revealLocal = locals_.size() - 1;
      }
    } else {
      const int existing = findGlobal(key);
      if (existing >= 0) {
        slot = static_cast<std::uint32_t>(existing);
      } else {
        slot = pushGlobal(statement.name, false, false, -1, statement.line);
        revealGlobal = globalBindings_.size() - 1;
      }
    }
    if (read) {
      emit(Op::CallNative, static_cast<std::uint32_t>(NativeId::Read), readMode(statement.name),
           statement.line, statement.column);
    } else {
      compileExpr(statement.expr.get());
    }
    if (revealLocal.has_value()) {
      locals_[*revealLocal].visible = true;
    }
    if (revealGlobal.has_value()) {
      globalBindings_[*revealGlobal].visible = true;
    }
    emitStore(slot, statement.line, statement.column);
  }

  void compilePrint(const Stmt &statement) {
    if (statement.args.empty()) {
      emit(Op::PrintNl, 0, 0, statement.line, statement.column);
      return;
    }
    for (const auto &arg : statement.args) {
      compileExpr(arg.get());
      emit(Op::Print, 0, 0, statement.line, statement.column);
    }
    emit(Op::PrintNl, 0, 0, statement.line, statement.column);
  }

  void compileReturn(const Stmt &statement) {
    if (!inFunction_) {
      fail(statement.line, statement.column, "«повернути» можна вживати лише всередині дії.");
    }
    if (statement.expr) {
      compileExpr(statement.expr.get());
    } else {
      emitEmpty(statement.line, statement.column);
    }
    emit(Op::Return, 0, 0, statement.line, statement.column);
  }

  void compileBlock(const std::vector<std::unique_ptr<Stmt>> &body) {
    for (const auto &statement : body) {
      if (statement) {
        compileStmt(*statement, false);
      }
    }
  }

  void compileIf(const Stmt &statement) {
    compileExpr(statement.expr.get());
    expectBool(statement.expr.get());
    const auto ifFalse = emit(Op::JumpIfFalse, 0, 0, statement.line, statement.column);
    emit(Op::Pop, 0, 0, statement.line, statement.column);
    compileBlock(statement.thenBody);
    const auto end = emit(Op::Jump, 0, 0, statement.line, statement.column);
    patch(ifFalse);
    emit(Op::Pop, 0, 0, statement.line, statement.column);
    compileBlock(statement.elseBody);
    patch(end);
  }

  void compileWhile(const Stmt &statement) {
    const auto start = static_cast<std::uint32_t>(chunk_->code.size());
    compileExpr(statement.expr.get());
    expectBool(statement.expr.get());
    const auto ifFalse = emit(Op::JumpIfFalse, 0, 0, statement.line, statement.column);
    emit(Op::Pop, 0, 0, statement.line, statement.column);
    loops_.emplace_back();
    compileBlock(statement.thenBody);
    for (const auto jump : loops_.back().continues) {
      chunk_->code[jump].a = start;
    }
    emit(Op::Jump, start, 0, statement.line, statement.column);
    patch(ifFalse);
    emit(Op::Pop, 0, 0, statement.line, statement.column);
    for (const auto jump : loops_.back().breaks) {
      patch(jump);
    }
    loops_.pop_back();
  }

  void compileFor(const Stmt &statement) {
    const bool functionScope = inFunction_;
    const auto slotOp = [&](bool store) {
      if (functionScope) {
        return store ? Op::StoreLocal : Op::LoadLocal;
      }
      return store ? Op::StoreGlobal : Op::LoadGlobal;
    };
    compileExpr(statement.expr.get());
    compileExpr(statement.expr2.get());
    if (statement.expr3) {
      compileExpr(statement.expr3.get());
      const SpanScope span(currentSpan_, statement.expr3->span);
      emit(Op::RejectZero, 0, 0, statement.expr3->line, statement.expr3->column);
    } else {
      emitNumber(1, statement.line, statement.column);
    }
    const int depth = static_cast<int>(loops_.size());
    const std::uint32_t varSlot =
      declareLoopCounter(statement.name, statement.line, statement.column, depth);
    const std::uint32_t endSlot = declareTemp();
    const std::uint32_t stepSlot = declareTemp();
    emit(slotOp(true), stepSlot, 0, statement.line, statement.column);
    emit(slotOp(true), endSlot, 0, statement.line, statement.column);
    emit(slotOp(true), varSlot, 0, statement.line, statement.column);

    const auto start = static_cast<std::uint32_t>(chunk_->code.size());
    emit(slotOp(false), varSlot, 0, statement.line, statement.column);
    emit(slotOp(false), endSlot, 0, statement.line, statement.column);
    emit(Op::Sub, 0, 0, statement.line, statement.column);
    emit(slotOp(false), stepSlot, 0, statement.line, statement.column);
    emit(Op::Mul, 0, 0, statement.line, statement.column);
    emitNumber(0, statement.line, statement.column);
    emit(Op::Greater, 0, 0, statement.line, statement.column);
    emit(Op::Not, 0, 0, statement.line, statement.column);
    const auto ifFalse = emit(Op::JumpIfFalse, 0, 0, statement.line, statement.column);
    emit(Op::Pop, 0, 0, statement.line, statement.column);
    loops_.emplace_back();
    compileBlock(statement.thenBody);
    for (const auto jump : loops_.back().continues) {
      patch(jump);
    }
    emit(slotOp(false), varSlot, 0, statement.line, statement.column);
    emit(slotOp(false), stepSlot, 0, statement.line, statement.column);
    emit(Op::Add, 0, 0, statement.line, statement.column);
    emit(slotOp(true), varSlot, 0, statement.line, statement.column);
    emit(Op::Jump, start, 0, statement.line, statement.column);
    patch(ifFalse);
    emit(Op::Pop, 0, 0, statement.line, statement.column);
    for (const auto jump : loops_.back().breaks) {
      patch(jump);
    }
    releaseLoop(depth);
    loops_.pop_back();
  }

  void compileFunc(const Stmt &statement) {
    const int index = findFunction(statement.name);
    if (index < 0) {
      const bool reported =
        std::any_of(diagnostics_.begin(), diagnostics_.end(), [&](const Diagnostic &diagnostic) {
          return diagnostic.line == statement.line && diagnostic.column == statement.column &&
                 diagnostic.path == currentOrigin_;
        });
      if (!reported) {
        fail(statement.line, statement.column, "Дію «" + statement.name + "» не зібрано.");
      }
      return;
    }
    if (program_.functions[static_cast<std::size_t>(index)].origin != currentOrigin_) {
      return;
    }
    inFunction_ = true;
    locals_.clear();
    localCount_ = 0;
    chunk_ = &program_.functions[static_cast<std::size_t>(index)].chunk;
    chunk_->code.clear();
    chunk_->constants.clear();
    chunk_->localNames.clear();
    chunk_->recordFields.clear();
    chunk_->fieldReferences.clear();
    for (const std::string &param : statement.params) {
      declareName(param, statement.line, statement.column);
    }
    compileBlock(statement.thenBody);
    emitEmpty(statement.line, statement.column);
    emit(Op::Return, 0, 0, statement.line, statement.column);
    program_.functions[static_cast<std::size_t>(index)].localCount =
      reuseLocalSlots(*chunk_, localCount_, static_cast<std::uint32_t>(statement.params.size()));
    program_.functions[static_cast<std::size_t>(index)].arity =
      static_cast<int>(statement.params.size());
    inFunction_ = false;
    locals_.clear();
    localCount_ = 0;
    chunk_ = &program_.main;
  }

  [[nodiscard]] std::optional<Constant> foldConstant(const Expr *expr) {
    if (expr == nullptr) {
      return std::nullopt;
    }
    Constant value;
    switch (expr->kind) {
    case ExprKind::Number:
      value.kind = ConstKind::Number;
      value.number = expr->number;
      return std::isfinite(value.number) ? std::optional<Constant>{value} : std::nullopt;
    case ExprKind::String:
      value.kind = ConstKind::String;
      value.text = expr->text;
      return value;
    case ExprKind::Bool:
      value.kind = ConstKind::Bool;
      value.flag = expr->flag;
      return value;
    case ExprKind::Empty:
      if (expr->flag || lookup(expr->text).kind == BindingKind::Missing) {
        return value;
      }
      return std::nullopt;
    default:
      break;
    }
    if (expr->kind != ExprKind::Unary && expr->kind != ExprKind::Binary) {
      return std::nullopt;
    }
    if (expr->kids.empty()) {
      return std::nullopt;
    }
    const auto left = foldConstant(expr->kids[0].get());
    if (!left) {
      return std::nullopt;
    }
    const auto truthyConstant = [](const Constant &constant) {
      switch (constant.kind) {
      case ConstKind::Empty:
        return false;
      case ConstKind::Bool:
        return constant.flag;
      case ConstKind::Number:
        return std::isfinite(constant.number) && constant.number != 0;
      case ConstKind::String:
        return !constant.text.empty();
      }
      return false;
    };
    if (expr->kind == ExprKind::Unary) {
      if (expr->flag) {
        if (left->kind != ConstKind::Number) {
          return std::nullopt;
        }
        value.kind = ConstKind::Number;
        value.number = -left->number;
        return std::isfinite(value.number) ? std::optional<Constant>{value} : std::nullopt;
      }
      value.kind = ConstKind::Bool;
      value.flag = !truthyConstant(*left);
      return value;
    }
    if (expr->kids.size() < 2) {
      return std::nullopt;
    }
    const auto right = foldConstant(expr->kids[1].get());
    if (!right) {
      return std::nullopt;
    }
    if (expr->binary == BinaryOp::And || expr->binary == BinaryOp::Or) {
      value.kind = ConstKind::Bool;
      value.flag = expr->binary == BinaryOp::And ? truthyConstant(*left) && truthyConstant(*right)
                                                 : truthyConstant(*left) || truthyConstant(*right);
      return value;
    }
    if (expr->binary == BinaryOp::Equal || expr->binary == BinaryOp::NotEqual) {
      bool equal = left->kind == right->kind;
      if (equal) {
        switch (left->kind) {
        case ConstKind::Empty:
          break;
        case ConstKind::Bool:
          equal = left->flag == right->flag;
          break;
        case ConstKind::Number:
          equal = left->number == right->number;
          break;
        case ConstKind::String:
          equal = left->text == right->text;
          break;
        }
      }
      value.kind = ConstKind::Bool;
      value.flag = expr->binary == BinaryOp::Equal ? equal : !equal;
      return value;
    }
    if (left->kind != ConstKind::Number || right->kind != ConstKind::Number) {
      return std::nullopt;
    }
    const double lhs = left->number;
    const double rhs = right->number;
    if (expr->binary == BinaryOp::Greater || expr->binary == BinaryOp::Less ||
        expr->binary == BinaryOp::GreaterEqual || expr->binary == BinaryOp::LessEqual) {
      value.kind = ConstKind::Bool;
      switch (expr->binary) {
      case BinaryOp::Greater:
        value.flag = lhs > rhs;
        break;
      case BinaryOp::Less:
        value.flag = lhs < rhs;
        break;
      case BinaryOp::GreaterEqual:
        value.flag = lhs >= rhs;
        break;
      case BinaryOp::LessEqual:
        value.flag = lhs <= rhs;
        break;
      default:
        break;
      }
      return value;
    }
    value.kind = ConstKind::Number;
    switch (expr->binary) {
    case BinaryOp::Add:
      value.number = lhs + rhs;
      break;
    case BinaryOp::Sub:
      value.number = lhs - rhs;
      break;
    case BinaryOp::Mul:
      value.number = lhs * rhs;
      break;
    case BinaryOp::Div:
      if (rhs == 0) {
        return std::nullopt;
      }
      value.number = lhs / rhs;
      break;
    case BinaryOp::Pow:
      value.number = std::pow(lhs, rhs);
      break;
    case BinaryOp::Rem:
      if (rhs == 0) {
        return std::nullopt;
      }
      value.number = std::fmod(lhs, rhs);
      break;
    default:
      return std::nullopt;
    }
    return std::isfinite(value.number) ? std::optional<Constant>{value} : std::nullopt;
  }

  void compileExpr(const Expr *expr) {
    if (expr == nullptr) {
      emitEmpty(1, 1);
      return;
    }
    const SpanScope span(currentSpan_, expr->span);
    if (expr->kind == ExprKind::Binary || expr->kind == ExprKind::Unary) {
      if (auto constant = foldConstant(expr)) {
        emitConst(std::move(*constant), expr->line, expr->column);
        return;
      }
    }
    switch (expr->kind) {
    case ExprKind::Number: {
      Constant constant;
      constant.kind = ConstKind::Number;
      constant.number = expr->number;
      emitConst(std::move(constant), expr->line, expr->column);
      break;
    }
    case ExprKind::String: {
      Constant constant;
      constant.kind = ConstKind::String;
      constant.text = expr->text;
      emitConst(std::move(constant), expr->line, expr->column);
      break;
    }
    case ExprKind::Bool:
      emitBool(expr->flag, expr->line, expr->column);
      break;
    case ExprKind::Empty:
      if (!expr->flag && lookup(expr->text).kind != BindingKind::Missing) {
        compileName(*expr);
      } else {
        emitEmpty(expr->line, expr->column);
      }
      break;
    case ExprKind::Name:
      compileName(*expr);
      break;
    case ExprKind::Unary:
      compileExpr(expr->kids.empty() ? nullptr : expr->kids.front().get());
      emit(expr->flag ? Op::Neg : Op::Not, 0, 0, expr->line, expr->column);
      break;
    case ExprKind::Binary:
      compileBinary(*expr);
      break;
    case ExprKind::Call:
      compileCall(*expr);
      break;
    case ExprKind::NativeCall: {
      compileExpr(expr->kids.empty() ? nullptr : expr->kids.front().get());
      const std::string name = lowerUtf8(expr->text);
      const NativeId native = name == "кількість" ? NativeId::Count
                              : name == "текст"   ? NativeId::Text
                                                  : NativeId::Number;
      emit(Op::CallNative, static_cast<std::uint32_t>(native), 1, expr->line, expr->column);
      break;
    }
    case ExprKind::List:
      for (const auto &kid : expr->kids) {
        compileExpr(kid.get());
      }
      emit(Op::MakeList, static_cast<std::uint32_t>(expr->kids.size()), 0, expr->line,
           expr->column);
      break;
    case ExprKind::Element:
      for (const auto &kid : expr->kids) {
        compileExpr(kid.get());
      }
      emit(Op::ListElement, 0, 0, expr->line, expr->column);
      break;
    case ExprKind::Character:
      for (const auto &kid : expr->kids) {
        compileExpr(kid.get());
      }
      emit(Op::TextCharacter, 0, 0, expr->line, expr->column);
      break;
    case ExprKind::Record: {
      if (expr->flag && lookup(expr->text).kind != BindingKind::Missing) {
        compileName(*expr);
        break;
      }
      for (std::size_t index = 0; index < expr->fields.size(); ++index) {
        for (std::size_t previous = 0; previous < index; ++previous) {
          if (nounKey(expr->fields[index]) == nounKey(expr->fields[previous])) {
            fail(expr->line, expr->column, "Поле «" + expr->fields[index] + "» повторюється.");
          }
        }
      }
      for (const auto &kid : expr->kids) {
        compileExpr(kid.get());
      }
      const auto layout = static_cast<std::uint32_t>(chunk_->recordFields.size());
      std::vector<FieldName> fields;
      for (const std::string &name : expr->fields) {
        fields.push_back(fieldName(name));
      }
      chunk_->recordFields.push_back(std::move(fields));
      emit(Op::MakeRecord, layout, 0, expr->line, expr->column);
      break;
    }
    case ExprKind::Field: {
      compileExpr(expr->kids.empty() ? nullptr : expr->kids.front().get());
      const auto reference = static_cast<std::uint32_t>(chunk_->fieldReferences.size());
      chunk_->fieldReferences.push_back(fieldName(expr->text));
      emit(Op::RecordField, reference, 0, expr->line, expr->column);
      break;
    }
    case ExprKind::Shape:
      compileShape(*expr);
      break;
    case ExprKind::Method:
      compileMethodCall(*expr);
      break;
    case ExprKind::ListOp:
      compileListOp(*expr);
      break;
    case ExprKind::Map: {
      if (expr->flag && lookup(expr->text).kind != BindingKind::Missing) {
        compileName(*expr);
        break;
      }
      for (std::size_t index = 0; index + 1 < expr->kids.size(); index += 2) {
        compileExpr(expr->kids[index].get());
        compileExpr(expr->kids[index + 1].get());
      }
      emit(Op::MakeMap, static_cast<std::uint32_t>(expr->kids.size() / 2), 0, expr->line,
           expr->column);
      break;
    }
    case ExprKind::MapValue:
      compileExpr(expr->kids.size() > 0 ? expr->kids[0].get() : nullptr);
      compileExpr(expr->kids.size() > 1 ? expr->kids[1].get() : nullptr);
      emit(Op::MapGet, 0, 0, expr->line, expr->column);
      break;
    case ExprKind::MapKeys:
      compileExpr(expr->kids.empty() ? nullptr : expr->kids.front().get());
      emit(Op::MapKeys, 0, 0, expr->line, expr->column);
      break;
    case ExprKind::MapHas:
      compileExpr(expr->kids.size() > 0 ? expr->kids[0].get() : nullptr);
      compileExpr(expr->kids.size() > 1 ? expr->kids[1].get() : nullptr);
      emit(Op::MapHas, 0, 0, expr->line, expr->column);
      break;
    }
  }

  void compileName(const Expr &expr) {
    const Binding binding = lookup(expr.text);
    if (binding.kind == BindingKind::Ambiguous) {
      fail(expr.line, expr.column, explainAmbiguity(binding));
      emitEmpty(expr.line, expr.column);
      return;
    }
    if (binding.kind == BindingKind::Missing) {
      const int shape = findShape(expr.text);
      if (shape == -2) {
        failShapeAmbiguity(expr.text, expr.line, expr.column);
        emitEmpty(expr.line, expr.column);
        return;
      }
      if (shape >= 0) {
        emitInstance(shape, nullptr, expr.line, expr.column);
        return;
      }
      fail(expr.line, expr.column, "Невідоме ім'я «" + expr.text + "».");
      emitEmpty(expr.line, expr.column);
      return;
    }
    if (binding.kind == BindingKind::Function || binding.kind == BindingKind::Native) {
      if (binding.arity != 0) {
        fail(expr.line, expr.column, "«" + binding.name + "» потребує аргументи.");
        emitEmpty(expr.line, expr.column);
        return;
      }
      const Op op = binding.kind == BindingKind::Function ? Op::Call : Op::CallNative;
      emit(op, binding.index, 0, expr.line, expr.column);
      return;
    }
    emitLoad(binding, expr.line, expr.column);
  }

  [[nodiscard]] int parameterIndex(const std::string &given,
                                   const std::vector<std::string> &parameters, bool &ambiguous) {
    ambiguous = false;
    const std::string key = nounKey(given);
    int found = -1;
    int count = 0;
    for (std::size_t index = 0; index < parameters.size(); ++index) {
      if (nounKey(parameters[index]) == key) {
        found = static_cast<int>(index);
        ++count;
      }
    }
    if (count == 1) {
      return found;
    }
    if (count > 1) {
      ambiguous = true;
      return -1;
    }
    const auto stems = names_.stems(given);
    if (stems.empty()) {
      return -1;
    }
    int stemFound = -1;
    for (std::size_t index = 0; index < parameters.size(); ++index) {
      const auto candidateStems = names_.stems(parameters[index]);
      int common = 0;
      for (const std::string &stem : stems) {
        for (const std::string &candidate : candidateStems) {
          if (stem == candidate) {
            ++common;
          }
        }
      }
      if (common == 0) {
        continue;
      }
      if (common > 1 || stemFound >= 0) {
        ambiguous = true;
        return -1;
      }
      stemFound = static_cast<int>(index);
    }
    return stemFound;
  }

  void compileNamedCall(const Expr &expr, const Binding &binding) {
    if (binding.kind != BindingKind::Function || binding.index >= program_.functions.size()) {
      fail(expr.line, expr.column, "Іменовані аргументи можна передавати лише оголошеній дії.");
      return;
    }
    const std::vector<std::string> &parameters = program_.functions[binding.index].parameters;
    std::vector<const Expr *> ordered(parameters.size(), nullptr);
    std::vector<bool> seen(parameters.size(), false);
    for (std::size_t index = 0; index < expr.kids.size(); ++index) {
      const std::string given = index < expr.fields.size() ? expr.fields[index] : std::string{};
      bool ambiguous = false;
      const int match = parameterIndex(given, parameters, ambiguous);
      if (ambiguous) {
        fail(expr.line, expr.column, "Ім'я «" + given + "» відповідає кільком параметрам.");
        return;
      }
      if (match < 0) {
        fail(expr.line, expr.column,
             "У дії «" + binding.name + "» немає параметра «" + given + "».");
        return;
      }
      const auto slot = static_cast<std::size_t>(match);
      if (seen[slot]) {
        fail(expr.line, expr.column, "Аргумент «" + given + "» передано двічі.");
        return;
      }
      seen[slot] = true;
      ordered[slot] = expr.kids[index].get();
    }
    for (std::size_t index = 0; index < seen.size(); ++index) {
      if (!seen[index]) {
        fail(expr.line, expr.column, "Бракує аргументу «" + parameters[index] + "».");
        return;
      }
    }
    for (const Expr *argument : ordered) {
      compileExpr(argument);
    }
    emit(Op::Call, binding.index, static_cast<std::uint32_t>(parameters.size()), expr.line,
         expr.column);
  }

  void compileCall(const Expr &expr) {
    bool named = false;
    bool positional = false;
    for (std::size_t index = 0; index < expr.kids.size(); ++index) {
      const bool hasName = index < expr.fields.size() && !expr.fields[index].empty();
      named = named || hasName;
      positional = positional || !hasName;
    }
    if (named && positional) {
      fail(expr.line, expr.column, "Іменований аргумент не можна змішувати з позиційним.");
      return;
    }
    Binding binding = lookup(expr.text);
    const int argc = static_cast<int>(expr.kids.size());
    if (binding.kind == BindingKind::Local || binding.kind == BindingKind::Global) {
      const std::string name = lowerUtf8(expr.text);
      if (name == "кількість" || name == "текст" || name == "число") {
        const NativeId native = name == "кількість" ? NativeId::Count
                                : name == "текст"   ? NativeId::Text
                                                    : NativeId::Number;
        binding = Binding{BindingKind::Native, static_cast<std::uint32_t>(native), 1, name};
      }
    }
    if (binding.kind == BindingKind::Native &&
        binding.index == static_cast<std::uint32_t>(NativeId::PenCanvas)) {
      fail(
        expr.line, expr.column,
        "Розмір полотна задають реченням «полотно ширина на висота.» на верхньому рівні програми.");
      return;
    }
    if (binding.kind == BindingKind::Ambiguous) {
      fail(expr.line, expr.column, explainAmbiguity(binding));
      return;
    }
    if (binding.kind == BindingKind::Missing) {
      fail(expr.line, expr.column, "Невідоме ім'я «" + expr.text + "».");
      return;
    }
    if (binding.kind != BindingKind::Function && binding.kind != BindingKind::Native) {
      fail(expr.line, expr.column, "«" + expr.text + "» не є дією.");
      return;
    }
    if (named) {
      compileNamedCall(expr, binding);
      return;
    }
    for (const auto &arg : expr.kids) {
      compileExpr(arg.get());
    }
    const bool random = binding.kind == BindingKind::Native &&
                        binding.index == static_cast<std::uint32_t>(NativeId::Random);
    const bool round = binding.kind == BindingKind::Native &&
                       binding.index == static_cast<std::uint32_t>(NativeId::Round);
    const bool wrongArity = random  ? (argc != 0 && argc != 2)
                            : round ? (argc != 1 && argc != 2)
                                    : binding.arity != argc;
    if (wrongArity) {
      const std::string expected =
        random  ? "0 або 2 аргументи"
        : round ? "1 або 2 аргументи"
                : std::to_string(binding.arity) + " " + argumentWord(binding.arity);
      fail(expr.line, expr.column,
           "Дія «" + binding.name + "» очікує " + expected + ", а отримала " +
             std::to_string(argc) + ".");
      return;
    }
    const Op op = binding.kind == BindingKind::Function ? Op::Call : Op::CallNative;
    emit(op, binding.index, static_cast<std::uint32_t>(argc), expr.line, expr.column);
  }

  void compileBinary(const Expr &expr) {
    if (expr.kids.size() < 2) {
      emitEmpty(expr.line, expr.column);
      return;
    }
    if (expr.binary == BinaryOp::And) {
      compileAnd(expr);
      return;
    }
    if (expr.binary == BinaryOp::Or) {
      compileOr(expr);
      return;
    }
    compileExpr(expr.kids[0].get());
    compileExpr(expr.kids[1].get());
    Op op = Op::Add;
    switch (expr.binary) {
    case BinaryOp::Add:
      op = Op::Add;
      break;
    case BinaryOp::Sub:
      op = Op::Sub;
      break;
    case BinaryOp::Mul:
      op = Op::Mul;
      break;
    case BinaryOp::Div:
      op = Op::Div;
      break;
    case BinaryOp::Pow:
      op = Op::Pow;
      break;
    case BinaryOp::Rem:
      op = Op::Rem;
      break;
    case BinaryOp::Equal:
      op = Op::Equal;
      break;
    case BinaryOp::NotEqual:
      op = Op::NotEqual;
      break;
    case BinaryOp::Greater:
      op = Op::Greater;
      break;
    case BinaryOp::Less:
      op = Op::Less;
      break;
    case BinaryOp::GreaterEqual:
      op = Op::Less;
      break;
    case BinaryOp::LessEqual:
      op = Op::Greater;
      break;
    case BinaryOp::And:
    case BinaryOp::Or:
      break;
    }
    emit(op, 0, 0, expr.line, expr.column);
    if (expr.binary == BinaryOp::GreaterEqual || expr.binary == BinaryOp::LessEqual) {
      emit(Op::Not, 0, 0, expr.line, expr.column);
    }
  }

  void expectBool(const Expr *expr) {
    if (expr == nullptr) {
      emit(Op::ExpectBool, 0, 0, 1, 1);
      return;
    }
    const SpanScope span(currentSpan_, expr->span);
    emit(Op::ExpectBool, 0, 0, expr->line, expr->column);
  }

  void compileAnd(const Expr &expr) {
    compileExpr(expr.kids[0].get());
    const auto ifFalse = emit(Op::JumpIfFalse, 0, 0, expr.line, expr.column);
    emit(Op::Pop, 0, 0, expr.line, expr.column);
    compileExpr(expr.kids[1].get());
    const auto alsoFalse = emit(Op::JumpIfFalse, 0, 0, expr.line, expr.column);
    emit(Op::Pop, 0, 0, expr.line, expr.column);
    emitBool(true, expr.line, expr.column);
    const auto end = emit(Op::Jump, 0, 0, expr.line, expr.column);
    patch(ifFalse);
    patch(alsoFalse);
    emit(Op::Pop, 0, 0, expr.line, expr.column);
    emitBool(false, expr.line, expr.column);
    patch(end);
  }

  void compileOr(const Expr &expr) {
    compileExpr(expr.kids[0].get());
    const auto ifFalse = emit(Op::JumpIfFalse, 0, 0, expr.line, expr.column);
    emit(Op::Pop, 0, 0, expr.line, expr.column);
    emitBool(true, expr.line, expr.column);
    const auto end = emit(Op::Jump, 0, 0, expr.line, expr.column);
    patch(ifFalse);
    emit(Op::Pop, 0, 0, expr.line, expr.column);
    compileExpr(expr.kids[1].get());
    const auto rhsFalse = emit(Op::JumpIfFalse, 0, 0, expr.line, expr.column);
    emit(Op::Pop, 0, 0, expr.line, expr.column);
    emitBool(true, expr.line, expr.column);
    const auto endRight = emit(Op::Jump, 0, 0, expr.line, expr.column);
    patch(rhsFalse);
    emit(Op::Pop, 0, 0, expr.line, expr.column);
    emitBool(false, expr.line, expr.column);
    patch(end);
    patch(endRight);
  }

  void aliasLocal(const std::string &name, const std::string &key, std::uint32_t slot) {
    Local local;
    local.name = name;
    local.key = key;
    local.slot = slot;
    local.visible = true;
    locals_.push_back(local);
  }

  [[nodiscard]] std::uint32_t internFieldReference(const std::string &name) {
    const auto reference = static_cast<std::uint32_t>(chunk_->fieldReferences.size());
    chunk_->fieldReferences.push_back(fieldName(name));
    return reference;
  }

  [[nodiscard]] std::uint32_t internMethodName(const std::string &name) {
    const FieldName field = fieldName(name);
    for (std::size_t index = 0; index < program_.methodNames.size(); ++index) {
      if (program_.methodNames[index].exact == field.exact &&
          program_.methodNames[index].key == field.key) {
        return static_cast<std::uint32_t>(index);
      }
    }
    program_.methodNames.push_back(field);
    return static_cast<std::uint32_t>(program_.methodNames.size() - 1);
  }

  [[nodiscard]] static int rankMatch(const FieldName &want, const FieldName &have) {
    if (want.exact != noFieldId && want.exact == have.exact) {
      return 3;
    }
    if (want.key != noFieldId && want.key == have.key) {
      return 2;
    }
    for (const std::uint32_t stem : want.stems) {
      for (const std::uint32_t other : have.stems) {
        if (stem == other) {
          return 1;
        }
      }
    }
    return 0;
  }

  [[nodiscard]] int findShape(const std::string &name) const {
    const std::string key = nounKey(name);
    int found = -1;
    for (std::size_t index = 0; index < program_.shapes.size(); ++index) {
      if (program_.shapes[index].key != key) {
        continue;
      }
      if (found >= 0) {
        return -2;
      }
      found = static_cast<int>(index);
    }
    return found;
  }

  [[nodiscard]] int findMethodFunction(const std::string &shapeKey,
                                       const std::string &methodName) const {
    const std::string prefix = "$метод:" + shapeKey + ":" + nounKey(methodName) + ":";
    for (std::size_t index = 0; index < program_.functions.size(); ++index) {
      if (program_.functions[index].key.rfind(prefix, 0) == 0) {
        return static_cast<int>(index);
      }
    }
    return -1;
  }

  void noteShapeField(RecordShape &shape, const std::string &name) {
    if (name.empty()) {
      return;
    }
    const std::string key = nounKey(name);
    for (const std::string &existing : shape.fields) {
      if (nounKey(existing) == key) {
        return;
      }
    }
    shape.fields.push_back(name);
    shape.defaults.emplace_back();
    shape.defaultKnown.push_back(0);
  }

  void rememberShapeDefault(RecordShape &shape, const std::string &name, const Constant &value) {
    const std::string key = nounKey(name);
    for (std::size_t index = 0; index < shape.fields.size(); ++index) {
      if (nounKey(shape.fields[index]) == key) {
        shape.defaults[index] = value;
        shape.defaultKnown[index] = 1;
        return;
      }
    }
  }

  void collectShapeFields(const Expr *expr, RecordShape &shape) {
    if (expr == nullptr) {
      return;
    }
    if (expr->kind == ExprKind::Field) {
      noteShapeField(shape, expr->text);
    }
    for (const auto &kid : expr->kids) {
      collectShapeFields(kid.get(), shape);
    }
  }

  void collectShapeFields(const Stmt &statement, RecordShape &shape) {
    if (statement.kind == StmtKind::RecordSet) {
      noteShapeField(shape, statement.name);
    }
    collectShapeFields(statement.expr.get(), shape);
    collectShapeFields(statement.expr2.get(), shape);
    for (const auto &arg : statement.args) {
      collectShapeFields(arg.get(), shape);
    }
    for (const auto &child : statement.thenBody) {
      if (child) {
        collectShapeFields(*child, shape);
      }
    }
    for (const auto &child : statement.elseBody) {
      if (child) {
        collectShapeFields(*child, shape);
      }
    }
  }

  [[nodiscard]] bool literalConstant(const Expr *expr, Constant &constant) const {
    if (expr == nullptr) {
      return false;
    }
    if (expr->kind == ExprKind::Number) {
      constant.kind = ConstKind::Number;
      constant.number = expr->number;
      return true;
    }
    if (expr->kind == ExprKind::String) {
      constant.kind = ConstKind::String;
      constant.text = expr->text;
      return true;
    }
    if (expr->kind == ExprKind::Bool) {
      constant.kind = ConstKind::Bool;
      constant.flag = expr->flag;
      return true;
    }
    if (expr->kind == ExprKind::Empty) {
      constant = Constant{};
      return true;
    }
    return false;
  }

  [[nodiscard]] const Expr *fieldValue(const Expr *source, const std::string &name) const {
    if (source == nullptr) {
      return nullptr;
    }
    const std::string key = nounKey(name);
    const Expr *found = nullptr;
    for (std::size_t index = 0; index < source->fields.size() && index < source->kids.size();
         ++index) {
      if (nounKey(source->fields[index]) == key) {
        found = source->kids[index].get();
      }
    }
    return found;
  }

  void failShapeAmbiguity(const std::string &name, int line, int column) {
    const std::string key = nounKey(name);
    std::vector<NameSite> sites;
    for (const RecordShape &item : program_.shapes) {
      if (item.key == key) {
        sites.push_back(NameSite{item.name, item.line});
      }
    }
    fail(line, column,
         explainAmbiguity(Binding{BindingKind::Ambiguous, 0, 0, name, std::move(sites)}));
  }

  void emitInstance(int shape, const Expr *supplied, int line, int column) {
    const RecordShape &record = program_.shapes[static_cast<std::size_t>(shape)];
    const Expr *prototype = static_cast<std::size_t>(shape) < shapeDefaults_.size()
                              ? shapeDefaults_[static_cast<std::size_t>(shape)]
                              : nullptr;
    std::vector<std::string> fields = record.fields;
    if (supplied != nullptr) {
      for (const std::string &field : supplied->fields) {
        bool known = false;
        for (const std::string &existing : fields) {
          if (nounKey(existing) == nounKey(field)) {
            known = true;
            break;
          }
        }
        if (!known) {
          fields.push_back(field);
        }
      }
    }
    for (const std::string &field : fields) {
      if (const Expr *given = fieldValue(supplied, field)) {
        compileExpr(given);
        continue;
      }
      if (const Expr *given = fieldValue(prototype, field)) {
        compileExpr(given);
        continue;
      }
      bool stored = false;
      for (std::size_t index = 0; index < record.fields.size(); ++index) {
        if (nounKey(record.fields[index]) != nounKey(field) ||
            index >= record.defaultKnown.size() || record.defaultKnown[index] == 0) {
          continue;
        }
        emitConst(record.defaults[index], line, column);
        stored = true;
        break;
      }
      if (!stored) {
        emitEmpty(line, column);
      }
    }
    const auto layout = static_cast<std::uint32_t>(chunk_->recordFields.size());
    std::vector<FieldName> layoutFields;
    for (const std::string &field : fields) {
      layoutFields.push_back(fieldName(field));
    }
    chunk_->recordFields.push_back(std::move(layoutFields));
    emit(Op::MakeShape, layout, static_cast<std::uint32_t>(shape), line, column);
  }

  void bindShapeDefaults(const std::vector<std::unique_ptr<Stmt>> &statements) {
    for (const auto &statement : statements) {
      if (!statement || statement->kind != StmtKind::Let) {
        continue;
      }
      const int shape = findShape(statement->name);
      if (shape < 0) {
        continue;
      }
      shapeLets_.insert(statement.get());
      const Expr *value = statement->expr.get();
      if (value == nullptr || (value->kind != ExprKind::Record && value->kind != ExprKind::Shape)) {
        fail(statement->line, statement->column,
             "Назва «" + statement->name + "» уже є шаблоном запису.");
        continue;
      }
      if (static_cast<std::size_t>(shape) < shapeDefaults_.size() &&
          shapeDefaults_[static_cast<std::size_t>(shape)] != nullptr) {
        fail(statement->line, statement->column,
             "Поля шаблону «" + statement->name + "» уже задано.");
        continue;
      }
      bool repeated = false;
      for (std::size_t index = 0; index < value->fields.size(); ++index) {
        for (std::size_t previous = 0; previous < index; ++previous) {
          if (nounKey(value->fields[index]) == nounKey(value->fields[previous])) {
            fail(statement->line, statement->column,
                 "Поле «" + value->fields[index] + "» повторюється.");
            repeated = true;
          }
        }
      }
      if (repeated || static_cast<std::size_t>(shape) >= shapeDefaults_.size()) {
        continue;
      }
      shapeDefaults_[static_cast<std::size_t>(shape)] = value;
      RecordShape &record = program_.shapes[static_cast<std::size_t>(shape)];
      for (std::size_t index = 0; index < value->fields.size() && index < value->kids.size();
           ++index) {
        noteShapeField(record, value->fields[index]);
        Constant constant;
        if (literalConstant(value->kids[index].get(), constant)) {
          rememberShapeDefault(record, value->fields[index], constant);
        }
      }
    }
  }

  void hoistTemplate(const Stmt &statement) {
    const SpanScope span(currentSpan_, statement.span);
    const std::string key = nounKey(statement.name);
    if (findShape(statement.name) != -1) {
      fail(statement.line, statement.column, "Шаблон «" + statement.name + "» уже оголошено.");
      return;
    }
    if (findFunction(statement.name) >= 0) {
      fail(statement.line, statement.column, "Назва «" + statement.name + "» уже є дією.");
      return;
    }
    RecordShape shape;
    shape.name = statement.name;
    shape.key = key;
    shape.line = statement.line;
    for (const auto &method : statement.thenBody) {
      if (method == nullptr || method->kind != StmtKind::Func) {
        continue;
      }
      for (const std::string &param : method->params) {
        const std::string paramKey = nounKey(param);
        if (paramKey == nounKey("себе") || paramKey == nounKey("собі")) {
          fail(method->line, method->column, "«" + param + "» є назвою самого запису.");
        }
      }
      const std::string methodKey = nounKey(method->name);
      bool duplicate = false;
      for (const MethodRef &existing : shape.methods) {
        if (nounKey(existing.name) == methodKey) {
          fail(method->line, method->column,
               "Дія «" + method->name + "» у записі «" + statement.name + "» повторюється.");
          duplicate = true;
          break;
        }
      }
      if (duplicate) {
        continue;
      }
      CompiledFunction function;
      function.name = method->name;
      function.key =
        "$метод:" + key + ":" + methodKey + ":" + std::to_string(program_.functions.size());
      function.origin = currentOrigin_;
      function.arity = static_cast<int>(method->params.size());
      function.parameters = method->params;
      MethodRef reference;
      reference.name = method->name;
      reference.field = fieldName(method->name);
      reference.function = static_cast<std::uint32_t>(program_.functions.size());
      program_.functions.push_back(std::move(function));
      shape.methods.push_back(std::move(reference));
    }
    for (const auto &method : statement.thenBody) {
      if (method) {
        collectShapeFields(*method, shape);
      }
    }
    program_.shapes.push_back(std::move(shape));
    shapeDefaults_.push_back(nullptr);
  }

  void compileMethod(const Stmt &statement, std::uint32_t index) {
    inFunction_ = true;
    locals_.clear();
    localCount_ = 0;
    chunk_ = &program_.functions[index].chunk;
    chunk_->code.clear();
    chunk_->constants.clear();
    chunk_->localNames.clear();
    chunk_->recordFields.clear();
    chunk_->fieldReferences.clear();
    const std::uint32_t receiver = pushLocal("себе", nounKey("себе"), true, false, -1);
    aliasLocal("собі", nounKey("собі"), receiver);
    for (const std::string &param : statement.params) {
      declareName(param, statement.line, statement.column);
    }
    compileBlock(statement.thenBody);
    emitEmpty(statement.line, statement.column);
    emit(Op::Return, 0, 0, statement.line, statement.column);
    program_.functions[index].localCount = reuseLocalSlots(
      *chunk_, localCount_, static_cast<std::uint32_t>(statement.params.size()) + 1);
    program_.functions[index].arity = static_cast<int>(statement.params.size());
    inFunction_ = false;
    locals_.clear();
    localCount_ = 0;
    chunk_ = &program_.main;
  }

  void compileTemplate(const Stmt &statement) {
    for (const auto &method : statement.thenBody) {
      if (method == nullptr) {
        continue;
      }
      const int index = findMethodFunction(nounKey(statement.name), method->name);
      if (index < 0) {
        continue;
      }
      compileMethod(*method, static_cast<std::uint32_t>(index));
    }
  }

  void compileShape(const Expr &expr) {
    const int shape = findShape(expr.text);
    if (shape == -2) {
      failShapeAmbiguity(expr.text, expr.line, expr.column);
      return;
    }
    if (shape < 0) {
      fail(expr.line, expr.column, "Невідомий шаблон запису «" + expr.text + "».");
      return;
    }
    for (std::size_t index = 0; index < expr.fields.size(); ++index) {
      for (std::size_t previous = 0; previous < index; ++previous) {
        if (nounKey(expr.fields[index]) == nounKey(expr.fields[previous])) {
          fail(expr.line, expr.column, "Поле «" + expr.fields[index] + "» повторюється.");
        }
      }
    }
    emitInstance(shape, &expr, expr.line, expr.column);
  }

  struct CallbackBits {
    std::uint32_t id = 0;
    std::uint32_t flags = 0;
  };

  [[nodiscard]] std::optional<CallbackBits> resolveCallback(const std::string &name, int line,
                                                            int column, int minimum, int maximum) {
    const Binding binding = lookup(name);
    if (binding.kind == BindingKind::Ambiguous) {
      fail(line, column, explainAmbiguity(binding));
      return std::nullopt;
    }
    if (binding.kind == BindingKind::Missing) {
      fail(line, column, "Невідоме ім'я «" + name + "».");
      return std::nullopt;
    }
    if (binding.kind != BindingKind::Function && binding.kind != BindingKind::Native) {
      fail(line, column, "«" + name + "» не є дією.");
      return std::nullopt;
    }
    if (binding.kind == BindingKind::Native &&
        binding.index == static_cast<std::uint32_t>(NativeId::Read)) {
      fail(line, column, "«прочитати» не може бути дією списку.");
      return std::nullopt;
    }
    if (binding.arity < minimum || binding.arity > maximum) {
      fail(line, column, "Дія «" + binding.name + "» не підходить за кількістю аргументів.");
      return std::nullopt;
    }
    CallbackBits bits;
    bits.id = binding.index;
    bits.flags = static_cast<std::uint32_t>(binding.arity);
    if (binding.kind == BindingKind::Native) {
      bits.flags |= kCallbackNative;
    }
    return bits;
  }

  void compileMethodCall(const Expr &expr) {
    if (expr.kids.empty()) {
      fail(expr.line, expr.column, "Очікувався запис.");
      return;
    }
    const FieldName want = fieldName(expr.text);
    struct Hit {
      std::size_t shape = 0;
      std::size_t method = 0;
    };
    std::vector<Hit> hits;
    for (std::size_t shape = 0; shape < program_.shapes.size(); ++shape) {
      int best = 0;
      std::size_t method = 0;
      int count = 0;
      for (std::size_t index = 0; index < program_.shapes[shape].methods.size(); ++index) {
        const int rank = rankMatch(want, program_.shapes[shape].methods[index].field);
        if (rank > best) {
          best = rank;
          method = index;
          count = 1;
        } else if (rank == best && rank > 0) {
          ++count;
        }
      }
      if (count > 1) {
        fail(expr.line, expr.column, "Неоднозначна дія «" + expr.text + "».");
        return;
      }
      if (best > 0) {
        hits.push_back(Hit{shape, method});
      }
    }
    if (hits.empty()) {
      fail(expr.line, expr.column, "Невідома дія запису «" + expr.text + "».");
      return;
    }
    const std::size_t argc = expr.kids.size() - 1;
    bool named = false;
    bool positional = false;
    for (std::size_t index = 1; index < expr.kids.size(); ++index) {
      const bool hasName = index < expr.fields.size() && !expr.fields[index].empty();
      named = named || hasName;
      positional = positional || !hasName;
    }
    if (named && positional) {
      fail(expr.line, expr.column, "Іменований аргумент не можна змішувати з позиційним.");
      return;
    }
    if (named && hits.size() != 1) {
      fail(expr.line, expr.column,
           "Іменовані аргументи дії «" + expr.text + "» неоднозначні, бо її мають кілька записів.");
      return;
    }
    if (hits.size() == 1) {
      const MethodRef &method = program_.shapes[hits[0].shape].methods[hits[0].method];
      const CompiledFunction &function = program_.functions[method.function];
      if (named) {
        std::vector<const Expr *> ordered(function.parameters.size(), nullptr);
        std::vector<bool> seen(function.parameters.size(), false);
        for (std::size_t index = 1; index < expr.kids.size(); ++index) {
          const std::string given = index < expr.fields.size() ? expr.fields[index] : std::string{};
          bool ambiguous = false;
          const int match = parameterIndex(given, function.parameters, ambiguous);
          if (ambiguous) {
            fail(expr.line, expr.column, "Ім'я «" + given + "» відповідає кільком параметрам.");
            return;
          }
          if (match < 0) {
            fail(expr.line, expr.column,
                 "У дії «" + expr.text + "» немає параметра «" + given + "».");
            return;
          }
          const auto slot = static_cast<std::size_t>(match);
          if (seen[slot]) {
            fail(expr.line, expr.column, "Аргумент «" + given + "» передано двічі.");
            return;
          }
          seen[slot] = true;
          ordered[slot] = expr.kids[index].get();
        }
        for (std::size_t index = 0; index < seen.size(); ++index) {
          if (!seen[index]) {
            fail(expr.line, expr.column, "Бракує аргументу «" + function.parameters[index] + "».");
            return;
          }
        }
        for (const Expr *argument : ordered) {
          compileExpr(argument);
        }
      } else if (static_cast<std::size_t>(function.arity) != argc) {
        fail(expr.line, expr.column,
             "Дія «" + expr.text + "» отримала хибну кількість аргументів.");
        return;
      } else {
        for (std::size_t index = 1; index < expr.kids.size(); ++index) {
          compileExpr(expr.kids[index].get());
        }
      }
    } else {
      for (std::size_t index = 1; index < expr.kids.size(); ++index) {
        compileExpr(expr.kids[index].get());
      }
    }
    compileExpr(expr.kids.front().get());
    emit(Op::CallMethod, internMethodName(expr.text), static_cast<std::uint32_t>(argc), expr.line,
         expr.column);
  }

  void compileListOp(const Expr &expr) {
    const auto callback = [&](int minimum, int maximum) -> std::optional<CallbackBits> {
      if (expr.fields.empty() || expr.fields.front().empty()) {
        fail(expr.line, expr.column, "Очікувалося «дією».");
        return std::nullopt;
      }
      return resolveCallback(expr.fields.front(), expr.line, expr.column, minimum, maximum);
    };
    const auto emitList = [&](Op op, const CallbackBits &bits) {
      if (expr.kids.empty()) {
        fail(expr.line, expr.column, "Очікувався список.");
        return;
      }
      compileExpr(expr.kids.front().get());
      emit(op, bits.id, bits.flags, expr.line, expr.column);
    };
    if (expr.text == "відібрати" || expr.text == "перетворити" || expr.text == "знайти" ||
        expr.text == "номер-дії" || expr.text == "усі" || expr.text == "якесь") {
      const auto bits = callback(1, 2);
      if (!bits) {
        return;
      }
      const Op op = expr.text == "відібрати"     ? Op::ListFilter
                    : expr.text == "перетворити" ? Op::ListMap
                    : expr.text == "знайти"      ? Op::ListFind
                    : expr.text == "номер-дії"   ? Op::ListFindIndex
                    : expr.text == "усі"         ? Op::ListEvery
                                                 : Op::ListSome;
      emitList(op, *bits);
      return;
    }
    if (expr.text == "впорядкувати") {
      const auto bits = callback(2, 2);
      if (!bits) {
        return;
      }
      emitList(Op::ListSort, *bits);
      return;
    }
    if (expr.text == "скласти") {
      auto bits = callback(2, 3);
      if (!bits) {
        return;
      }
      if (expr.flag) {
        bits->flags |= kCallbackStart;
        if (expr.kids.size() < 2) {
          fail(expr.line, expr.column, "Очікувалося початкове значення.");
          return;
        }
        compileExpr(expr.kids[1].get());
      }
      emitList(Op::ListFold, *bits);
      return;
    }
    if (expr.kids.empty()) {
      fail(expr.line, expr.column, "Очікувався список.");
      return;
    }
    if (expr.text != "з'єднати" && expr.text != "номер" && expr.text != "містить" &&
        expr.text != "унікальні" && expr.text != "обернути") {
      fail(expr.line, expr.column, "Внутрішня помилка збору.");
      return;
    }
    if (expr.text == "з'єднати") {
      if (expr.kids.size() < 2) {
        fail(expr.line, expr.column, "Очікувався список.");
        return;
      }
      compileExpr(expr.kids[0].get());
      compileExpr(expr.kids[1].get());
      emit(Op::ListConcat, 0, 0, expr.line, expr.column);
      return;
    }
    if (expr.text == "номер" || expr.text == "містить") {
      if (expr.kids.size() < 2) {
        fail(expr.line, expr.column, "Очікувався список.");
        return;
      }
      compileExpr(expr.kids[0].get());
      compileExpr(expr.kids[1].get());
      emit(expr.text == "номер" ? Op::ListIndexOf : Op::ListContains, 0, 0, expr.line, expr.column);
      return;
    }
    compileExpr(expr.kids.front().get());
    emit(expr.text == "унікальні" ? Op::ListUnique : Op::ListReverse, 0, 0, expr.line, expr.column);
  }
};

} // namespace

CompileResult compileSource(std::string_view source,
                            const std::vector<CompiledFunction> *previousFunctions,
                            const std::vector<std::string> *previousGlobals,
                            const std::vector<std::string> *previousFieldSymbols, bool echo,
                            bool allowIncomplete, std::string_view entryPath,
                            const std::vector<RecordShape> *previousShapes,
                            const std::vector<FieldName> *previousMethodNames) {
  const std::string entry = canonicalFilePath(entryPath);
  const ParseResult parsed = parse(source, allowIncomplete);
  if (parsed.incomplete) {
    CompileResult result;
    result.incomplete = true;
    result.diagnostics = parsed.diagnostics;
    result.symbols = parsed.symbols;
    for (Diagnostic &diagnostic : result.diagnostics) {
      diagnostic.path = entry;
    }
    for (Symbol &symbol : result.symbols) {
      symbol.path = entry;
    }
    return result;
  }
  Compiler compiler(previousFunctions, previousGlobals, previousFieldSymbols, echo, entry,
                    previousShapes, previousMethodNames);
  CompileResult result = compiler.compile(parsed.program);
  std::vector<Symbol> included = std::move(result.symbols);
  result.symbols = parsed.symbols;
  for (Symbol &symbol : result.symbols) {
    symbol.path = entry;
  }
  result.symbols.insert(result.symbols.end(), std::make_move_iterator(included.begin()),
                        std::make_move_iterator(included.end()));
  for (Diagnostic diagnostic : parsed.diagnostics) {
    diagnostic.path = entry;
    result.diagnostics.push_back(std::move(diagnostic));
  }
  std::stable_sort(result.diagnostics.begin(), result.diagnostics.end(),
                   [](const Diagnostic &left, const Diagnostic &right) {
                     return left.line < right.line ||
                            (left.line == right.line && left.column < right.column);
                   });
  if (result.diagnostics.size() > 20) {
    result.diagnostics.resize(20);
  }
  result.ok = result.diagnostics.empty();
  if (result.ok && !programVerified(result.program)) {
    result.ok = false;
    result.diagnostics.push_back(
      Diagnostic{"Внутрішня помилка збору.", 1, 1, SourceSpan{1, 1, 1, 1}, entry});
  }
  return result;
}

} // namespace ngl::core
