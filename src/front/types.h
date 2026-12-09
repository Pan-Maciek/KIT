#pragma once

// Semantic (source-level) types of the .k language.
//
// Types are interned in a TypeContext and compared by pointer. A type is a
// kind plus parameters: the element type of a range or array, the class
// symbol of a class type, and a nullability flag (`T?`). Every combination
// is interned once, so `nullable(Point)` always returns the same pointer.

#include <deque>
#include <string>

namespace kit::front {

struct ClassSym;

enum class TypeKind : unsigned char {
  Error,    // result of an ill-typed expression; suppresses follow-up errors
  Nothing,  // type of return/break/continue: the expression never completes
  Unit,
  Int,      // i32
  Long,     // i64
  Double,   // f64
  Boolean,  // bool
  Byte,     // i32 register (sign-extended); u8 in a ByteArray / field
  Char,     // i32 register (32-bit Unicode scalar value)
  Range,    // internal: `a..b`, `a until b`, ...; elem() is Int, Long or Char
  Null,     // type of the `null` literal (Kotlin's `Nothing?`)
  String,   // ref<String>
  Class,    // ref<C>; cls() is the class
  Array,    // ref<E[]>; elem() is the element type (IntArray: Int, Array<Point?>: Point?)
};

class Type {
 public:
  TypeKind kind() const { return kind_; }
  // Element type of a Range or Array; nullptr otherwise.
  const Type* elem() const { return elem_; }
  // Class of a Class type; nullptr otherwise.
  const ClassSym* cls() const { return cls_; }
  // `T?` (always true for Null).
  bool nullable() const { return nullable_; }

  bool is(TypeKind k) const { return kind_ == k; }
  bool is_error() const { return kind_ == TypeKind::Error; }
  bool is_nothing() const { return kind_ == TypeKind::Nothing; }
  bool is_unit() const { return kind_ == TypeKind::Unit; }
  // Int, Long or Double (not nullable).
  bool is_numeric() const {
    return !nullable_ && (kind_ == TypeKind::Int || kind_ == TypeKind::Long || kind_ == TypeKind::Double);
  }
  bool is_integral() const { return !nullable_ && (kind_ == TypeKind::Int || kind_ == TypeKind::Long); }
  // Int, Long, Double, Boolean, Byte or Char (possibly nullable: `Int?` exists only
  // transiently, as the value of a safe call that `?:` consumes).
  bool is_primitive_kind() const {
    return kind_ == TypeKind::Int || kind_ == TypeKind::Long || kind_ == TypeKind::Double ||
           kind_ == TypeKind::Boolean || kind_ == TypeKind::Byte || kind_ == TypeKind::Char;
  }
  // Types whose values are GC references: String, classes, arrays, and null.
  bool is_ref() const {
    return kind_ == TypeKind::String || kind_ == TypeKind::Class || kind_ == TypeKind::Array ||
           kind_ == TypeKind::Null;
  }
  // A nullable primitive (`Int?`): would need boxing, so it never gets a register.
  bool is_nullable_primitive() const { return nullable_ && is_primitive_kind(); }
  // Types whose values occupy an IR register (Unit and Nothing do not).
  bool has_value() const { return (is_primitive_kind() && !nullable_) || is_ref(); }

  std::string name() const;

 private:
  friend class TypeContext;
  Type(TypeKind k, const Type* elem, const ClassSym* cls, bool nullable)
      : kind_(k), elem_(elem), cls_(cls), nullable_(nullable) {}

  TypeKind kind_;
  const Type* elem_ = nullptr;
  const ClassSym* cls_ = nullptr;
  bool nullable_ = false;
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
  const Type* byte() const { return byte_t_; }
  const Type* char_() const { return char_t_; }
  const Type* string() const { return string_t_; }
  const Type* null() const { return null_t_; }
  const Type* range_of(const Type* elem);
  const Type* class_type(const ClassSym* cls);
  const Type* array_of(const Type* elem);
  // `T?`. Null, Error, Nothing and Unit are returned unchanged.
  const Type* nullable(const Type* t);
  // `T` for `T?`; other types unchanged.
  const Type* non_null(const Type* t);

 private:
  const Type* intern(TypeKind k, const Type* elem = nullptr, const ClassSym* cls = nullptr, bool nullable = false);

  std::deque<Type> types_;
  const Type* error_;
  const Type* nothing_;
  const Type* unit_;
  const Type* int_t_;
  const Type* long_t_;
  const Type* double_t_;
  const Type* bool_t_;
  const Type* byte_t_;
  const Type* char_t_;
  const Type* string_t_;
  const Type* null_t_;
};

}  // namespace kit::front
