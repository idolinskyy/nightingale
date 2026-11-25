#pragma once

#include <string>

namespace ngl::core {

enum class TokenKind {
  End,
  Identifier,
  Number,
  String,
  Period,
  Comma,
  LeftParen,
  RightParen,
  Let,
  Is,
  If,
  Then,
  Else,
  EndBlock,
  While,
  For,
  Each,
  From,
  To,
  Action,
  With,
  AndAlso,
  Gives,
  Return,
  Break,
  Continue,
  Remove,
  Print,
  Include,
  List,
  Element,
  True,
  False,
  Empty,
  And,
  Or,
  Not,
  Add,
  Sub,
  Mul,
  Div,
  Greater,
  Less,
  GreaterEqual,
  LessEqual,
  Equal,
  NotEqual,
  Pow,
  Rem,
};

struct Token {
  TokenKind kind = TokenKind::End;
  std::string text;
  double number = 0;
  int line = 1;
  int column = 1;
  int endLine = 1;
  int endColumn = 1;
};

[[nodiscard]] std::string tokenName(TokenKind kind);

} // namespace ngl::core
