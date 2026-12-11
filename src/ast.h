// ast.h - Syntax tree for MiniC, a small subset of C.
//
// MiniC has one type, 'int', which is a 64-bit signed integer. Programs are a
// list of functions; print(x) writes a number followed by a newline.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace minicc {

enum class ExprKind { Number, Variable, Unary, Binary, LogicalAnd, LogicalOr, Conditional, Assign, Call };

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

struct Expr {
  ExprKind kind;
  int line = 0;
  int64_t value = 0;     // Number
  std::string name;      // Variable, Assign target, Call callee
  std::string op;        // Unary/Binary operator; Assign: "=", "+=", ...
  std::vector<ExprPtr> args;
  // Unary: {operand}  Binary/Logical: {lhs, rhs}  Conditional: {cond, then, else}
  // Assign: {value}   Call: arguments
};

enum class StmtKind { Block, VarDecl, ExprStmt, If, While, For, Return, Break, Continue, Empty };

struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

struct Stmt {
  StmtKind kind;
  int line = 0;
  std::vector<StmtPtr> body;  // Block
  std::string name;           // VarDecl
  ExprPtr expr;               // VarDecl init, ExprStmt, Return value, If/While/For condition
  StmtPtr thenS, elseS;       // If; thenS is also the loop body
  StmtPtr init;               // For
  ExprPtr step;               // For
};

struct FunctionDecl {
  std::string name;
  std::vector<std::string> params;
  StmtPtr body;  // null for a forward declaration
  int line = 0;
};

struct Program {
  std::vector<FunctionDecl> functions;
};

}  // namespace minicc
