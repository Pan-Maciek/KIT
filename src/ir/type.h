#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kit {

// The primitive "shape" of a value. Every IR register has exactly one Type
// for the whole function.
enum class TypeKind : uint8_t {
  Void,  // only valid as a function return type ("no value")
  I32,
  I64,
  F64,
  Bool,
  U8,
  Ref,   // GC reference, untyped (`ref`) or typed (`ref<...>`, see RefType)
  Param, // a type parameter of the enclosing class or function (`T`, `T?`); see RefType
  // Appended: images store these numbers.
  I8,
  I16,
  U16,
  U32,
  U64,
  Char,  // a Unicode scalar value, 32 bits
  Struct,  // a struct value, stored inline (`struct<Point>`); see RefType
  Byref,   // a pointer to storage inside a frame or an object (`byref<i32>`, `byref<struct<Point>>`); see RefType
};

// True if a value of kind `from` may be used where `to` is expected without a
// conversion: every value fits and the register slot holds the same bits
// (docs/internals/ir.md "Integer types").
constexpr bool widens(TypeKind from, TypeKind to) {
  using enum TypeKind;
  if (from == to) return true;
  switch (from) {
    case I8: return to == I16 || to == I32;
    case U8: return to == I16 || to == U16 || to == I32 || to == U32;
    case I16: return to == I32;
    case U16:
    case Char: return to == I32 || to == U32;
    default: return false;
  }
}

// The storage op suffix that accesses a primitive of kind `k`: types of one
// width and the same extension share it.
constexpr TypeKind access_kind(TypeKind k) {
  if (k == TypeKind::U32 || k == TypeKind::Char) return TypeKind::I32;
  if (k == TypeKind::U64) return TypeKind::I64;
  return k;
}

// Storage narrower than 32 bits: stores truncate.
constexpr bool is_narrow(TypeKind k) {
  return k == TypeKind::I8 || k == TypeKind::U8 || k == TypeKind::I16 || k == TypeKind::U16;
}

struct RefType;

// The three array types over one element type (docs/internals/ir.md "Arrays"). They
// share the object layout; ReadOnly is the supertype of the other two and no
// object has it as its own type.
enum class ArrayKind : uint8_t { Mutable, Immutable, ReadOnly };

// The built-in names that spell the three, as in `.kit`: `ref<Array<E>>`,
// `ref<ImmutableArray<E>>`, `ref<ReadOnlyArray<E>>`.
constexpr std::string_view array_type_name(ArrayKind k) {
  switch (k) {
    case ArrayKind::Mutable: return "Array";
    case ArrayKind::Immutable: return "ImmutableArray";
    case ArrayKind::ReadOnly: return "ReadOnlyArray";
  }
  return "";
}

// The kind named `name`, if it is one of those.
constexpr std::optional<ArrayKind> array_kind_named(std::string_view name) {
  for (ArrayKind k : {ArrayKind::Mutable, ArrayKind::Immutable, ArrayKind::ReadOnly})
    if (name == array_type_name(k)) return k;
  return std::nullopt;
}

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
// Generics (docs/internals/ir.md "Generics"): a type parameter is a Type of kind Param
// whose ref_type is an interned RefType of kind Param (name and index into
// the enclosing type-parameter list). `T?` is the nullable twin. Instantiated
// classes (`ref<Box<i32>>`, `ref<Map<String, T>>`) are RefTypes of kind Class
// with type arguments.
//
// Nullability (docs/internals/ir.md "Nullability"): `ref<Node?>` may be null,
// `ref<Node>` never is. The `Type::ref_*()` constructors return the non-null
// type (`Type::ref_class("Node")` is `ref<Node>`); use `with_nullable(true)`
// or `Type::ref()` (untyped `ref?`) for a nullable one.
//
// Optionals (docs/internals/ir.md "Optional values"): a nullable primitive or struct (`i32?`, `struct<P>?`) is a
// value holding a presence flag and the payload, stored inline. Nothing converts to or from it implicitly:
// `opt.lift` and `opt.unwrap` do.
// Constrained integers (`i3`, `u33`): `kind` is the smallest same-signed integer of 8, 16, 32 or 64 bits that
// stores the value, which is all that layout and code generation look at, and `width` the logical width, which is
// part of the type's identity (and of its spelling, so of signatures).
struct Type {
  TypeKind kind = TypeKind::Void;
  bool nullable = false;  // refs, type parameters, primitives and structs
  uint8_t width = 0;      // the logical width of a constrained integer, else 0
  const RefType* ref_type = nullptr;

  constexpr Type() = default;
  constexpr Type(TypeKind k) : kind(k), nullable(k == TypeKind::Ref) {}  // NOLINT: implicit on purpose
  constexpr explicit Type(const RefType* rt, bool is_nullable = false)
      : kind(TypeKind::Ref), nullable(is_nullable), ref_type(rt) {}

  static constexpr Type void_() { return TypeKind::Void; }
  static constexpr Type i32() { return TypeKind::I32; }
  static constexpr Type i64() { return TypeKind::I64; }
  static constexpr Type f64() { return TypeKind::F64; }
  static constexpr Type bool_() { return TypeKind::Bool; }
  static constexpr Type u8() { return TypeKind::U8; }
  static constexpr Type i8() { return TypeKind::I8; }
  static constexpr Type i16() { return TypeKind::I16; }
  static constexpr Type u16() { return TypeKind::U16; }
  static constexpr Type u32() { return TypeKind::U32; }
  static constexpr Type u64() { return TypeKind::U64; }
  static constexpr Type char_() { return TypeKind::Char; }
  static constexpr Type ref() { return TypeKind::Ref; }  // untyped, nullable (`ref?`)
  // `i<width>` or `u<width>`; `width` must be in 1..63 and not 8, 16 or 32 (is_constrained_width).
  static constexpr Type constrained(uint32_t width, bool is_signed) {
    Type t(width < 8 ? (is_signed ? TypeKind::I8 : TypeKind::U8)
           : width < 16 ? (is_signed ? TypeKind::I16 : TypeKind::U16)
           : width < 32 ? (is_signed ? TypeKind::I32 : TypeKind::U32)
                        : (is_signed ? TypeKind::I64 : TypeKind::U64));
    t.width = static_cast<uint8_t>(width);
    return t;
  }
  static Type ref_class(std::string_view class_name);   // ref<Name>
  // ref<Name<args...>>; an empty `args` is the plain class.
  static Type ref_class(std::string_view class_name, std::span<const Type> args);
  static Type ref_string();                              // ref<String>
  static Type ref_array(Type elem, ArrayKind kind = ArrayKind::Mutable);  // ref<Array<elem>>
  // ref<fn<(params...) -> ret>>, or with `fallible` ref<fn<(params...) -> !ret>>.
  static Type ref_func(std::span<const Type> params, Type ret, bool fallible = false);
  // Type parameter number `index` (non-null: `T`).
  static Type param(std::string_view name, uint32_t index);
  static Type struct_(std::string_view name);  // struct<Name>
  static Type struct_(std::string_view name, std::span<const Type> args);  // struct<Name<args...>>
  static Type byref(Type elem);                // byref<elem>

  constexpr bool is_void() const { return kind == TypeKind::Void; }
  constexpr bool is_ref() const { return kind == TypeKind::Ref; }
  constexpr bool is_param() const { return kind == TypeKind::Param; }
  constexpr bool is_struct() const { return kind == TypeKind::Struct; }
  constexpr bool is_byref() const { return kind == TypeKind::Byref; }
  // Values that do not fit one register slot (docs/internals/ir.md "Structs").
  constexpr bool is_wide() const { return is_struct() || is_byref() || is_opt_value(); }
  // A nullable primitive or struct.
  constexpr bool is_opt_value() const { return nullable && kind != TypeKind::Ref && kind != TypeKind::Param; }
  constexpr bool is_untyped_ref() const { return kind == TypeKind::Ref && ref_type == nullptr; }
  constexpr bool is_nullable() const { return nullable; }
  // Types a register / parameter / return value may have.
  constexpr bool is_register_type() const { return kind != TypeKind::Void; }
  // Types a field or array element may have (not void).
  constexpr bool is_storage_type() const { return kind != TypeKind::Void; }

  // The same type with the given nullability (no-op for void and byrefs).
  constexpr Type with_nullable(bool n) const {
    Type t = *this;
    if (t.kind != TypeKind::Void && t.kind != TypeKind::Byref) t.nullable = n;
    return t;
  }
  constexpr Type non_null() const { return with_nullable(false); }
  constexpr Type or_null() const { return with_nullable(true); }

  bool is_class() const;
  bool is_string() const;
  bool is_array() const;
  bool is_func() const;
  // For ref<Array<T>>: the element type (with its own nullability); otherwise void.
  Type element() const;
  // Array types: which of the three (Mutable if not an array).
  ArrayKind array_kind() const;
  // Class and struct types: the class name without type arguments, and the arguments.
  const std::string& class_name() const;
  std::span<const Type> type_args() const;
  // Function types: parameter types and return type (void if not a function type).
  std::span<const Type> fn_params() const;
  Type fn_ret() const;
  // Function types: called with closure.call.try (false if not a function type).
  bool fn_fallible() const;
  // Param types: the index into the enclosing type-parameter list, and the name.
  uint32_t param_index() const;
  const std::string& param_name() const;
  // Struct types: the struct's name without type arguments.
  const std::string& struct_name() const;
  // Byref types: what it points at (void if not a byref).
  Type byref_elem() const;
  // True if the type mentions a type parameter anywhere (open type).
  bool has_params() const;
  // Replaces every type parameter `T` (index i) by args[i] and `T?` by
  // args[i] made nullable (a primitive or struct argument gives an optional value). nullopt if
  // an index is out of range, or if `T?` meets a byref argument.
  std::optional<Type> subst(std::span<const Type> args) const;

  bool operator==(const Type&) const = default;
};

// Interned description of a reference target or a type parameter. One
// instance per distinct type, alive for the whole process; compare by
// pointer. The outermost `?` is on Type, not here. Nullability of type
// arguments, array elements and function parameters and results is part of
// this identity (`List<String?>` is not `List<String>`).
//
//   Class   ref<Node>        name "Node"         cls "Node"  args {}
//           ref<Box<i32>>    name "Box<i32>"     cls "Box"   args {i32}
//   String  ref<String>      name "String" (built in; "String" is reserved)
//   Array   ref<Array<E>>    name "Array<E>", e.g. "Array<i32>", "Array<Node?>", "Array<ref?>", "Array<T>";
//                            or "ImmutableArray<E>" / "ReadOnlyArray<E>" (ArrayKind)
//   Func    ref<fn<(P) -> R>> name "fn<(P) -> R>"; fallible: "fn<(P) -> !R>"
//   Param   T                name "T"            index 0
//   Struct  struct<Point>    name "Point"        cls "Point"
//           struct<Pair<i32, T>> name "Pair<i32, T>" cls "Pair" args {i32, T}
//   Byref   byref<E>         name "byref<E>"     elem E
//
// Inside `ref<...>` an element name means: a primitive (i8 u8 i16 u16 i32 u32 i64 u64 char f64 bool),
// `ref` (untyped reference), `String`, a class (a reference to it, with
// optional type arguments in the same element syntax), a function type
// `fn<(P...) -> R>`, or a type parameter;
// a reference element may be followed by `?` (nullable). Array elements that
// are themselves arrays nest: ref<Array<Array<i32>>> is an array of ref<Array<i32>>, and
// ref<Array<Array<i32>?>> an array of ref<Array<i32>?>.
//
// `key` is the interning key: like `name`, but with every type parameter
// spelled with its index (`T#0`), since `T` alone means different things in
// different type-parameter lists.
struct RefType {
  enum class Kind : uint8_t { Class, String, Array, Param, Func, Struct, Byref };
  Kind kind;
  std::string name;  // display spelling inside ref<...>, without the type's own `?`
  std::string key;   // interning key (unique)
  Type elem;         // Array: element type (any storage type), else void
  ArrayKind array_kind = ArrayKind::Mutable;  // Array only
  std::string cls;                  // Class, Struct: name without arguments
  std::vector<Type> args;           // Class, Struct: type arguments
  std::vector<Type> params;         // Func: parameter types
  Type ret;                         // Func: return type (void for void)
  bool fallible = false;            // Func: may return an error value
  uint32_t index = 0;               // Param: index into the type-parameter list
  bool has_params = false;          // mentions a type parameter

  static const RefType* class_(std::string_view name);
  static const RefType* class_(std::string_view name, std::span<const Type> args);
  static const RefType* string();
  static const RefType* array(Type elem, ArrayKind kind = ArrayKind::Mutable);
  static const RefType* func(std::span<const Type> params, Type ret, bool fallible = false);
  static const RefType* param(std::string_view name, uint32_t index);
  static const RefType* struct_(std::string_view name);
  static const RefType* struct_(std::string_view name, std::span<const Type> args);
  static const RefType* byref(Type elem);
};

// Whether `width` is that of a constrained integer: 1..63 and not a primitive's own.
constexpr bool is_constrained_width(uint32_t width) {
  return width >= 1 && width <= 63 && width != 8 && width != 16 && width != 32;
}

// Whether `t` is a constrained integer, or a function or array type naming one.
bool mentions_width(Type t);

std::string_view type_kind_name(TypeKind k);
std::string to_string(Type t);

// Structured linking (docs/design/modules.md "Structured linking"): an open signature identifies a declaration
// by its parameter types. Type parameters are identified by their ordinal in the declaring scope's list
// (class parameters first), never by spelling, so `canonical_params` renames each `T` of index i to `#i`
// (the spelling used inside signature brackets) and `signature_suffix` prints `[p0, p1]`
// (`[]` for no parameters) from such types, canonicalizing them first.
Type canonical_params(Type t);
// The index of a type parameter written by name inside a signature (`[ref<Box<#T>>, #T]`). It exists only while a
// signature is being parsed: Module::canonicalize_* turn the name into `#i` using the declaration the signature names.
inline constexpr uint32_t kNamedParam = 0xFFFFFFFFu;
std::string signature_suffix(std::span<const Type> params);
// Spelling of `t` as an element / type argument inside ref<...> (with its `?`):
// "i32", "Node?", "Box<T>", "Array<i32>", "T?".
std::string element_spelling(Type t);
// The text of a type parameter: `#T` for the one named T (`#N` names are kept as they are).
std::string param_spelling(std::string_view name);
// Parses "i32" (and the other primitives), "ref", "ref?", "void", "ref<Node>",
// "ref<Node?>", "ref<String>", "ref<Array<i32>>", "ref<Array<i32>?>", "ref<Array<Array<Node?>>>", ...
// (whitespace not allowed; no type arguments or parameters: use the IR parser).
// Without `?` a ref type is non-null. Class names are not checked against any module.
std::optional<Type> parse_type(std::string_view name);
// True for names that cannot be used as class names (type keywords, String).
bool is_reserved_type_name(std::string_view name);

// The one assignability rule of the IR between *equal* ref types or
// primitives (mov, call arguments, ret, field and array stores): types must
// match exactly, except that a narrower integer may go where a wider one is
// expected (`widens`), and a non-null ref may go where the same type made
// nullable is expected (`ref<Node>` -> `ref<Node?>`, never the reverse),
// and `ref<Array<E>>` / `ref<ImmutableArray<E>>` may go where
// `ref<ReadOnlyArray<E>>` is expected.
// The verifier extends this with class/interface subtyping and type-parameter
// bounds. Array element types and type arguments (including their
// nullability) are invariant.
inline bool is_assignable(Type from, Type to) {
  if (from.kind != to.kind) return !from.is_opt_value() && !to.is_opt_value() && widens(from.kind, to.kind);
  if (from == to || (to.is_nullable() && (to.is_ref() || to.is_param()) && from.or_null() == to)) return true;
  return to.is_array() && to.array_kind() == ArrayKind::ReadOnly && from.is_array() &&
         from.element() == to.element() && (to.is_nullable() || !from.is_nullable());
}

}  // namespace kit
