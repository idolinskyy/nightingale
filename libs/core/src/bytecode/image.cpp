#include "core/engine.hpp"
#include "internal/pipeline.hpp"

#include <zlib.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace ngl::core {
namespace {

constexpr std::uint32_t kMaxCount = 1'000'000;
constexpr std::uint32_t kMaxString = 16 * 1024 * 1024;
constexpr std::uint32_t kMaxPayload = 64 * 1024 * 1024;

class Writer {
public:
  void u8(std::uint8_t value) { bytes_.push_back(static_cast<char>(value)); }

  void u32(std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
      bytes_.push_back(static_cast<char>((value >> shift) & 0xFF));
    }
  }

  void i32(int value) { u32(static_cast<std::uint32_t>(value)); }

  void f64(double value) {
    static_assert(sizeof(double) == 8);
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    for (int shift = 0; shift < 64; shift += 8) {
      bytes_.push_back(static_cast<char>((bits >> shift) & 0xFF));
    }
  }

  void text(std::string_view value) {
    u32(static_cast<std::uint32_t>(value.size()));
    bytes_.append(value);
  }

  void raw(std::string_view value) { bytes_.append(value); }

  void field(const FieldName &name) {
    text(name.spelling);
    u32(name.exact);
    u32(name.key);
    u32(static_cast<std::uint32_t>(name.stems.size()));
    for (const std::uint32_t stem : name.stems) {
      u32(stem);
    }
  }

  void instruction(const Instruction &instruction) {
    u8(static_cast<std::uint8_t>(instruction.op));
    u32(instruction.a);
    u32(instruction.b);
    i32(instruction.line);
    i32(instruction.column);
    i32(instruction.span.startLine);
    i32(instruction.span.startColumn);
    i32(instruction.span.endLine);
    i32(instruction.span.endColumn);
    u32(instruction.file);
  }

  void constant(const Constant &constant) {
    u8(static_cast<std::uint8_t>(constant.kind));
    u8(constant.flag ? 1 : 0);
    f64(constant.number);
    text(constant.text);
  }

  void chunk(const Chunk &chunk) {
    u32(static_cast<std::uint32_t>(chunk.code.size()));
    for (const Instruction &instruction : chunk.code) {
      this->instruction(instruction);
    }
    u32(static_cast<std::uint32_t>(chunk.constants.size()));
    for (const Constant &constant : chunk.constants) {
      this->constant(constant);
    }
    u32(static_cast<std::uint32_t>(chunk.localNames.size()));
    for (const std::string &name : chunk.localNames) {
      text(name);
    }
    u32(static_cast<std::uint32_t>(chunk.recordFields.size()));
    for (const auto &fields : chunk.recordFields) {
      u32(static_cast<std::uint32_t>(fields.size()));
      for (const FieldName &field : fields) {
        this->field(field);
      }
    }
    u32(static_cast<std::uint32_t>(chunk.fieldReferences.size()));
    for (const FieldName &field : chunk.fieldReferences) {
      this->field(field);
    }
  }

  [[nodiscard]] std::string take() { return std::move(bytes_); }

private:
  std::string bytes_;
};

class Reader {
public:
  explicit Reader(std::string_view bytes) : bytes_(bytes) {}

  [[nodiscard]] bool ok() const { return !failed_; }
  [[nodiscard]] const std::string &message() const { return message_; }

  std::uint8_t u8() {
    if (failed_ || cursor_ >= bytes_.size()) {
      fail("Файл байткоду пошкоджено.");
      return 0;
    }
    return static_cast<std::uint8_t>(bytes_[cursor_++]);
  }

  std::uint32_t u32() {
    std::uint32_t value = 0;
    for (int shift = 0; shift < 32; shift += 8) {
      value |= static_cast<std::uint32_t>(u8()) << shift;
    }
    return value;
  }

  int i32() { return static_cast<int>(u32()); }

  double f64() {
    std::uint64_t bits = 0;
    for (int shift = 0; shift < 64; shift += 8) {
      bits |= static_cast<std::uint64_t>(u8()) << shift;
    }
    double value = 0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
  }

  std::string text() {
    const std::uint32_t size = u32();
    if (failed_) {
      return {};
    }
    if (size > kMaxString || cursor_ + size > bytes_.size()) {
      fail("Файл байткоду пошкоджено.");
      return {};
    }
    std::string value(bytes_.substr(cursor_, size));
    cursor_ += size;
    return value;
  }

  std::uint32_t count() {
    const std::uint32_t value = u32();
    if (!failed_ && value > kMaxCount) {
      fail("Файл байткоду пошкоджено.");
    }
    return failed_ ? 0 : value;
  }

  FieldName field() {
    FieldName name;
    name.spelling = text();
    name.exact = u32();
    name.key = u32();
    const std::uint32_t stems = count();
    name.stems.reserve(stems);
    for (std::uint32_t index = 0; index < stems; ++index) {
      name.stems.push_back(u32());
    }
    return name;
  }

  Instruction instruction() {
    Instruction value;
    const std::uint8_t op = u8();
    if (!failed_ && op > static_cast<std::uint8_t>(Op::MapHas)) {
      fail("Файл байткоду пошкоджено.");
    }
    value.op = static_cast<Op>(op);
    value.a = u32();
    value.b = u32();
    value.line = i32();
    value.column = i32();
    value.span.startLine = i32();
    value.span.startColumn = i32();
    value.span.endLine = i32();
    value.span.endColumn = i32();
    value.file = u32();
    return value;
  }

  Constant constant() {
    Constant value;
    const std::uint8_t kind = u8();
    const std::uint8_t flag = u8();
    if (!failed_ && (kind > static_cast<std::uint8_t>(ConstKind::String) || flag > 1)) {
      fail("Файл байткоду пошкоджено.");
    }
    value.kind = static_cast<ConstKind>(kind);
    value.flag = flag == 1;
    value.number = f64();
    value.text = text();
    return value;
  }

  Chunk chunk() {
    Chunk value;
    const std::uint32_t instructions = count();
    value.code.reserve(instructions);
    for (std::uint32_t index = 0; index < instructions; ++index) {
      value.code.push_back(instruction());
    }
    const std::uint32_t constants = count();
    value.constants.reserve(constants);
    for (std::uint32_t index = 0; index < constants; ++index) {
      value.constants.push_back(constant());
    }
    const std::uint32_t locals = count();
    value.localNames.reserve(locals);
    for (std::uint32_t index = 0; index < locals; ++index) {
      value.localNames.push_back(text());
    }
    const std::uint32_t groups = count();
    value.recordFields.reserve(groups);
    for (std::uint32_t group = 0; group < groups; ++group) {
      const std::uint32_t fields = count();
      std::vector<FieldName> names;
      names.reserve(fields);
      for (std::uint32_t index = 0; index < fields; ++index) {
        names.push_back(field());
      }
      value.recordFields.push_back(std::move(names));
    }
    const std::uint32_t references = count();
    value.fieldReferences.reserve(references);
    for (std::uint32_t index = 0; index < references; ++index) {
      value.fieldReferences.push_back(field());
    }
    return value;
  }

  [[nodiscard]] bool finished() const { return !failed_ && cursor_ == bytes_.size(); }

private:
  void fail(std::string text) {
    if (!failed_) {
      failed_ = true;
      message_ = std::move(text);
    }
  }

  std::string_view bytes_;
  std::size_t cursor_ = 0;
  bool failed_ = false;
  std::string message_;
};

} // namespace

BytecodeImage readProgram(Reader &reader, bool expectEnd) {
  BytecodeImage image;
  image.program.main = reader.chunk();
  const std::uint32_t functions = reader.count();
  image.program.functions.reserve(functions);
  for (std::uint32_t index = 0; index < functions; ++index) {
    CompiledFunction function;
    function.name = reader.text();
    function.key = reader.text();
    function.origin = reader.text();
    function.arity = reader.i32();
    function.localCount = reader.u32();
    function.chunk = reader.chunk();
    image.program.functions.push_back(std::move(function));
  }
  const std::uint32_t globals = reader.count();
  image.program.globalNames.reserve(globals);
  for (std::uint32_t index = 0; index < globals; ++index) {
    image.program.globalNames.push_back(reader.text());
  }
  const std::uint32_t symbols = reader.count();
  image.program.fieldSymbols.reserve(symbols);
  for (std::uint32_t index = 0; index < symbols; ++index) {
    image.program.fieldSymbols.push_back(reader.text());
  }
  const std::uint32_t files = reader.count();
  image.program.files.reserve(files);
  for (std::uint32_t index = 0; index < files; ++index) {
    image.program.files.push_back(reader.text());
  }
  if (!reader.ok() || (expectEnd && !reader.finished())) {
    image.message = reader.ok() ? "Файл байткоду пошкоджено." : reader.message();
    image.program = {};
    return image;
  }
  image.ok = true;
  return image;
}

[[nodiscard]] bool chunkJumpsInRange(const Chunk &chunk) {
  for (const Instruction &instruction : chunk.code) {
    if ((instruction.op == Op::Jump || instruction.op == Op::JumpIfFalse) &&
        instruction.a > chunk.code.size()) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] bool programJumpsInRange(const CompiledProgram &program) {
  if (!chunkJumpsInRange(program.main)) {
    return false;
  }
  for (const CompiledFunction &function : program.functions) {
    if (!chunkJumpsInRange(function.chunk)) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] bool chunkLocalsInRange(const Chunk &chunk, std::uint32_t localCount) {
  for (const Instruction &instruction : chunk.code) {
    if ((instruction.op == Op::LoadLocal || instruction.op == Op::StoreLocal) &&
        instruction.a >= localCount) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] bool programLocalsInRange(const CompiledProgram &program) {
  std::vector<char> methods(program.functions.size(), 0);
  for (const RecordShape &shape : program.shapes) {
    for (const MethodRef &method : shape.methods) {
      if (method.function >= program.functions.size()) {
        return false;
      }
      methods[method.function] = 1;
    }
  }
  for (std::size_t index = 0; index < program.functions.size(); ++index) {
    const CompiledFunction &function = program.functions[index];
    if (function.arity < 0) {
      return false;
    }
    const auto arity = static_cast<std::uint32_t>(function.arity);
    const std::uint32_t reserved = methods[index] != 0 ? 1u : 0u;
    if (arity > kMaxCount || function.localCount > kMaxCount || arity > kMaxCount - reserved ||
        function.localCount < arity + reserved ||
        !chunkLocalsInRange(function.chunk, function.localCount)) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] bool chunkOperandsInRange(const Chunk &chunk, const CompiledProgram &program) {
  for (const Instruction &instruction : chunk.code) {
    switch (instruction.op) {
    case Op::Const:
      if (instruction.a >= chunk.constants.size()) {
        return false;
      }
      break;
    case Op::LoadGlobal:
    case Op::StoreGlobal:
      if (instruction.a >= program.globalNames.size()) {
        return false;
      }
      break;
    case Op::Call:
      if (instruction.a >= program.functions.size()) {
        return false;
      }
      break;
    case Op::CallNative:
      if (instruction.a > static_cast<std::uint32_t>(NativeId::Percent)) {
        return false;
      }
      break;
    case Op::MakeList:
    case Op::MakeMap:
      if (instruction.a > kMaxCount) {
        return false;
      }
      break;
    case Op::MakeRecord:
    case Op::MakeShape:
      if (instruction.a >= chunk.recordFields.size()) {
        return false;
      }
      break;
    case Op::RecordField:
    case Op::RecordSet:
      if (instruction.a >= chunk.fieldReferences.size()) {
        return false;
      }
      break;
    case Op::CallMethod:
      if (instruction.a >= program.methodNames.size()) {
        return false;
      }
      break;
    default:
      break;
    }
  }
  return true;
}

[[nodiscard]] bool programOperandsInRange(const CompiledProgram &program) {
  if (!chunkOperandsInRange(program.main, program)) {
    return false;
  }
  for (const CompiledFunction &function : program.functions) {
    if (!chunkOperandsInRange(function.chunk, program)) {
      return false;
    }
  }
  return true;
}

void rejectInvalidImage(BytecodeImage &image) {
  if (!image.ok) {
    return;
  }
  if (!programJumpsInRange(image.program) || !programLocalsInRange(image.program) ||
      !programOperandsInRange(image.program) || !programVerified(image.program)) {
    image.ok = false;
    image.program = {};
    image.message = "Файл байткоду пошкоджено.";
  }
}

void readShapes(Reader &reader, CompiledProgram &program) {
  const std::uint32_t names = reader.count();
  program.methodNames.reserve(names);
  for (std::uint32_t index = 0; index < names; ++index) {
    program.methodNames.push_back(reader.field());
  }
  const std::uint32_t shapes = reader.count();
  program.shapes.reserve(shapes);
  for (std::uint32_t index = 0; index < shapes; ++index) {
    RecordShape shape;
    shape.name = reader.text();
    shape.key = reader.text();
    const std::uint32_t methods = reader.count();
    shape.methods.reserve(methods);
    for (std::uint32_t method = 0; method < methods; ++method) {
      MethodRef reference;
      reference.name = reader.text();
      reference.field = reader.field();
      reference.function = reader.u32();
      shape.methods.push_back(std::move(reference));
    }
    program.shapes.push_back(std::move(shape));
  }
}

[[nodiscard]] std::string compressPayload(std::string_view payload) {
  if (payload.empty() || payload.size() > kMaxPayload) {
    return {};
  }
  z_stream stream{};
  if (deflateInit(&stream, Z_BEST_COMPRESSION) != Z_OK) {
    return {};
  }
  std::string output(deflateBound(&stream, static_cast<uLong>(payload.size())), '\0');
  stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(payload.data()));
  stream.avail_in = static_cast<uInt>(payload.size());
  stream.next_out = reinterpret_cast<Bytef *>(output.data());
  stream.avail_out = static_cast<uInt>(output.size());
  const int result = deflate(&stream, Z_FINISH);
  const uLong produced = stream.total_out;
  deflateEnd(&stream);
  if (result != Z_STREAM_END) {
    return {};
  }
  output.resize(produced);
  return output;
}

[[nodiscard]] std::string decompressPayload(std::string_view packed, std::uint32_t rawSize) {
  if (rawSize == 0 || rawSize > kMaxPayload || packed.empty()) {
    return {};
  }
  std::string output(rawSize, '\0');
  z_stream stream{};
  if (inflateInit(&stream) != Z_OK) {
    return {};
  }
  stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(packed.data()));
  stream.avail_in = static_cast<uInt>(packed.size());
  stream.next_out = reinterpret_cast<Bytef *>(output.data());
  stream.avail_out = rawSize;
  const int result = inflate(&stream, Z_FINISH);
  const bool complete =
    result == Z_STREAM_END && stream.total_out == rawSize && stream.total_in == packed.size();
  inflateEnd(&stream);
  if (!complete) {
    return {};
  }
  return output;
}

std::uint32_t readU32(std::string_view bytes, std::size_t offset) {
  std::uint32_t value = 0;
  for (int shift = 0; shift < 32; shift += 8) {
    value |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset++])) << shift;
  }
  return value;
}

std::string encodeInstructionBytes(const Instruction &instruction) {
  Writer writer;
  writer.instruction(instruction);
  return writer.take();
}

std::string encodeConstantBytes(const Constant &constant) {
  Writer writer;
  writer.constant(constant);
  return writer.take();
}

std::string encodePayload(const CompiledProgram &program) {
  Writer writer;
  writer.chunk(program.main);
  writer.u32(static_cast<std::uint32_t>(program.functions.size()));
  for (const CompiledFunction &function : program.functions) {
    writer.text(function.name);
    writer.text(function.key);
    writer.text(function.origin);
    writer.i32(function.arity);
    writer.u32(function.localCount);
    writer.chunk(function.chunk);
  }
  writer.u32(static_cast<std::uint32_t>(program.globalNames.size()));
  for (const std::string &name : program.globalNames) {
    writer.text(name);
  }
  writer.u32(static_cast<std::uint32_t>(program.fieldSymbols.size()));
  for (const std::string &symbol : program.fieldSymbols) {
    writer.text(symbol);
  }
  writer.u32(static_cast<std::uint32_t>(program.files.size()));
  for (const std::string &file : program.files) {
    writer.text(file);
  }
  return writer.take();
}

std::string encodeBytecode(const CompiledProgram &program) {
  Writer writer;
  for (const char byte : kBytecodeMagic) {
    writer.u8(static_cast<std::uint8_t>(byte));
  }
  if (!program.shapes.empty()) {
    const std::string payload = encodePayload(program);
    if (payload.size() > kMaxPayload) {
      return {};
    }
    writer.u32(kBytecodeShapeVersion);
    writer.raw(payload);
    writer.u32(static_cast<std::uint32_t>(program.methodNames.size()));
    for (const FieldName &name : program.methodNames) {
      writer.field(name);
    }
    writer.u32(static_cast<std::uint32_t>(program.shapes.size()));
    for (const RecordShape &shape : program.shapes) {
      writer.text(shape.name);
      writer.text(shape.key);
      writer.u32(static_cast<std::uint32_t>(shape.methods.size()));
      for (const MethodRef &method : shape.methods) {
        writer.text(method.name);
        writer.field(method.field);
        writer.u32(method.function);
      }
    }
    const std::string encoded = writer.take();
    if (encoded.size() > 8 + kMaxPayload) {
      return {};
    }
    return encoded;
  }
  const std::string payload = encodePayload(program);
  if (payload.size() > kMaxPayload) {
    return {};
  }
  const std::string compressed = compressPayload(payload);
  if (!compressed.empty() && compressed.size() + sizeof(std::uint32_t) < payload.size()) {
    writer.u32(kBytecodeCompressedVersion);
    writer.u32(static_cast<std::uint32_t>(payload.size()));
    writer.raw(compressed);
  } else {
    writer.u32(kBytecodeVersion);
    writer.raw(payload);
  }
  return writer.take();
}

BytecodeImage decodeBytecode(std::string_view bytes) {
  BytecodeImage image;
  if (bytes.size() < 8) {
    image.message = "Файл байткоду пошкоджено.";
    return image;
  }
  if (bytes.substr(0, 4) != kBytecodeMagic) {
    image.message = "Файл не є байткодом Солов'я.";
    return image;
  }
  const std::uint32_t version = readU32(bytes, 4);
  if (version == kBytecodeCompressedVersion) {
    if (bytes.size() < 12) {
      image.message = "Файл байткоду пошкоджено.";
      return image;
    }
    const std::uint32_t rawSize = readU32(bytes, 8);
    const std::string payload = decompressPayload(bytes.substr(12), rawSize);
    if (payload.empty()) {
      image.message = "Файл байткоду пошкоджено.";
      return image;
    }
    Reader reader(payload);
    BytecodeImage decoded = readProgram(reader, true);
    rejectInvalidImage(decoded);
    return decoded;
  }
  if (bytes.size() > 8 + kMaxPayload && version != kBytecodeCompressedVersion) {
    image.message = "Файл байткоду пошкоджено.";
    return image;
  }
  if (version == kBytecodeShapeVersion) {
    Reader reader(bytes.substr(8));
    BytecodeImage shaped = readProgram(reader, false);
    if (!shaped.ok) {
      return shaped;
    }
    readShapes(reader, shaped.program);
    if (!reader.ok() || !reader.finished()) {
      shaped.ok = false;
      shaped.program = {};
      shaped.message = reader.ok() ? "Файл байткоду пошкоджено." : reader.message();
    }
    rejectInvalidImage(shaped);
    return shaped;
  }
  if (version != kBytecodeVersion) {
    image.message = "Цей файл зібрано версією байткоду " + std::to_string(version) +
                    ", а програма читає версії " + std::to_string(kBytecodeVersion) + ", " +
                    std::to_string(kBytecodeCompressedVersion) + " і " +
                    std::to_string(kBytecodeShapeVersion) + ".";
    return image;
  }
  if (bytes.size() > 8 + kMaxPayload) {
    image.message = "Файл байткоду пошкоджено.";
    return image;
  }
  Reader reader(bytes.substr(8));
  BytecodeImage decoded = readProgram(reader, true);
  rejectInvalidImage(decoded);
  return decoded;
}

} // namespace ngl::core
