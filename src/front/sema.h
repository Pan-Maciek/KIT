#pragma once

// Name resolution and type checking for .k programs.
//
// The checker walks the AST produced by the parser and annotates it in
// place (Expr::type, NameExpr::sym, CallExpr::fn, MemberCallExpr::builtin,
// ...). Symbols live in the Program so the annotated AST can point at them.
// Lowering (lower.h) runs only on a Program that checked without errors.

#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "front/ast.h"
#include "front/diag.h"
#include "front/types.h"

namespace kit::front {

// A local variable, parameter or loop variable.
struct VarSym {
  std::string name;
  const Type* type = nullptr;
  bool is_val = true;
  SourceLoc loc;
};

// A top-level function. (Future: methods, with an owning class symbol.)
struct FunSym {
  enum class State { Pending, InProgress, Done };

  std::string name;
  std::vector<VarSym*> params;
  // Declared return type, or the inferred one for `fun f() = expr` (nullptr
  // until the body has been checked).
  const Type* ret = nullptr;
  FunDecl* decl = nullptr;
  State state = State::Pending;
};

// One compilation unit and everything the passes attach to it.
struct Program {
  TypeContext types;
  std::unique_ptr<File> file;
  std::deque<VarSym> vars;
  std::deque<FunSym> funs;  // in declaration order
};

// Resolves names and checks types; reports errors to `diags`.
// Returns true if the program is well-typed.
bool check_program(Program& program, Diagnostics& diags);

// Where an expression starts in the source (the leftmost token).
SourceLoc start_of(const Expr& e);

}  // namespace kit::front
