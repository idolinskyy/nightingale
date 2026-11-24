#pragma once

#include <memory>
#include <string>
#include <vector>

namespace ngl::core {

enum class BinaryOp { Add, Sub, Mul, Div, Equal, NotEqual, Greater, Less, And, Or };

enum class ExprKind { Number, String, Bool, Name, Unary, Binary, Call, List };

struct Expr {
  ExprKind kind = ExprKind::Number;
  int line = 1;
  int column = 1;
  double number = 0;
  bool flag = false;
  std::string text;
  BinaryOp binary = BinaryOp::Add;
  std::vector<std::unique_ptr<Expr>> kids;
};

enum class StmtKind { Let, Print, Return, If, While, For, Func, ExprStmt };

struct Stmt {
  StmtKind kind = StmtKind::ExprStmt;
  int line = 1;
  int column = 1;
  std::string name;
  std::vector<std::string> params;
  std::unique_ptr<Expr> expr;
  std::unique_ptr<Expr> expr2;
  std::vector<std::unique_ptr<Expr>> args;
  std::vector<std::unique_ptr<Stmt>> thenBody;
  std::vector<std::unique_ptr<Stmt>> elseBody;
};

struct ProgramAst {
  std::vector<std::unique_ptr<Stmt>> statements;
};

} // namespace ngl::core
