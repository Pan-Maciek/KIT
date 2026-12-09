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
// references the referenced type (`ref_type`). `ref` with ref_type == nullptr
// is the untyped reference.
//
// Ref types are *nominal* and globally interned (see RefType), so a Type is
// independent of any Module: two Types are equal iff kind and ref_type are
// equal, and `ref<Node>` parsed from two different modules compares equal.
// What `Node` means (its fields) is looked up in the Module (ClassInfo).
struct Type {
  TypeKind kind = TypeKind::Void;
  const RefType* ref_type = nullptr;

  constexpr Type() = default;
  constexpr Type(TypeKind k) : kind(k) {}  // NOLINT: implicit on purpose
  constexpr explicit Type(const RefType* rt) : kind(TypeKind::Ref), ref_type(rt) {}

  static constexpr Type void_() { return TypeKind::Void; }
  static constexpr Type i32() { return TypeKind::I32; }
  static constexpr Type i64() { return TypeKind::I64; }
  static constexpr Type f64() { return TypeKind::F64; }
  static constexpr Type bool_() { return TypeKind::Bool; }
  static constexpr Type u8() { return TypeKind::U8; }
  static constexpr Type ref() { return TypeKind::Ref; }  // untyped
  static Type ref_class(std::string_view class_name);   // ref<Name>
  static Type ref_string();                              // ref<String>
  static Type ref_array(Type elem);                      // ref<elem[]>

  constexpr bool is_void() const { return kind == TypeKind::Void; }
  constexpr bool is_ref() const { return kind == TypeKind::Ref; }
  constexpr bool is_untyped_ref() const { return kind == TypeKind::Ref && ref_type == nullptr; }
  // Types a register / parameter / return value may have (not void, not u8).
  constexpr bool is_register_type() const { return kind != TypeKind::Void && kind != TypeKind::U8; }
  // Types a field or array element may have (not void).
  constexpr bool is_storage_type() const { return kind != TypeKind::Void; }

  bool is_class() const;
  bool is_string() const;
  bool is_array() const;
  // For ref<T[]>: the element type; otherwise void.
  Type element() const;

  bool operator==(const Type&) const = default;
};

// Interned description of a reference target. One instance per distinct
// spelling, alive for the whole process; compare by pointer.
//
//   Class   ref<Node>      name "Node"
//   String  ref<String>    name "String" (built in; "String" is reserved)
//   Array   ref<E[]>       name "<E>[]", e.g. "i32[]", "Node[]", "ref[]", "u8[][]"
//
// Inside `ref<...>` an element name means: a primitive (i32 i64 f64 bool u8),
// `ref` (untyped reference), `String`, or a class (a reference to it). Array
// elements that are themselves arrays nest: ref<i32[][]> is an array of ref<i32[]>.
//
// Future (inheritance, methods): the class *metadata* lives in the Module's
// ClassInfo, not here, so adding a parent/vtable does not touch Type.
struct RefType {
  enum class Kind : uint8_t { Class, String, Array };
  Kind kind;
  std::string name;  // spelling inside ref<...>
  Type elem;         // Array: element type (any storage type), else void

  static const RefType* class_(std::string_view name);
  static const RefType* string();
  static const RefType* array(Type elem);
};

std::string_view type_kind_name(TypeKind k);
std::string to_string(Type t);
// Parses "i32", "i64", "f64", "bool", "u8", "ref", "void", "ref<Node>",
// "ref<String>", "ref<i32[]>", "ref<Node[][]>", ... (whitespace not allowed).
// Class names are not checked against any module.
std::optional<Type> parse_type(std::string_view name);
// True for names that cannot be used as class names (type keywords, String).
bool is_reserved_type_name(std::string_view name);

// The one assignability rule of the IR (mov, call arguments, ret, field and
// array stores): types must match exactly. `const.null` may target any ref
// register, and eq.ref / ne.ref compare any two refs. There are no implicit
// conversions between ref types (not even to the untyped `ref`) until casts
// and subclassing exist; this is the single place to relax that.
inline bool is_assignable(Type from, Type to) { return from == to; }

}  // namespace kit
