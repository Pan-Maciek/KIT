#pragma once

// AST of the .k language.
//
// Nodes are plain structs owned through unique_ptr, tagged with a kind enum
// (LLVM-style `isa`/`cast` via the `as<T>()` helpers). The parser fills in
// the syntax; the checker (sema.h) annotates the tree in place: every Expr
// gets a `type`, names get their symbols, calls their callees.
// The lowering pass (lower.h) only reads the annotated tree.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "front/diag.h"
#include "front/types.h"

namespace kit::front {

struct VarSym;
struct FunSym;

// A type as written in the source, e.g. `Int`. Resolved by the checker.
// (Future: type arguments `List<Int>` and nullability `Int?`.)
struct TypeNode {
  std::string name;
  SourceLoc loc;
  bool nullable = false;  // `T?` (parsed, rejected by the checker for now)
};

// --- expressions -------------------------------------------------------------

enum class ExprKind : uint8_t {
  IntLit,
  DoubleLit,
  BoolLit,
  Name,
  Unary,
  Binary,
  IncDec,
  Call,
  MemberCall,
  Range,
  If,
  When,
  Block,
  Return,
  Break,
  Continue,
};

struct Expr {
  const ExprKind kind;
  SourceLoc loc;
  // Set by the checker.
  const Type* type = nullptr;
  // Set by the checker: evaluating this expression may assign a local
  // variable (contains `++`/`--` or an assignment in a block). Lowering uses
  // it to keep left-to-right evaluation order correct.
  bool mutates = false;

  Expr(const Expr&) = delete;
  Expr& operator=(const Expr&) = delete;
  virtual ~Expr() = default;

  template <typename T>
  T* as() {
    return kind == T::kKind ? static_cast<T*>(this) : nullptr;
  }
  template <typename T>
  const T* as() const {
    return kind == T::kKind ? static_cast<const T*>(this) : nullptr;
  }

 protected:
  Expr(ExprKind k, SourceLoc l) : kind(k), loc(l) {}
};

using ExprPtr = std::unique_ptr<Expr>;

struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

// Integer literal. The parser folds a leading unary minus into `negative`.
// The checker picks Int or Long (from the `L` suffix, the magnitude and the
// expected type).
struct IntLit : Expr {
  static constexpr ExprKind kKind = ExprKind::IntLit;
  uint64_t magnitude = 0;
  bool negative = false;
  bool long_suffix = false;
  IntLit(SourceLoc l) : Expr(kKind, l) {}
  // Signed value; only meaningful once the checker accepted the literal.
  int64_t value() const {
    return negative ? static_cast<int64_t>(0 - magnitude) : static_cast<int64_t>(magnitude);
  }
};

struct DoubleLit : Expr {
  static constexpr ExprKind kKind = ExprKind::DoubleLit;
  double value = 0.0;
  DoubleLit(SourceLoc l) : Expr(kKind, l) {}
};

struct BoolLit : Expr {
  static constexpr ExprKind kKind = ExprKind::BoolLit;
  bool value = false;
  BoolLit(SourceLoc l) : Expr(kKind, l) {}
};

struct NameExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Name;
  std::string name;
  VarSym* sym = nullptr;  // set by the checker
  NameExpr(SourceLoc l) : Expr(kKind, l) {}
};

enum class UnaryOp : uint8_t { Neg, Plus, Not };

struct UnaryExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Unary;
  UnaryOp op;
  ExprPtr operand;
  UnaryExpr(SourceLoc l, UnaryOp o) : Expr(kKind, l), op(o) {}
};

enum class BinaryOp : uint8_t {
  Add, Sub, Mul, Div, Rem,
  Eq, Ne, Lt, Le, Gt, Ge,
  AndAnd, OrOr,
  In, NotIn,  // rhs is a RangeExpr
};

struct BinaryExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Binary;
  BinaryOp op;
  ExprPtr lhs, rhs;
  BinaryExpr(SourceLoc l, BinaryOp o) : Expr(kKind, l), op(o) {}
};

// `x++`, `++x`, `x--`, `--x`. The target is a NameExpr (later: members, indexers).
struct IncDecExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::IncDec;
  bool increment = true;
  bool prefix = false;
  ExprPtr target;
  IncDecExpr(SourceLoc l) : Expr(kKind, l) {}
};

// Call of a top-level function: `f(a, b)`.
struct CallExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Call;
  std::string callee;
  std::vector<ExprPtr> args;
  FunSym* fn = nullptr;  // set by the checker
  CallExpr(SourceLoc l) : Expr(kKind, l) {}
};

// Built-in member functions of primitive types, resolved by the checker.
enum class Builtin : uint8_t {
  None,
  ToInt, ToLong, ToDouble,           // numeric conversions
  Inv,                               // Int/Long bitwise not
  And, Or, Xor, Shl, Shr, Ushr,      // Int/Long bitwise; And/Or/Xor also Boolean
  Not,                               // Boolean.not()
};

// `recv.name(args)`, or the infix form `recv name arg`.
// (Future: methods of classes resolve to a FunSym here.)
struct MemberCallExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::MemberCall;
  ExprPtr receiver;
  std::string name;
  SourceLoc name_loc;
  std::vector<ExprPtr> args;
  bool infix = false;
  Builtin builtin = Builtin::None;  // set by the checker
  MemberCallExpr(SourceLoc l) : Expr(kKind, l) {}
};

enum class RangeKind : uint8_t {
  Inclusive,  // a..b
  Until,      // a until b, a..<b
  DownTo,     // a downTo b
};

// A range/progression. Only valid as a `for` iterable or right of `in`.
struct RangeExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Range;
  RangeKind range_kind = RangeKind::Inclusive;
  ExprPtr start, end;
  ExprPtr step;  // `step s`, or null
  RangeExpr(SourceLoc l) : Expr(kKind, l) {}
};

struct IfExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::If;
  ExprPtr cond;
  ExprPtr then_branch;
  ExprPtr else_branch;  // may be null
  bool used_as_value = false;  // set by the checker
  IfExpr(SourceLoc l) : Expr(kKind, l) {}
};

struct WhenCond {
  enum Kind : uint8_t { Value, In, NotIn } kind = Value;
  ExprPtr expr;  // value, or RangeExpr for In/NotIn
};

struct WhenBranch {
  SourceLoc loc;
  bool is_else = false;
  std::vector<WhenCond> conds;  // empty for else
  ExprPtr body;
};

struct VarDeclStmt;

struct WhenExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::When;
  ExprPtr subject;  // may be null
  // `when (val x = e)`: the subject is bound to a val; then `subject` is null.
  std::unique_ptr<VarDeclStmt> subject_var;
  std::vector<WhenBranch> branches;
  bool used_as_value = false;  // set by the checker
  WhenExpr(SourceLoc l) : Expr(kKind, l) {}
  bool has_subject() const { return subject || subject_var; }
};

// `{ stmts }` as the body of a function, if/when branch or loop. When used as
// a value its value is the last statement, if that is an expression.
struct BlockExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Block;
  std::vector<StmtPtr> stmts;
  SourceLoc rbrace;
  BlockExpr(SourceLoc l) : Expr(kKind, l) {}
};

struct ReturnExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Return;
  ExprPtr value;  // may be null
  ReturnExpr(SourceLoc l) : Expr(kKind, l) {}
};

struct BreakExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Break;
  BreakExpr(SourceLoc l) : Expr(kKind, l) {}
};

struct ContinueExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Continue;
  ContinueExpr(SourceLoc l) : Expr(kKind, l) {}
};

// --- statements ----------------------------------------------------------------

enum class StmtKind : uint8_t { Expr, VarDecl, Assign, While, DoWhile, For };

struct Stmt {
  const StmtKind kind;
  SourceLoc loc;

  Stmt(const Stmt&) = delete;
  Stmt& operator=(const Stmt&) = delete;
  virtual ~Stmt() = default;

  template <typename T>
  T* as() {
    return kind == T::kKind ? static_cast<T*>(this) : nullptr;
  }
  template <typename T>
  const T* as() const {
    return kind == T::kKind ? static_cast<const T*>(this) : nullptr;
  }

 protected:
  Stmt(StmtKind k, SourceLoc l) : kind(k), loc(l) {}
};

struct ExprStmt : Stmt {
  static constexpr StmtKind kKind = StmtKind::Expr;
  ExprPtr expr;
  ExprStmt(SourceLoc l) : Stmt(kKind, l) {}
};

struct VarDeclStmt : Stmt {
  static constexpr StmtKind kKind = StmtKind::VarDecl;
  bool is_val = true;
  std::string name;
  std::optional<TypeNode> type;
  ExprPtr init;  // required for now
  VarSym* sym = nullptr;  // set by the checker
  VarDeclStmt(SourceLoc l) : Stmt(kKind, l) {}
};

// `target = value` or a compound assignment `target op= value`.
struct AssignStmt : Stmt {
  static constexpr StmtKind kKind = StmtKind::Assign;
  std::optional<BinaryOp> op;  // Add..Rem for compound assignment
  ExprPtr target;
  ExprPtr value;
  AssignStmt(SourceLoc l) : Stmt(kKind, l) {}
};

struct WhileStmt : Stmt {
  static constexpr StmtKind kKind = StmtKind::While;
  ExprPtr cond;
  ExprPtr body;
  WhileStmt(SourceLoc l) : Stmt(kKind, l) {}
};

struct DoWhileStmt : Stmt {
  static constexpr StmtKind kKind = StmtKind::DoWhile;
  ExprPtr body;
  ExprPtr cond;  // sees the body's locals (Kotlin rule)
  DoWhileStmt(SourceLoc l) : Stmt(kKind, l) {}
};

struct ForStmt : Stmt {
  static constexpr StmtKind kKind = StmtKind::For;
  std::string var_name;
  SourceLoc var_loc;
  std::optional<TypeNode> var_type;
  ExprPtr iterable;  // a RangeExpr for now
  ExprPtr body;
  VarSym* sym = nullptr;  // set by the checker
  ForStmt(SourceLoc l) : Stmt(kKind, l) {}
};

// --- declarations ----------------------------------------------------------------

struct Param {
  std::string name;
  SourceLoc loc;
  TypeNode type;
};

struct FunDecl {
  std::string name;
  SourceLoc loc;  // of the name
  std::vector<Param> params;
  std::optional<TypeNode> ret_type;
  ExprPtr body;           // a BlockExpr, or the expression of `= expr`
  bool expr_body = false;
  FunSym* sym = nullptr;  // set by the checker
};

struct File {
  std::vector<std::unique_ptr<FunDecl>> funs;
};

}  // namespace kit::front
