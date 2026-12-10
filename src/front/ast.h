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
struct PropSym;
struct GlobalSym;
struct ClassSym;

// A type as written in the source, e.g. `Int`, `Point?` or `Array<Point?>`.
// Resolved by the checker.
struct TypeNode {
  std::string name;
  SourceLoc loc;
  std::vector<TypeNode> args;  // type arguments: `Array<T>`
  bool nullable = false;       // `T?`
};

// A type parameter declaration, e.g. `T` or `T : Base`.
struct TypeParam {
  std::string name;
  SourceLoc loc;
  std::optional<TypeNode> bound;
};

// --- expressions -------------------------------------------------------------

enum class ExprKind : uint8_t {
  IntLit,
  DoubleLit,
  BoolLit,
  StringLit,
  CharLit,
  NullLit,
  This,
  Super,
  Name,
  Unary,
  Binary,
  IncDec,
  Call,
  MemberCall,
  Range,
  Is,
  Cast,
  If,
  When,
  Block,
  Return,
  Break,
  Continue,
  Member,
  Index,
  NotNull,
  Elvis,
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

// String literal; `value` holds the decoded UTF-8 bytes.
struct StringLit : Expr {
  static constexpr ExprKind kKind = ExprKind::StringLit;
  std::string value;
  StringLit(SourceLoc l) : Expr(kKind, l) {}
};

// Character literal; `value` holds the 32-bit Unicode scalar value.
struct CharLit : Expr {
  static constexpr ExprKind kKind = ExprKind::CharLit;
  uint32_t value = 0;
  CharLit(SourceLoc l) : Expr(kKind, l) {}
};

struct NullLit : Expr {
  static constexpr ExprKind kKind = ExprKind::NullLit;
  NullLit(SourceLoc l) : Expr(kKind, l) {}
};

struct ThisExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::This;
  VarSym* sym = nullptr;  // set by the checker: the method's / constructor's `this`
  ThisExpr(SourceLoc l) : Expr(kKind, l) {}
};

struct SuperExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Super;
  SuperExpr(SourceLoc l) : Expr(kKind, l) {}
};

// A name: a local variable or parameter (`sym`), a property of the enclosing
// class accessed through the implicit `this` (`prop`), or a module global
// (`global`).
struct NameExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Name;
  std::string name;
  VarSym* sym = nullptr;        // set by the checker
  PropSym* prop = nullptr;      // set by the checker (implicit this.name)
  GlobalSym* global = nullptr;  // set by the checker (top-level val/var)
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
  Identical, NotIdentical,  // === !==
};

struct BinaryExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Binary;
  BinaryOp op;
  ExprPtr lhs, rhs;
  BinaryExpr(SourceLoc l, BinaryOp o) : Expr(kKind, l), op(o) {}
};

// `x++`, `++x`, `x--`, `--x`. The target is a NameExpr, MemberExpr or IndexExpr.
struct IncDecExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::IncDec;
  bool increment = true;
  bool prefix = false;
  ExprPtr target;
  IncDecExpr(SourceLoc l) : Expr(kKind, l) {}
};

// Built-in functions and members, resolved by the checker.
enum class Builtin : uint8_t {
  None,
  ToInt, ToLong, ToDouble, ToByte, ToChar,  // primitive conversions
  CharCode,                                 // Char.code -> Int
  Inv,                                      // Int/Long bitwise not
  And, Or, Xor, Shl, Shr, Ushr,      // Int/Long bitwise; And/Or/Xor also Boolean
  Not,                               // Boolean.not()
  StringLength,                      // String.length (bytes)
  ArraySize, ArrayLastIndex,         // array.size, array.lastIndex
  ArrayIndices,                      // array.indices (only as a `for` iterable)
  Println,                           // println(x) / println()
  NewArray,                          // IntArray(n), ..., arrayOfNulls<T>(n)
  ArrayOf,                           // intArrayOf(...), ..., arrayOf(...)
  AllocArray,                        // allocArray<T>(n) (stdlib internal: Array<T> for any T)
  DefaultValue,                      // defaultValue<T>() (stdlib internal: zero/null for T)
  HashOf,                            // hashOf(x) -> Int
};

// Call of a top-level function, a constructor (`Point(1, 2)`), a method of
// the enclosing class through the implicit `this`, or a built-in
// (`println`, `IntArray(n)`, `arrayOfNulls<T>(n)`, ...).
struct CallExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Call;
  std::string callee;
  std::vector<TypeNode> type_args;  // `arrayOfNulls<Point>(n)`
  std::vector<ExprPtr> args;
  FunSym* fn = nullptr;             // set by the checker (function, constructor or method)
  bool implicit_this = false;       // set by the checker: a method called on `this`
  Builtin builtin = Builtin::None;  // set by the checker
  const ClassSym* hash_owner = nullptr;  // set by the checker for HashOf when calling hashCode()
  CallExpr(SourceLoc l) : Expr(kKind, l) {}
};

// `recv.name(args)`, `recv?.name(args)`, or the infix form `recv name arg`.
// Resolves to a built-in or to a method (`fn`).
struct MemberCallExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::MemberCall;
  ExprPtr receiver;
  std::string name;
  SourceLoc name_loc;
  std::vector<TypeNode> type_args;  // `x.foo<Int>(a)`
  std::vector<ExprPtr> args;
  bool infix = false;
  bool safe = false;                // `?.`
  bool is_super_call = false;       // set by the checker for `super.m(...)`
  Builtin builtin = Builtin::None;  // set by the checker
  FunSym* fn = nullptr;             // set by the checker for methods
  const ClassSym* dispatch_owner = nullptr;  // set by the checker: static receiver class/interface
  MemberCallExpr(SourceLoc l) : Expr(kKind, l) {}
};

// Property access `recv.name` or `recv?.name`: a class property (`prop`),
// an enum entry / `entries` (`enum_global`), or a built-in (`s.length`, `a.size`).
struct MemberExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Member;
  ExprPtr receiver;
  std::string name;
  SourceLoc name_loc;
  bool safe = false;                // `?.`
  PropSym* prop = nullptr;          // set by the checker
  GlobalSym* enum_global = nullptr; // set by the checker for `Enum.Entry` / `Enum.entries`
  Builtin builtin = Builtin::None;  // set by the checker
  MemberExpr(SourceLoc l) : Expr(kKind, l) {}
};

// `target[index]` on an array or indexable class/interface (`get`/`set`).
struct IndexExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Index;
  ExprPtr target;
  ExprPtr index;
  FunSym* get_fn = nullptr;                  // set by the checker for class/interface get(index)
  FunSym* set_fn = nullptr;                  // set by the checker for class/interface set(index, value)
  const ClassSym* dispatch_owner = nullptr;  // set by the checker: static target class/interface
  IndexExpr(SourceLoc l) : Expr(kKind, l) {}
};

// `operand!!`
struct NotNullExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::NotNull;
  ExprPtr operand;
  NotNullExpr(SourceLoc l) : Expr(kKind, l) {}
};

// `lhs ?: rhs`
struct ElvisExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Elvis;
  ExprPtr lhs, rhs;
  ElvisExpr(SourceLoc l) : Expr(kKind, l) {}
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

// `operand is target` / `operand !is target`
struct IsExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Is;
  ExprPtr operand;
  TypeNode target;
  bool negated = false;
  const Type* target_type = nullptr;  // set by the checker
  IsExpr(SourceLoc l) : Expr(kKind, l) {}
};

// `operand as target` / `operand as? target`
struct CastExpr : Expr {
  static constexpr ExprKind kKind = ExprKind::Cast;
  ExprPtr operand;
  TypeNode target;
  bool safe = false;  // `as?`
  const Type* target_type = nullptr;  // set by the checker
  CastExpr(SourceLoc l) : Expr(kKind, l) {}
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
  enum Kind : uint8_t { Value, In, NotIn, Is, NotIs } kind = Value;
  ExprPtr expr;                        // value, or RangeExpr for In/NotIn
  std::optional<TypeNode> type_target; // Is / NotIs
  const Type* resolved_type = nullptr; // set by the checker for Is / NotIs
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
  ExprPtr iterable;  // a RangeExpr, an array, `array.indices`, or a List-like class/interface
  ExprPtr body;
  VarSym* sym = nullptr;  // set by the checker
  FunSym* iter_size_fn = nullptr;            // set by the checker for size()/get(i) iteration
  FunSym* iter_get_fn = nullptr;             // set by the checker for size()/get(i) iteration
  const ClassSym* iter_owner = nullptr;      // set by the checker: static iterable class/interface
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
  std::vector<TypeParam> type_params;
  std::vector<Param> params;
  std::optional<TypeNode> ret_type;
  ExprPtr body;           // a BlockExpr, the expression of `= expr`, or null if `is_external`
  bool expr_body = false;
  bool is_private = false;
  bool is_external = false;
  bool is_open = false;
  bool is_abstract = false;
  bool is_override = false;
  bool is_final = false;
  std::string native_name;  // from @Native("..."), if any
  FunSym* sym = nullptr;    // set by the checker
};

// A top-level `val` / `var` (module static).
struct GlobalDecl {
  bool is_val = true;
  bool is_private = false;
  std::string name;
  SourceLoc loc;
  std::optional<TypeNode> type;
  ExprPtr init;
  GlobalSym* sym = nullptr;  // set by the checker
};

// A class constructor parameter: plain, or a property (`val`/`var`).
struct CtorParam {
  enum Kind : uint8_t { Plain, Val, Var } kind = Plain;
  bool is_private = false;
  std::string name;
  SourceLoc loc;
  TypeNode type;
};

// A property declared in a class body: `val x: Int = 1`, `var count = 0`.
struct PropertyDecl {
  bool is_val = true;
  bool is_private = false;
  std::string name;
  SourceLoc loc;
  std::optional<TypeNode> type;
  ExprPtr init;  // required for now
};

// One member of a class body, in source order.
struct ClassMember {
  enum Kind : uint8_t { Property, Init, Method } kind = Property;
  std::unique_ptr<PropertyDecl> prop;  // Property
  std::unique_ptr<BlockExpr> init;     // Init: `init { ... }`
  std::unique_ptr<FunDecl> method;     // Method
};

// One entry of an `enum class`: `Red(255, 0, 0)` or `Plus`.
struct EnumEntryDecl {
  std::string name;
  SourceLoc loc;
  std::vector<ExprPtr> args;
};

// One supertype entry in `: Base<T>(args), IFace1<U>, IFace2`.
struct SuperTypeEntry {
  std::string name;
  SourceLoc loc;
  std::vector<TypeNode> type_args;
  bool has_ctor_call = false;
  std::vector<ExprPtr> ctor_args;
};

// `[open|abstract|sealed|enum] class Name<T>(params) [: supertypes] { members }`
// or `[sealed] interface Name<T> [: supertypes] { members }`.
struct ClassDecl {
  std::string name;
  SourceLoc loc;  // of the name
  std::vector<TypeParam> type_params;
  bool is_private = false;
  bool is_interface = false;
  bool is_open = false;
  bool is_abstract = false;
  bool is_sealed = false;
  bool is_enum = false;
  std::vector<CtorParam> params;
  std::vector<SuperTypeEntry> supertypes;
  std::vector<EnumEntryDecl> enum_entries;
  std::vector<ClassMember> members;
  ClassSym* sym = nullptr;  // set by the checker
};

// Deep AST cloning helpers (used for generic monomorphization).
std::unique_ptr<ClassDecl> clone_class_decl(const ClassDecl& src);
std::unique_ptr<FunDecl> clone_fun_decl(const FunDecl& src);

struct File {
  std::vector<std::unique_ptr<GlobalDecl>> globals;
  std::vector<std::unique_ptr<FunDecl>> funs;
  std::vector<std::unique_ptr<ClassDecl>> classes;
};

}  // namespace kit::front
