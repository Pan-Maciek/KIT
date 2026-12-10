#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kit {

// The primitive "shape" of a value. Every IR register has exactly one Type
// for the whole function.
enum class TypeKind : uint8_t {
  Void,  // only valid as a function return type ("no value")
  I32,
  I64,
  F64,
  Bool,
  U8,    // storage-only: class fields and array elements (loads zero-extend to i32)
  Ref,   // GC reference, untyped (`ref`) or typed (`ref<...>`, see RefType)
};

struct RefType;

// A small value type describing an IR type: `kind`, plus for typed
// references the referenced type (`ref_type`) and for every reference its
// nullability. `ref` with ref_type == nullptr is the untyped reference.
//
// Ref types are *nominal* and globally interned (see RefType), so a Type is
// independent of any Module: two Types are equal iff kind, nullability and
// ref_type are equal, and `ref<Node>` parsed from two different modules
// compares equal. What `Node` means (its fields) is looked up in the Module
// (ClassInfo).
//
// Nullability (docs/ir.md "Nullability"): `ref<Node?>` may be null,
// `ref<Node>` never is. **The C++ constructors default to nullable**
// (`Type::ref_class("Node")` is `ref<Node?>`, `Type::ref()` is `ref?`); use
// non_null() for the non-null type. That default is what keeps IR built in
// C++ without nullability in mind (the frozen C++ front end, tests) valid:
// "every ref may be null" is always sound. Non-ref types are never nullable.
struct Type {
  TypeKind kind = TypeKind::Void;
  bool nullable = false;  // refs only; always false for other kinds
  const RefType* ref_type = nullptr;

  constexpr Type() = default;
  constexpr Type(TypeKind k) : kind(k), nullable(k == TypeKind::Ref) {}  // NOLINT: implicit on purpose
  constexpr explicit Type(const RefType* rt, bool is_nullable = true)
      : kind(TypeKind::Ref), nullable(is_nullable), ref_type(rt) {}

  static constexpr Type void_() { return TypeKind::Void; }
  static constexpr Type i32() { return TypeKind::I32; }
  static constexpr Type i64() { return TypeKind::I64; }
  static constexpr Type f64() { return TypeKind::F64; }
  static constexpr Type bool_() { return TypeKind::Bool; }
  static constexpr Type u8() { return TypeKind::U8; }
  static constexpr Type ref() { return TypeKind::Ref; }  // untyped, nullable (`ref?`)
  static Type ref_class(std::string_view class_name);   // ref<Name?>
  static Type ref_string();                              // ref<String?>
  static Type ref_array(Type elem);                      // ref<elem[]?>

  constexpr bool is_void() const { return kind == TypeKind::Void; }
  constexpr bool is_ref() const { return kind == TypeKind::Ref; }
  constexpr bool is_untyped_ref() const { return kind == TypeKind::Ref && ref_type == nullptr; }
  constexpr bool is_nullable() const { return kind == TypeKind::Ref && nullable; }
  // Types a register / parameter / return value may have (not void, not u8).
  constexpr bool is_register_type() const { return kind != TypeKind::Void && kind != TypeKind::U8; }
  // Types a field or array element may have (not void).
  constexpr bool is_storage_type() const { return kind != TypeKind::Void; }

  // The same type with the given nullability (no-op for non-ref types).
  constexpr Type with_nullable(bool n) const {
    Type t = *this;
    if (t.kind == TypeKind::Ref) t.nullable = n;
    return t;
  }
  constexpr Type non_null() const { return with_nullable(false); }
  constexpr Type or_null() const { return with_nullable(true); }
  // Runtime identity: the type with every nullability (its own and its
  // array elements', recursively) removed. Nullability is static only, so
  // MethodTables, is.type and natives compare erased types.
  Type erased() const;

  bool is_class() const;
  bool is_string() const;
  bool is_array() const;
  // For ref<T[]>: the element type (with its own nullability); otherwise void.
  Type element() const;

  bool operator==(const Type&) const = default;
};

// Interned description of a reference target. One instance per distinct
// spelling, alive for the whole process; compare by pointer. The referenced
// type's own nullability is in Type, not here.
//
//   Class   ref<Node>      name "Node"
//   String  ref<String>    name "String" (built in; "String" is reserved)
//   Array   ref<E[]>       name "<E>[]", e.g. "i32[]", "Node[]", "Node?[]", "ref?[]", "u8[]?[]"
//
// Inside `ref<...>` an element name means: a primitive (i32 i64 f64 bool u8),
// `ref` (untyped reference), `String`, or a class (a reference to it); a
// reference element may be followed by `?` (nullable). Array elements that
// are themselves arrays nest: ref<i32[][]> is an array of ref<i32[]>, and
// ref<i32[]?[]> an array of ref<i32[]?>.
//
// Future (inheritance, methods): the class *metadata* lives in the Module's
// ClassInfo, not here, so adding a parent/vtable does not touch Type.
struct RefType {
  enum class Kind : uint8_t { Class, String, Array };
  Kind kind;
  std::string name;  // spelling inside ref<...>, without the type's own `?`
  Type elem;         // Array: element type (any storage type), else void
  const RefType* erased = nullptr;  // Array: same array with no nullability anywhere; else this

  static const RefType* class_(std::string_view name);
  static const RefType* string();
  static const RefType* array(Type elem);
};

std::string_view type_kind_name(TypeKind k);
std::string to_string(Type t);
// Parses "i32", "i64", "f64", "bool", "u8", "ref", "ref?", "void", "ref<Node>",
// "ref<Node?>", "ref<String>", "ref<i32[]>", "ref<i32[]?>", "ref<Node?[][]>", ...
// (whitespace not allowed). Without `?` a ref type is non-null.
// Class names are not checked against any module.
std::optional<Type> parse_type(std::string_view name);
// True for names that cannot be used as class names (type keywords, String).
bool is_reserved_type_name(std::string_view name);

// The one assignability rule of the IR between *equal* ref types or
// primitives (mov, call arguments, ret, field and array stores): types must
// match exactly, except that a non-null ref may go where the same type made
// nullable is expected (`ref<Node>` -> `ref<Node?>`, never the reverse).
// The verifier extends this with class/interface subtyping. Array element
// types (including their nullability) are invariant.
inline bool is_assignable(Type from, Type to) {
  return from == to || (to.is_nullable() && from.or_null() == to);
}

}  // namespace kit
