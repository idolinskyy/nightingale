#pragma once

#include "core/diagnostic.hpp"

#include <memory>
#include <string>
#include <vector>

namespace ngl::core {

enum class BinaryOp {
  Add,
  Sub,
  Mul,
  Div,
  Equal,
  NotEqual,
  Greater,
  Less,
  GreaterEqual,
  LessEqual,
  And,
  Or,
  Pow,
  Rem
};

enum class ExprKind {
  Number,
  String,
  Bool,
  Empty,
  Name,
  Unary,
  Binary,
  Call,
  NativeCall,
  List,
  Element,
  Character,
  Record,
  Field,
  Shape,
  Method,
  ListOp,
  Map,
  MapValue,
  MapKeys,
  MapHas
};

struct Expr {
  ExprKind kind = ExprKind::Number;
  int line = 1;
  int column = 1;
  SourceSpan span;
  double number = 0;
  bool flag = false;
  std::string text;
  BinaryOp binary = BinaryOp::Add;
  std::vector<std::unique_ptr<Expr>> kids;
  std::vector<std::string> fields;
};

enum class StmtKind {
  Let,
  Print,
  Return,
  Break,
  Continue,
  ListAppend,
  ListRemove,
  ListSet,
  RecordSet,
  MapSet,
  MapRemove,
  Template,
  If,
  While,
  For,
  Func,
  Include,
  ExprStmt,
  Pen
};

struct Stmt {
  StmtKind kind = StmtKind::ExprStmt;
  int line = 1;
  int column = 1;
  SourceSpan span;
  std::string name;
  std::vector<std::string> params;
  std::unique_ptr<Expr> expr;
  std::unique_ptr<Expr> expr2;
  std::unique_ptr<Expr> expr3;
  std::vector<std::unique_ptr<Expr>> args;
  std::vector<std::unique_ptr<Stmt>> thenBody;
  std::vector<std::unique_ptr<Stmt>> elseBody;
};

struct ProgramAst {
  std::vector<std::unique_ptr<Stmt>> statements;
};

} // namespace ngl::core
