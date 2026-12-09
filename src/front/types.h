#pragma once

// Semantic (source-level) types of the .k language.
//
// Types are interned in a TypeContext and compared by pointer. Today there
// are only primitives plus a few internal kinds, but the representation is
// meant to grow: a class type will carry its ClassSymbol, a generic
// instantiation its type arguments, and `T?` a nullable flag, all interned
// the same way (TypeContext::range_of is the first example of a
// parameterized type).

#include <deque>
#include <string>

namespace kit::front {

enum class TypeKind : unsigned char {
  Error,    // result of an ill-typed expression; suppresses follow-up errors
  Nothing,  // type of return/break/continue: the expression never completes
  Unit,
  Int,      // i32
  Long,     // i64
  Double,   // f64
  Boolean,  // bool
  Range,    // internal: `a..b`, `a until b`, ...; elem() is Int or Long
};

class Type {
 public:
  TypeKind kind() const { return kind_; }
  // Element type of a Range; nullptr otherwise.
  const Type* elem() const { return elem_; }

  bool is(TypeKind k) const { return kind_ == k; }
  bool is_error() const { return kind_ == TypeKind::Error; }
  bool is_nothing() const { return kind_ == TypeKind::Nothing; }
  bool is_unit() const { return kind_ == TypeKind::Unit; }
  // Int, Long or Double.
  bool is_numeric() const {
    return kind_ == TypeKind::Int || kind_ == TypeKind::Long || kind_ == TypeKind::Double;
  }
  bool is_integral() const { return kind_ == TypeKind::Int || kind_ == TypeKind::Long; }
  // Types whose values occupy an IR register (Unit and Nothing do not).
  bool has_value() const { return is_numeric() || kind_ == TypeKind::Boolean; }

  std::string name() const;

 private:
  friend class TypeContext;
  Type(TypeKind k, const Type* elem) : kind_(k), elem_(elem) {}

  TypeKind kind_;
  const Type* elem_ = nullptr;
};

// Owns and interns all types of one compilation.
class TypeContext {
 public:
  TypeContext();
  TypeContext(const TypeContext&) = delete;
  TypeContext& operator=(const TypeContext&) = delete;

  const Type* error() const { return error_; }
  const Type* nothing() const { return nothing_; }
  const Type* unit() const { return unit_; }
  const Type* int_() const { return int_t_; }
  const Type* long_() const { return long_t_; }
  const Type* double_() const { return double_t_; }
  const Type* boolean() const { return bool_t_; }
  const Type* range_of(const Type* elem);

 private:
  const Type* make(TypeKind k, const Type* elem = nullptr);

  std::deque<Type> types_;
  const Type* error_;
  const Type* nothing_;
  const Type* unit_;
  const Type* int_t_;
  const Type* long_t_;
  const Type* double_t_;
  const Type* bool_t_;
};

}  // namespace kit::front
