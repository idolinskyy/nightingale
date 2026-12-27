#include "core/parser.hpp"

#include "core/lexer.hpp"
#include "internal/names.hpp"
#include "internal/unicode.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace ngl::core {
namespace {

using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;

enum class Prec { None = 0, Or = 1, And = 2, Cmp = 3, Sum = 4, Product = 5, Power = 6 };

[[nodiscard]] int precValue(Prec prec) { return static_cast<int>(prec); }

[[nodiscard]] bool takesBareMath(const std::string &folded) {
  static constexpr const char *names[] = {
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
    "факторіал",
    "перестановки",
    "знак",
    "середнє",
  };
  for (const char *name : names) {
    if (folded == name) {
      return true;
    }
  }
  return false;
}

class Parser {
public:
  Parser(std::vector<Token> tokens, bool allowIncomplete)
      : tokens_(std::move(tokens)), allowIncomplete_(allowIncomplete) {}

  ParseResult parse() {
    while (!check(TokenKind::End) && !result_.incomplete && result_.diagnostics.size() < 20) {
      if (check(TokenKind::Period)) {
        advance();
        continue;
      }
      StmtPtr statement = parseStatement();
      if (statement) {
        result_.program.statements.push_back(std::move(statement));
      }
      if (panic_) {
        synchronize();
        if (check(TokenKind::EndBlock)) {
          advance();
          if (check(TokenKind::Period)) {
            advance();
          }
        }
      }
      if (result_.incomplete) {
        break;
      }
    }
    result_.incomplete = result_.incomplete || incomplete_;
    return std::move(result_);
  }

private:
  std::vector<Token> tokens_;
  std::size_t current_ = 0;
  bool allowIncomplete_ = false;
  bool incomplete_ = false;
  bool panic_ = false;
  bool methodReceiver_ = false;
  bool allowMethod_ = true;
  int actionScope_ = -1;
  std::vector<int> symbolOwners_;
  ParseResult result_;

  [[nodiscard]] const Token &peek() const { return tokens_[current_]; }

  [[nodiscard]] bool check(TokenKind kind) const { return peek().kind == kind; }

  [[nodiscard]] static bool isNameKind(TokenKind kind) {
    return kind == TokenKind::Identifier || kind == TokenKind::Element ||
           kind == TokenKind::Empty || kind == TokenKind::Break || kind == TokenKind::Continue ||
           kind == TokenKind::Remove;
  }

  [[nodiscard]] bool isName() const { return isNameKind(peek().kind); }

  [[nodiscard]] const Token &next() const {
    if (current_ + 1 < tokens_.size()) {
      return tokens_[current_ + 1];
    }
    return tokens_.back();
  }

  const Token &advance() {
    const Token &token = peek();
    if (!check(TokenKind::End)) {
      ++current_;
    }
    return token;
  }

  void noteEnd(const Token &token) {
    if (token.kind == TokenKind::End && allowIncomplete_ && result_.diagnostics.empty()) {
      incomplete_ = true;
      result_.incomplete = true;
    }
  }

  void errorAt(const Token &token, const std::string &message) {
    noteEnd(token);
    if (incomplete_ || panic_) {
      return;
    }
    panic_ = true;
    if (result_.diagnostics.size() < 20) {
      result_.diagnostics.push_back(
        Diagnostic{message, token.line, token.column,
                   SourceSpan{token.line, token.column, token.endLine, token.endColumn}});
    }
  }

  bool expect(TokenKind kind) {
    if (check(kind)) {
      advance();
      return true;
    }
    errorAt(peek(), "Очікувалося " + tokenName(kind) + ", а є " + tokenName(peek().kind) + ".");
    return false;
  }

  [[nodiscard]] static bool startsExpression(TokenKind kind) {
    switch (kind) {
    case TokenKind::Number:
    case TokenKind::LeftParen:
    case TokenKind::String:
    case TokenKind::True:
    case TokenKind::False:
    case TokenKind::Empty:
    case TokenKind::List:
    case TokenKind::Element:
    case TokenKind::Break:
    case TokenKind::Continue:
    case TokenKind::Remove:
    case TokenKind::Identifier:
    case TokenKind::Not:
    case TokenKind::Sub:
      return true;
    default:
      return false;
    }
  }

  [[nodiscard]] bool startsExpression() const { return startsExpression(peek().kind); }

  [[nodiscard]] bool isInWord() const {
    return check(TokenKind::Identifier) &&
           (lowerUtf8(peek().text) == "у" || lowerUtf8(peek().text) == "в");
  }

  [[nodiscard]] bool isActionWord() const {
    if (check(TokenKind::Action)) {
      return true;
    }
    if (!check(TokenKind::Identifier)) {
      return false;
    }
    const std::string folded = lowerUtf8(peek().text);
    if (folded == "дія" || folded == "дію" || folded == "дії" || folded == "дією") {
      return true;
    }
    return nounKey(peek().text) == nounKey("дія");
  }

  [[nodiscard]] bool looksLikeRecordBody() const {
    if (!check(TokenKind::With) || current_ + 2 >= tokens_.size()) {
      return false;
    }
    const Token &field = tokens_[current_ + 1];
    if (field.kind == TokenKind::LeftParen && current_ + 4 < tokens_.size() &&
        isNameKind(tokens_[current_ + 2].kind) &&
        tokens_[current_ + 3].kind == TokenKind::RightParen &&
        startsExpression(tokens_[current_ + 4].kind)) {
      return true;
    }
    if (field.kind == TokenKind::Identifier && startsExpression(tokens_[current_ + 2].kind)) {
      const std::string fieldName = lowerUtf8(field.text);
      return nounKey(fieldName) != lengthKey() && nounKey(fieldName) != nounKey("поле") &&
             fieldName != "кількість" && fieldName != "текст" && fieldName != "число" &&
             fieldName != "літера" && fieldName != "порожній";
    }
    return false;
  }

  void synchronize() {
    panic_ = false;
    if (current_ > 0 && tokens_[current_ - 1].kind == TokenKind::Period) {
      return;
    }
    while (!check(TokenKind::End) && !check(TokenKind::Period) && !check(TokenKind::EndBlock)) {
      advance();
    }
    if (check(TokenKind::Period)) {
      advance();
    }
  }

  [[nodiscard]] ExprPtr makeExpr(ExprKind kind, const Token &token) const {
    auto expr = std::make_unique<Expr>();
    expr->kind = kind;
    expr->line = token.line;
    expr->column = token.column;
    expr->span = SourceSpan{token.line, token.column, token.endLine, token.endColumn};
    expr->text = token.text;
    expr->number = token.number;
    return expr;
  }

  void recordSymbol(const Token &token, SymbolKind kind) {
    Symbol symbol;
    symbol.name = token.text;
    symbol.kind = kind;
    symbol.declaration = SourceSpan{token.line, token.column, token.endLine, token.endColumn};
    symbol.local = actionScope_ >= 0;
    result_.symbols.push_back(std::move(symbol));
    symbolOwners_.push_back(actionScope_);
  }

  StmtPtr parseStatement() {
    const Token start = peek();
    const std::size_t begin = current_;
    const std::size_t diagnosticCount = result_.diagnostics.size();
    StmtPtr statement = parseStatementBody();
    if (result_.diagnostics.size() != diagnosticCount) {
      return nullptr;
    }
    if (statement) {
      const Token &end = current_ > begin ? tokens_[current_ - 1] : start;
      statement->span = SourceSpan{start.line, start.column, end.endLine, end.endColumn};
    }
    return statement;
  }

  StmtPtr parsePen() {
    if (!isName()) {
      return nullptr;
    }
    const std::string folded = lowerUtf8(peek().text);
    const auto noun = [&](const char *word) {
      return isNameKind(next().kind) && lowerUtf8(next().text) == word;
    };
    const bool home = folded == "додому" && next().kind == TokenKind::Period;
    const bool pen = (folded == "опустити" || folded == "підняти") && noun("перо");
    const bool clear = folded == "очистити" && noun("малюнок");
    const bool color = folded == "колір" && noun("пера");
    const bool thickness = folded == "товщина" && noun("пера");
    const bool canvas =
      folded == "полотно" && startsExpression(next().kind) && next().kind != TokenKind::With;
    const bool move =
      (folded == "уперед" || folded == "назад" || folded == "праворуч" || folded == "ліворуч") &&
      startsExpression(next().kind);
    if (!home && !pen && !clear && !color && !thickness && !canvas && !move) {
      return nullptr;
    }
    const Token start = advance();
    if (pen || clear || color || thickness) {
      advance();
    }
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::Pen;
    statement->line = start.line;
    statement->column = start.column;
    statement->name = folded;
    if (color || thickness || move) {
      if (!startsExpression()) {
        errorAt(peek(), color       ? "Очікувався колір пера."
                        : thickness ? "Очікувалося число для товщини пера."
                                    : "Очікувалося число для руху пера.");
        return statement;
      }
      statement->expr = parseExpression();
    } else if (canvas) {
      statement->expr = parseExpression();
      if (!isName() || lowerUtf8(peek().text) != "на") {
        errorAt(peek(), "Очікувалося «на» між шириною і висотою полотна.");
        return statement;
      }
      advance();
      if (!startsExpression()) {
        errorAt(peek(), "Очікувалася висота полотна.");
        return statement;
      }
      statement->expr2 = parseExpression();
    }
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseStatementBody() {
    if (check(TokenKind::Let)) {
      return parseLet();
    }
    if (check(TokenKind::Print)) {
      return parsePrint();
    }
    if (check(TokenKind::Include)) {
      const Token start = advance();
      auto statement = std::make_unique<Stmt>();
      statement->kind = StmtKind::Include;
      statement->line = start.line;
      statement->column = start.column;
      if (!check(TokenKind::String)) {
        errorAt(peek(), "Очікувався шлях до файлу.");
      } else {
        statement->name = advance().text;
      }
      expect(TokenKind::Period);
      return statement;
    }
    if (check(TokenKind::Return)) {
      return parseReturn();
    }
    if ((check(TokenKind::Break) || check(TokenKind::Continue)) &&
        (next().kind == TokenKind::Period || next().kind == TokenKind::End ||
         (next().kind == TokenKind::Identifier && lowerUtf8(next().text) == "цикл"))) {
      const Token start = advance();
      auto statement = std::make_unique<Stmt>();
      statement->kind = start.kind == TokenKind::Break ? StmtKind::Break : StmtKind::Continue;
      statement->line = start.line;
      statement->column = start.column;
      if (check(TokenKind::Identifier) && lowerUtf8(peek().text) == "цикл") {
        advance();
      } else {
        statement->name = start.text;
      }
      expect(TokenKind::Period);
      return statement;
    }
    if (check(TokenKind::Add) || (check(TokenKind::Remove) && startsExpression(next().kind))) {
      return parseChange();
    }
    if (check(TokenKind::If)) {
      return parseIf();
    }
    if (check(TokenKind::While)) {
      return parseWhile();
    }
    if (check(TokenKind::For)) {
      return parseFor();
    }
    if (check(TokenKind::Action)) {
      return parseAction();
    }
    if (isName() && lowerUtf8(peek().text) == "запис" && isNameKind(next().kind) &&
        current_ + 2 < tokens_.size() && lowerUtf8(tokens_[current_ + 2].text) == "має") {
      return parseTemplate();
    }
    if (StmtPtr pen = parsePen()) {
      return pen;
    }
    if (!startsExpression()) {
      errorAt(peek(), "Очікувалося речення, а є " + tokenName(peek().kind) + ".");
      return nullptr;
    }
    const Token start = peek();
    ExprPtr expr = parseExpression();
    expect(TokenKind::Period);
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::ExprStmt;
    statement->line = start.line;
    statement->column = start.column;
    statement->expr = std::move(expr);
    return statement;
  }

  StmtPtr parseListSet(const Token &start) {
    advance();
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::ListSet;
    statement->line = start.line;
    statement->column = start.column;
    const bool outerMethod = allowMethod_;
    allowMethod_ = false;
    statement->expr = parseExpression();
    allowMethod_ = outerMethod;
    if (!check(TokenKind::Identifier) ||
        (lowerUtf8(peek().text) != "у" && lowerUtf8(peek().text) != "в")) {
      errorAt(peek(), "Очікувалося «у» перед списком.");
    } else {
      advance();
    }
    statement->expr2 = parseExpression();
    expect(TokenKind::Is);
    statement->args.push_back(parseExpression());
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseRecordSet(const Token &start) {
    advance();
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::RecordSet;
    statement->line = start.line;
    statement->column = start.column;
    if (!isName()) {
      errorAt(peek(), "Очікувалося ім'я поля.");
      return statement;
    }
    statement->name = advance().text;
    if (!isInWord()) {
      errorAt(peek(), "Очікувалося «у» перед записом.");
    } else {
      advance();
    }
    statement->expr2 = parseExpression();
    expect(TokenKind::Is);
    statement->expr = parseExpression();
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseTemplate() {
    const Token start = advance();
    if (!isName()) {
      errorAt(peek(), "Очікувалося ім'я запису.");
      return nullptr;
    }
    const Token name = advance();
    const std::size_t symbolIndex = result_.symbols.size();
    recordSymbol(name, SymbolKind::Record);
    if (!isName() || lowerUtf8(peek().text) != "має") {
      errorAt(peek(), "Очікувалося «має».");
    } else {
      advance();
    }
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::Template;
    statement->line = start.line;
    statement->column = start.column;
    statement->name = name.text;
    while (!check(TokenKind::End) && !check(TokenKind::EndBlock) && !panic_) {
      if (!check(TokenKind::Action)) {
        errorAt(peek(), "У шаблоні запису очікується дія.");
        break;
      }
      if (StmtPtr method = parseAction()) {
        result_.symbols[symbolIndex].members.push_back(method->name);
        statement->thenBody.push_back(std::move(method));
      }
    }
    expect(TokenKind::EndBlock);
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseLet() {
    const Token start = advance();
    if (check(TokenKind::Element) && next().kind != TokenKind::Is) {
      return parseListSet(start);
    }
    if (isName() && nounKey(peek().text) == nounKey("поле") && next().kind != TokenKind::Is) {
      return parseRecordSet(start);
    }
    if (isName() && lowerUtf8(peek().text) == "значення" && next().kind != TokenKind::Is &&
        lowerUtf8(next().text) != "у" && lowerUtf8(next().text) != "в") {
      return parseMapSet(start);
    }
    if (!isName()) {
      errorAt(peek(), "Очікувалося ім'я.");
      return nullptr;
    }
    const Token name = advance();
    const std::size_t symbolIndex = result_.symbols.size();
    recordSymbol(name, SymbolKind::Value);
    expect(TokenKind::Is);
    ExprPtr value = parseExpression();
    if (value && value->kind == ExprKind::Record) {
      result_.symbols[symbolIndex].kind = SymbolKind::Record;
      result_.symbols[symbolIndex].members = value->fields;
    }
    expect(TokenKind::Period);
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::Let;
    statement->line = start.line;
    statement->column = start.column;
    statement->name = name.text;
    statement->expr = std::move(value);
    return statement;
  }

  StmtPtr parseMapSet(const Token &start) {
    advance();
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::MapSet;
    statement->line = start.line;
    statement->column = start.column;
    const bool outerMethod = allowMethod_;
    allowMethod_ = false;
    statement->expr3 = parseExpression();
    allowMethod_ = outerMethod;
    if (!isInWord()) {
      errorAt(peek(), "Очікувалося «у» перед словником.");
    } else {
      advance();
    }
    statement->expr2 = parseExpression();
    expect(TokenKind::Is);
    statement->expr = parseExpression();
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseChange() {
    const Token start = advance();
    auto statement = std::make_unique<Stmt>();
    statement->kind = start.kind == TokenKind::Add ? StmtKind::ListAppend : StmtKind::ListRemove;
    statement->line = start.line;
    statement->column = start.column;
    statement->expr = parseExpression();
    expect(start.kind == TokenKind::Add ? TokenKind::To : TokenKind::With);
    if (start.kind == TokenKind::Remove && check(TokenKind::Identifier) &&
        lowerUtf8(peek().text) == "словника") {
      statement->kind = StmtKind::MapRemove;
      advance();
      statement->expr2 = parseExpression();
      expect(TokenKind::Period);
      return statement;
    }
    if (!check(TokenKind::Identifier) || lowerUtf8(peek().text) != "списку") {
      errorAt(peek(), start.kind == TokenKind::Remove ? "Очікувалося «списку» або «словника»."
                                                      : "Очікувалося «списку».");
    } else {
      advance();
    }
    statement->expr2 = parseExpression();
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parsePrint() {
    const Token start = advance();
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::Print;
    statement->line = start.line;
    statement->column = start.column;
    if (!check(TokenKind::Period) && !check(TokenKind::End)) {
      statement->args.push_back(parseExpression());
      while (check(TokenKind::Comma)) {
        advance();
        statement->args.push_back(parseExpression());
      }
    }
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseReturn() {
    const Token start = advance();
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::Return;
    statement->line = start.line;
    statement->column = start.column;
    if (!check(TokenKind::Period) && !check(TokenKind::End)) {
      statement->expr = parseExpression();
    }
    expect(TokenKind::Period);
    return statement;
  }

  std::vector<StmtPtr> parseBlock() {
    std::vector<StmtPtr> body;
    while (!check(TokenKind::End) && !check(TokenKind::EndBlock) && !check(TokenKind::Else) &&
           !incomplete_) {
      if (check(TokenKind::Period)) {
        advance();
        continue;
      }
      StmtPtr statement = parseStatement();
      if (statement) {
        body.push_back(std::move(statement));
      }
      if (panic_) {
        synchronize();
      }
      if (incomplete_ || check(TokenKind::End)) {
        break;
      }
    }
    return body;
  }

  StmtPtr parseIf() {
    const Token start = advance();
    ExprPtr condition = parseExpression();
    if (check(TokenKind::Comma)) {
      advance();
    }
    expect(TokenKind::Then);
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::If;
    statement->line = start.line;
    statement->column = start.column;
    statement->expr = std::move(condition);
    statement->thenBody = parseBlock();
    if (check(TokenKind::Else)) {
      advance();
      statement->elseBody = parseBlock();
    }
    expect(TokenKind::EndBlock);
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseWhile() {
    const Token start = advance();
    ExprPtr condition = parseExpression();
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::While;
    statement->line = start.line;
    statement->column = start.column;
    statement->expr = std::move(condition);
    statement->thenBody = parseBlock();
    expect(TokenKind::EndBlock);
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseFor() {
    const Token start = advance();
    expect(TokenKind::Each);
    if (!isName()) {
      errorAt(peek(), "Очікувалося ім'я лічильника.");
      return nullptr;
    }
    const Token name = advance();
    recordSymbol(name, SymbolKind::Value);
    expect(TokenKind::From);
    ExprPtr from = parseExpression();
    expect(TokenKind::To);
    ExprPtr to = parseExpression();
    ExprPtr step;
    if (check(TokenKind::Identifier) && lowerUtf8(peek().text) == "кроком") {
      advance();
      step = parseExpression();
    }
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::For;
    statement->line = start.line;
    statement->column = start.column;
    statement->name = name.text;
    statement->expr = std::move(from);
    statement->expr2 = std::move(to);
    statement->expr3 = std::move(step);
    statement->thenBody = parseBlock();
    expect(TokenKind::EndBlock);
    expect(TokenKind::Period);
    return statement;
  }

  StmtPtr parseAction() {
    const Token start = advance();
    if (!isName()) {
      errorAt(peek(), "Очікувалося ім'я дії.");
      return nullptr;
    }
    const Token name = advance();
    const std::size_t actionIndex = result_.symbols.size();
    recordSymbol(name, SymbolKind::Action);
    const int previousScope = actionScope_;
    actionScope_ = static_cast<int>(actionIndex);
    auto statement = std::make_unique<Stmt>();
    statement->kind = StmtKind::Func;
    statement->line = start.line;
    statement->column = start.column;
    statement->name = name.text;
    if (check(TokenKind::With)) {
      advance();
      if (!isName()) {
        errorAt(peek(), "Очікувалося ім'я параметра.");
      } else {
        const Token param = advance();
        statement->params.push_back(param.text);
        recordSymbol(param, SymbolKind::Parameter);
        while (check(TokenKind::AndAlso) || check(TokenKind::Comma)) {
          advance();
          if (!isName()) {
            errorAt(peek(), "Очікувалося ім'я параметра.");
            break;
          }
          const Token nextParam = advance();
          statement->params.push_back(nextParam.text);
          recordSymbol(nextParam, SymbolKind::Parameter);
        }
      }
    }
    if (check(TokenKind::Gives)) {
      advance();
    }
    statement->thenBody = parseBlock();
    expect(TokenKind::EndBlock);
    expect(TokenKind::Period);
    result_.symbols[actionIndex].parameters = statement->params;
    result_.symbols[actionIndex].arity = statement->params.size();
    const Token &end = current_ > 0 ? tokens_[current_ - 1] : start;
    const SourceSpan scope{start.line, start.column, end.endLine, end.endColumn};
    for (std::size_t index = 0; index < result_.symbols.size(); ++index) {
      if (symbolOwners_[index] == static_cast<int>(actionIndex)) {
        result_.symbols[index].scope = scope;
      }
    }
    actionScope_ = previousScope;
    return statement;
  }

  ExprPtr parseExpression() { return parsePrecedence(Prec::Or); }

  ExprPtr parsePrecedence(Prec minimum) {
    const Token start = peek();
    const std::size_t begin = current_;
    ExprPtr left = parseUnary();
    while (left && infixPrec(peek().kind) >= precValue(minimum)) {
      const Token op = advance();
      const int nextPrec = op.kind == TokenKind::Pow ? infixPrec(op.kind) : infixPrec(op.kind) + 1;
      const Prec next = static_cast<Prec>(nextPrec);
      ExprPtr right = parsePrecedence(next);
      auto binary = std::make_unique<Expr>();
      binary->kind = ExprKind::Binary;
      binary->binary = binaryOf(op.kind);
      binary->line = op.line;
      binary->column = op.column;
      binary->text = op.text;
      const Token &end = current_ > begin ? tokens_[current_ - 1] : start;
      binary->span = SourceSpan{start.line, start.column, end.endLine, end.endColumn};
      binary->kids.push_back(std::move(left));
      binary->kids.push_back(std::move(right));
      left = std::move(binary);
    }
    if (left) {
      const Token &end = current_ > begin ? tokens_[current_ - 1] : start;
      left->span = SourceSpan{start.line, start.column, end.endLine, end.endColumn};
    }
    return left;
  }

  ExprPtr parseUnary() {
    if (check(TokenKind::Not) || check(TokenKind::Sub)) {
      const Token token = advance();
      const bool negate = token.kind == TokenKind::Sub;
      ExprPtr rhs = parsePrecedence(negate ? Prec::Power : Prec::Cmp);
      auto expr = makeExpr(ExprKind::Unary, token);
      expr->flag = negate;
      expr->kids.push_back(std::move(rhs));
      return expr;
    }
    return parsePrimary();
  }

  ExprPtr parsePrimary() {
    if (check(TokenKind::LeftParen)) {
      const bool outerReceiver = methodReceiver_;
      const bool outerMethod = allowMethod_;
      methodReceiver_ = false;
      allowMethod_ = true;
      advance();
      ExprPtr grouped = parseExpression();
      methodReceiver_ = outerReceiver;
      allowMethod_ = outerMethod;
      expect(TokenKind::RightParen);
      return grouped;
    }
    if (check(TokenKind::Element)) {
      const Token start = advance();
      if (check(TokenKind::With)) {
        return parseCall(start);
      }
      if (!startsExpression()) {
        return makeExpr(ExprKind::Name, start);
      }
      auto element = makeExpr(ExprKind::Element, start);
      const bool outerMethod = allowMethod_;
      allowMethod_ = false;
      element->kids.push_back(parseExpression());
      allowMethod_ = outerMethod;
      if (!check(TokenKind::Identifier) ||
          (lowerUtf8(peek().text) != "у" && lowerUtf8(peek().text) != "в")) {
        errorAt(peek(), "Очікувалося «у» перед списком.");
        return element;
      }
      advance();
      element->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
      return element;
    }
    if (check(TokenKind::Empty)) {
      const Token start = advance();
      if (check(TokenKind::With)) {
        return parseCall(start);
      }
      auto empty = makeExpr(ExprKind::Empty, start);
      if (check(TokenKind::Identifier) && lowerUtf8(peek().text) == "значення") {
        advance();
        empty->flag = true;
      }
      return empty;
    }
    if (check(TokenKind::Number)) {
      return makeExpr(ExprKind::Number, advance());
    }
    if (check(TokenKind::String)) {
      return makeExpr(ExprKind::String, advance());
    }
    if (check(TokenKind::True) || check(TokenKind::False)) {
      const Token token = advance();
      auto expr = makeExpr(ExprKind::Bool, token);
      expr->flag = token.kind == TokenKind::True;
      return expr;
    }
    if (check(TokenKind::List)) {
      return parseList();
    }
    if (isName()) {
      const Token name = advance();
      const std::string folded = lowerUtf8(name.text);
      if (folded == "порожній" && check(TokenKind::Identifier) &&
          lowerUtf8(peek().text) == "запис") {
        advance();
        return makeExpr(ExprKind::Record, name);
      }
      if (folded == "порожній" && check(TokenKind::Identifier) &&
          lowerUtf8(peek().text) == "словник") {
        advance();
        auto empty = makeExpr(ExprKind::Map, name);
        empty->flag = true;
        empty->text = "словник";
        return empty;
      }
      if (folded == "прочитати" && check(TokenKind::Identifier) &&
          lowerUtf8(peek().text) == "файл") {
        advance();
        Token fileName = name;
        fileName.text = "прочитати файл";
        if (check(TokenKind::With)) {
          return parseCall(fileName);
        }
        auto call = makeExpr(ExprKind::Call, fileName);
        if (!startsExpression()) {
          errorAt(peek(), "Очікувався шлях до файлу.");
          return call;
        }
        call->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
        return call;
      }
      if (lowerUtf8(name.text) == "значення" && startsExpression() && !isInWord()) {
        auto value = makeExpr(ExprKind::MapValue, name);
        const bool outerMethod = allowMethod_;
        allowMethod_ = false;
        value->kids.push_back(parseExpression());
        allowMethod_ = outerMethod;
        if (!isInWord()) {
          errorAt(peek(), "Очікувалося «у» перед словником.");
          return value;
        }
        advance();
        value->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
        return value;
      }
      if (lowerUtf8(name.text) == "ключі" && startsExpression()) {
        auto keys = makeExpr(ExprKind::MapKeys, name);
        keys->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
        return keys;
      }
      if (nounKey(name.text) == nounKey("поле") && isName() && current_ + 1 < tokens_.size() &&
          tokens_[current_ + 1].kind == TokenKind::Identifier &&
          (lowerUtf8(tokens_[current_ + 1].text) == "у" ||
           lowerUtf8(tokens_[current_ + 1].text) == "в")) {
        auto field = makeExpr(ExprKind::Field, name);
        field->text = advance().text;
        advance();
        field->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
        return field;
      }
      if (looksLikeRecordBody()) {
        ExprPtr record = parseRecord(name);
        if (folded != "запис" && record) {
          record->kind = ExprKind::Shape;
          record->text = name.text;
        }
        return record;
      }
      if (folded == "словник" && check(TokenKind::With)) {
        return parseMap(name);
      }
      if (ExprPtr listed = parseListOperation(name)) {
        return listed;
      }
      if (check(TokenKind::With)) {
        if (methodReceiver_) {
          return makeExpr(ExprKind::Name, name);
        }
        return parseCall(name);
      }
      if (allowMethod_ && isInWord() && current_ + 1 < tokens_.size() &&
          startsExpression(tokens_[current_ + 1].kind)) {
        return parseMethod(name);
      }
      if (folded == "запис") {
        auto record = makeExpr(ExprKind::Record, name);
        record->flag = true;
        return record;
      }
      if (folded == "словник") {
        auto map = makeExpr(ExprKind::Map, name);
        map->flag = true;
        return map;
      }
      if (folded == "літера" && startsExpression()) {
        auto character = makeExpr(ExprKind::Character, name);
        const bool outerMethod = allowMethod_;
        allowMethod_ = false;
        character->kids.push_back(parseExpression());
        allowMethod_ = outerMethod;
        if (!check(TokenKind::Identifier) ||
            (lowerUtf8(peek().text) != "у" && lowerUtf8(peek().text) != "в")) {
          errorAt(peek(), "Очікувалося «у» перед текстом.");
          return character;
        }
        advance();
        character->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
        return character;
      }
      if ((folded == "кількість" || folded == "текст" || folded == "число") && startsExpression()) {
        auto call = makeExpr(ExprKind::NativeCall, name);
        call->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
        return call;
      }
      if ((nounKey(name.text) == lengthKey() || folded == "модуль" || folded == "округлити" ||
           folded == "квадратний-корінь" || folded == "донизу" || folded == "догори" ||
           folded == "сіяти" || takesBareMath(folded)) &&
          startsExpression()) {
        auto call = makeExpr(ExprKind::Call, name);
        call->text = name.text;
        call->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
        return call;
      }
      return makeExpr(ExprKind::Name, name);
    }
    errorAt(peek(), "Очікувався вираз, а є " + tokenName(peek().kind) + ".");
    return nullptr;
  }

  ExprPtr parseList() {
    const Token start = advance();
    auto list = makeExpr(ExprKind::List, start);
    if (!check(TokenKind::With)) {
      return list;
    }
    advance();
    if (!startsExpression()) {
      errorAt(peek(), "Очікувався елемент списку.");
      return list;
    }
    list->kids.push_back(parseExpression());
    while (check(TokenKind::Comma) || check(TokenKind::AndAlso)) {
      advance();
      list->kids.push_back(parseExpression());
    }
    return list;
  }

  void expectActionWord() {
    if (!isActionWord()) {
      errorAt(peek(), "Очікувалося «дією».");
      return;
    }
    advance();
  }

  [[nodiscard]] std::string takeActionName() {
    expectActionWord();
    if (!isName()) {
      errorAt(peek(), "Очікувалося ім'я дії.");
      return {};
    }
    return advance().text;
  }

  void expectInWord() {
    if (!isInWord()) {
      errorAt(peek(), "Очікувалося «у».");
      return;
    }
    advance();
  }

  ExprPtr parseListOperation(const Token &name) {
    const std::string folded = lowerUtf8(name.text);
    const bool filter = folded == "відібрати";
    const bool sort = folded == "впорядкувати";
    const bool map = folded == "перетворити";
    const bool reverse = folded == "обернути";
    const bool concat = folded == "з'єднати" || folded == "з’єднати";
    const bool unique = folded == "унікальні";
    const bool fold = folded == "скласти";
    const bool every = folded == "усі";
    const bool some = folded == "якесь";
    const bool find = folded == "знайти";
    const bool index = folded == "номер";
    const bool contains = folded == "містить";
    if (contains && check(TokenKind::Identifier) && lowerUtf8(peek().text) == "ключ") {
      advance();
      auto has = makeExpr(ExprKind::MapHas, name);
      has->kids.push_back(parseExpression());
      expectInWord();
      has->kids.push_back(parseExpression());
      return has;
    }
    if (!filter && !sort && !map && !reverse && !concat && !unique && !fold && !every && !some &&
        !find && !index && !contains) {
      return nullptr;
    }
    if ((index || contains) && isInWord()) {
      return nullptr;
    }
    if (check(TokenKind::With) || (!startsExpression() && !find && !index && !contains)) {
      return nullptr;
    }
    if ((find || index || contains) && !startsExpression() && !isActionWord()) {
      return nullptr;
    }
    auto expr = makeExpr(ExprKind::ListOp, name);
    if (filter) {
      expr->text = "відібрати";
    } else if (sort) {
      expr->text = "впорядкувати";
    } else if (map) {
      expr->text = "перетворити";
    } else if (reverse) {
      expr->text = "обернути";
    } else if (concat) {
      expr->text = "з'єднати";
    } else if (unique) {
      expr->text = "унікальні";
    } else if (fold) {
      expr->text = "скласти";
    } else if (every) {
      expr->text = "усі";
    } else if (some) {
      expr->text = "якесь";
    } else if (find) {
      expr->text = "знайти";
    } else if (contains) {
      expr->text = "містить";
    } else {
      expr->text = "номер";
    }
    if (find || (index && isActionWord())) {
      if (index) {
        expr->text = "номер-дії";
      }
      expr->fields.push_back(takeActionName());
      expectInWord();
      expr->kids.push_back(parseExpression());
      return expr;
    }
    if (index || contains) {
      expr->kids.push_back(parseExpression());
      expectInWord();
      expr->kids.push_back(parseExpression());
      return expr;
    }
    expr->kids.push_back(parseExpression());
    if (concat) {
      if (!check(TokenKind::AndAlso)) {
        errorAt(peek(), "Очікувалося «та».");
      } else {
        advance();
      }
      expr->kids.push_back(parseExpression());
      return expr;
    }
    if (filter || sort || map || fold || every || some) {
      expr->fields.push_back(takeActionName());
    }
    if (fold && check(TokenKind::From)) {
      advance();
      expr->flag = true;
      expr->kids.push_back(parseExpression());
    }
    return expr;
  }

  ExprPtr parseMethod(const Token &name) {
    auto method = makeExpr(ExprKind::Method, name);
    method->text = name.text;
    advance();
    methodReceiver_ = true;
    method->kids.push_back(parsePrecedence(static_cast<Prec>(precValue(Prec::Product) + 1)));
    methodReceiver_ = false;
    method->fields.push_back({});
    if (!check(TokenKind::With)) {
      return method;
    }
    advance();
    if (!startsExpression()) {
      errorAt(peek(), "Очікувався аргумент дії «" + name.text + "».");
      return method;
    }
    bool named = false;
    bool positional = false;
    parseCallArgument(*method, named, positional);
    while (check(TokenKind::Comma) || check(TokenKind::AndAlso)) {
      advance();
      if (!startsExpression()) {
        errorAt(peek(), "Очікувався аргумент дії «" + name.text + "».");
        break;
      }
      parseCallArgument(*method, named, positional);
    }
    return method;
  }

  ExprPtr parseMap(const Token &start) {
    advance();
    auto map = makeExpr(ExprKind::Map, start);
    if (!startsExpression()) {
      errorAt(peek(), "Очікувався ключ словника.");
      return map;
    }
    map->kids.push_back(parseExpression());
    if (!startsExpression()) {
      errorAt(peek(), "Очікувалося значення словника.");
      return map;
    }
    map->kids.push_back(parseExpression());
    while (check(TokenKind::Comma) || check(TokenKind::AndAlso)) {
      advance();
      if (!startsExpression()) {
        errorAt(peek(), "Очікувався ключ словника.");
        return map;
      }
      map->kids.push_back(parseExpression());
      if (!startsExpression()) {
        errorAt(peek(), "Очікувалося значення словника.");
        return map;
      }
      map->kids.push_back(parseExpression());
    }
    return map;
  }

  ExprPtr parseRecord(const Token &start) {
    advance();
    auto record = makeExpr(ExprKind::Record, start);
    do {
      const bool groupedName = check(TokenKind::LeftParen);
      if (groupedName) {
        advance();
      }
      if (!isName()) {
        errorAt(peek(), "Очікувалося ім'я поля.");
        return record;
      }
      record->fields.push_back(advance().text);
      if (groupedName) {
        expect(TokenKind::RightParen);
      }
      record->kids.push_back(parseExpression());
      if (!check(TokenKind::Comma) && !check(TokenKind::AndAlso)) {
        break;
      }
      advance();
    } while (!incomplete_ && !panic_);
    return record;
  }

  [[nodiscard]] bool startsNamedArgument() const {
    return isName() && next().kind == TokenKind::Equal;
  }

  void parseCallArgument(Expr &call, bool &named, bool &positional) {
    if (startsNamedArgument()) {
      if (positional) {
        errorAt(peek(), "Іменований аргумент не можна змішувати з позиційним.");
      }
      named = true;
      const Token parameter = advance();
      advance();
      call.fields.push_back(parameter.text);
      call.kids.push_back(parseExpression());
      return;
    }
    if (named) {
      errorAt(peek(), "Після іменованого аргументу очікується ім'я параметра.");
    }
    positional = true;
    call.fields.push_back({});
    call.kids.push_back(parseExpression());
  }

  ExprPtr parseCall(const Token &name) {
    advance();
    auto call = makeExpr(ExprKind::Call, name);
    call->text = name.text;
    if (!startsExpression()) {
      errorAt(peek(), "Очікувався аргумент дії «" + name.text + "».");
      return call;
    }
    bool named = false;
    bool positional = false;
    parseCallArgument(*call, named, positional);
    while (check(TokenKind::Comma) || check(TokenKind::AndAlso)) {
      advance();
      if (!startsExpression()) {
        errorAt(peek(), "Очікувався аргумент дії «" + name.text + "».");
        break;
      }
      parseCallArgument(*call, named, positional);
    }
    return call;
  }

  [[nodiscard]] static int infixPrec(TokenKind kind) {
    switch (kind) {
    case TokenKind::Or:
      return precValue(Prec::Or);
    case TokenKind::And:
      return precValue(Prec::And);
    case TokenKind::Equal:
    case TokenKind::NotEqual:
    case TokenKind::Greater:
    case TokenKind::Less:
    case TokenKind::GreaterEqual:
    case TokenKind::LessEqual:
      return precValue(Prec::Cmp);
    case TokenKind::Add:
    case TokenKind::Sub:
      return precValue(Prec::Sum);
    case TokenKind::Mul:
    case TokenKind::Div:
    case TokenKind::Rem:
      return precValue(Prec::Product);
    case TokenKind::Pow:
      return precValue(Prec::Power);
    default:
      return precValue(Prec::None);
    }
  }

  [[nodiscard]] static BinaryOp binaryOf(TokenKind kind) {
    switch (kind) {
    case TokenKind::Or:
      return BinaryOp::Or;
    case TokenKind::And:
      return BinaryOp::And;
    case TokenKind::Equal:
      return BinaryOp::Equal;
    case TokenKind::NotEqual:
      return BinaryOp::NotEqual;
    case TokenKind::Greater:
      return BinaryOp::Greater;
    case TokenKind::Less:
      return BinaryOp::Less;
    case TokenKind::GreaterEqual:
      return BinaryOp::GreaterEqual;
    case TokenKind::LessEqual:
      return BinaryOp::LessEqual;
    case TokenKind::Sub:
      return BinaryOp::Sub;
    case TokenKind::Mul:
      return BinaryOp::Mul;
    case TokenKind::Div:
      return BinaryOp::Div;
    case TokenKind::Pow:
      return BinaryOp::Pow;
    case TokenKind::Rem:
      return BinaryOp::Rem;
    case TokenKind::Add:
    default:
      return BinaryOp::Add;
    }
  }
};

void dumpExpr(const Expr *expr, std::string &out, int indent);

void writeIndent(std::string &out, int indent) {
  out.append(static_cast<std::size_t>(indent), ' ');
}

void dumpStmt(const Stmt &statement, std::string &out, int indent) {
  writeIndent(out, indent);
  switch (statement.kind) {
  case StmtKind::Let:
    out += "нехай " + statement.name + "\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    break;
  case StmtKind::Print:
    out += "написати\n";
    for (const auto &arg : statement.args) {
      dumpExpr(arg.get(), out, indent + 2);
    }
    break;
  case StmtKind::Return:
    out += "повернути\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    break;
  case StmtKind::Break:
    out += "зупинити\n";
    break;
  case StmtKind::Continue:
    out += "далі\n";
    break;
  case StmtKind::ListAppend:
  case StmtKind::ListRemove:
    out += statement.kind == StmtKind::ListAppend ? "додати до списку\n" : "прибрати зі списку\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    dumpExpr(statement.expr2.get(), out, indent + 2);
    break;
  case StmtKind::ListSet:
    out += "нехай елемент\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    dumpExpr(statement.expr2.get(), out, indent + 2);
    for (const auto &arg : statement.args) {
      dumpExpr(arg.get(), out, indent + 2);
    }
    break;
  case StmtKind::RecordSet:
    out += "нехай поле " + statement.name + "\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    dumpExpr(statement.expr2.get(), out, indent + 2);
    break;
  case StmtKind::MapSet:
    out += "нехай значення\n";
    dumpExpr(statement.expr3.get(), out, indent + 2);
    dumpExpr(statement.expr2.get(), out, indent + 2);
    dumpExpr(statement.expr.get(), out, indent + 2);
    break;
  case StmtKind::MapRemove:
    out += "прибрати зі словника\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    dumpExpr(statement.expr2.get(), out, indent + 2);
    break;
  case StmtKind::Template:
    out += "запис " + statement.name + "\n";
    for (const auto &child : statement.thenBody) {
      dumpStmt(*child, out, indent + 2);
    }
    break;
  case StmtKind::If:
    out += "якщо\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    writeIndent(out, indent);
    out += "тоді\n";
    for (const auto &child : statement.thenBody) {
      dumpStmt(*child, out, indent + 2);
    }
    if (!statement.elseBody.empty()) {
      writeIndent(out, indent);
      out += "інакше\n";
      for (const auto &child : statement.elseBody) {
        dumpStmt(*child, out, indent + 2);
      }
    }
    break;
  case StmtKind::While:
    out += "поки\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    for (const auto &child : statement.thenBody) {
      dumpStmt(*child, out, indent + 2);
    }
    break;
  case StmtKind::For:
    out += "для " + statement.name + "\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    dumpExpr(statement.expr2.get(), out, indent + 2);
    if (statement.expr3) {
      dumpExpr(statement.expr3.get(), out, indent + 2);
    }
    for (const auto &child : statement.thenBody) {
      dumpStmt(*child, out, indent + 2);
    }
    break;
  case StmtKind::Include:
    out += "включити " + statement.name + "\n";
    break;
  case StmtKind::Func:
    out += "дія " + statement.name;
    if (!statement.params.empty()) {
      out += " з";
      for (const std::string &param : statement.params) {
        out += " " + param;
      }
    }
    out += "\n";
    for (const auto &child : statement.thenBody) {
      dumpStmt(*child, out, indent + 2);
    }
    break;
  case StmtKind::ExprStmt:
    out += "вираз\n";
    dumpExpr(statement.expr.get(), out, indent + 2);
    break;
  case StmtKind::Pen:
    out += "перо " + statement.name + "\n";
    if (statement.expr) {
      dumpExpr(statement.expr.get(), out, indent + 2);
    }
    if (statement.expr2) {
      dumpExpr(statement.expr2.get(), out, indent + 2);
    }
    break;
  }
}

const char *binaryName(BinaryOp op) {
  switch (op) {
  case BinaryOp::Add:
    return "додати";
  case BinaryOp::Sub:
    return "відняти";
  case BinaryOp::Mul:
    return "помножити";
  case BinaryOp::Div:
    return "поділити";
  case BinaryOp::Equal:
    return "дорівнює";
  case BinaryOp::NotEqual:
    return "не дорівнює";
  case BinaryOp::Greater:
    return "більша";
  case BinaryOp::Less:
    return "менша";
  case BinaryOp::GreaterEqual:
    return "не менша";
  case BinaryOp::LessEqual:
    return "не більша";
  case BinaryOp::And:
    return "і";
  case BinaryOp::Or:
    return "або";
  case BinaryOp::Pow:
    return "степінь";
  case BinaryOp::Rem:
    return "остача";
  }
  return "операція";
}

void dumpExpr(const Expr *expr, std::string &out, int indent) {
  writeIndent(out, indent);
  if (expr == nullptr) {
    out += "порожньо\n";
    return;
  }
  switch (expr->kind) {
  case ExprKind::Number:
    if (std::isfinite(expr->number) && expr->number == std::trunc(expr->number) &&
        std::abs(expr->number) < 1e15) {
      out += "число " + std::format("{}", static_cast<long long>(expr->number)) + "\n";
    } else {
      out += "число " + std::format("{}", expr->number) + "\n";
    }
    break;
  case ExprKind::String:
    out += "текст «" + expr->text + "»\n";
    break;
  case ExprKind::Bool:
    out += std::string(expr->flag ? "так" : "ні") + "\n";
    break;
  case ExprKind::Empty:
    out += "порожнє\n";
    break;
  case ExprKind::Name:
    out += "ім'я " + expr->text + "\n";
    break;
  case ExprKind::Unary:
    out += "не\n";
    dumpExpr(expr->kids.empty() ? nullptr : expr->kids.front().get(), out, indent + 2);
    break;
  case ExprKind::Binary:
    out += binaryName(expr->binary);
    out += "\n";
    dumpExpr(expr->kids.size() > 0 ? expr->kids[0].get() : nullptr, out, indent + 2);
    dumpExpr(expr->kids.size() > 1 ? expr->kids[1].get() : nullptr, out, indent + 2);
    break;
  case ExprKind::Call:
  case ExprKind::NativeCall:
    out += "виклик " + expr->text + "\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::List:
    out += "список\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::Element:
    out += "елемент\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::Character:
    out += "літера\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::Record:
    out += "запис\n";
    for (std::size_t index = 0; index < expr->kids.size(); ++index) {
      writeIndent(out, indent + 2);
      out += expr->fields[index] + "\n";
      dumpExpr(expr->kids[index].get(), out, indent + 4);
    }
    break;
  case ExprKind::Field:
    out += "поле " + expr->text + "\n";
    dumpExpr(expr->kids.empty() ? nullptr : expr->kids.front().get(), out, indent + 2);
    break;
  case ExprKind::Shape:
    out += "шаблон " + expr->text + "\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::Method:
    out += "дія запису " + expr->text + "\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::ListOp:
    out += "список " + expr->text + "\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::Map:
    out += "словник\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::MapValue:
    out += "значення\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  case ExprKind::MapKeys:
    out += "ключі\n";
    dumpExpr(expr->kids.empty() ? nullptr : expr->kids.front().get(), out, indent + 2);
    break;
  case ExprKind::MapHas:
    out += "містить ключ\n";
    for (const auto &kid : expr->kids) {
      dumpExpr(kid.get(), out, indent + 2);
    }
    break;
  }
}

} // namespace

ParseResult parse(std::string_view source, bool allowIncomplete) {
  const LexResult lexed = lex(source);
  Parser parser(lexed.tokens, allowIncomplete && lexed.diagnostics.empty());
  ParseResult result = parser.parse();
  result.diagnostics.insert(result.diagnostics.end(), lexed.diagnostics.begin(),
                            lexed.diagnostics.end());
  std::stable_sort(result.diagnostics.begin(), result.diagnostics.end(),
                   [](const Diagnostic &left, const Diagnostic &right) {
                     return left.line < right.line ||
                            (left.line == right.line && left.column < right.column);
                   });
  if (result.diagnostics.size() > 20) {
    result.diagnostics.resize(20);
  }
  return result;
}

std::string dumpProgram(const ProgramAst &program) {
  std::string out;
  for (const auto &statement : program.statements) {
    dumpStmt(*statement, out, 0);
  }
  return out;
}

} // namespace ngl::core
