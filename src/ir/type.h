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
  Ref,   // GC reference; opaque for now
};

// Future: class/array metadata. Only forward-declared for now so Type can
// already carry a pointer to it without the IR knowing about objects yet.
struct ClassInfo;

// A small value type describing an IR type. Today only `kind` matters;
// `cls` is reserved for `ref` types that point at a known class (e.g.
// `ref<Point>`), which the front end / JIT will use later for devirtualization
// and field layout. Two Types are equal iff kind and cls are equal.
struct Type {
  TypeKind kind = TypeKind::Void;
  const ClassInfo* cls = nullptr;

  constexpr Type() = default;
  constexpr Type(TypeKind k) : kind(k) {}  // NOLINT: implicit on purpose

  static constexpr Type void_() { return TypeKind::Void; }
  static constexpr Type i32() { return TypeKind::I32; }
  static constexpr Type i64() { return TypeKind::I64; }
  static constexpr Type f64() { return TypeKind::F64; }
  static constexpr Type bool_() { return TypeKind::Bool; }
  static constexpr Type ref() { return TypeKind::Ref; }

  constexpr bool is_void() const { return kind == TypeKind::Void; }
  constexpr bool is_ref() const { return kind == TypeKind::Ref; }

  bool operator==(const Type&) const = default;
};

std::string_view type_kind_name(TypeKind k);
std::string to_string(Type t);
// Parses "i32", "i64", "f64", "bool", "ref", "void".
std::optional<Type> parse_type(std::string_view name);

}  // namespace kit
