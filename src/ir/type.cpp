#include "ir/type.h"

namespace kit {

std::string_view type_kind_name(TypeKind k) {
  switch (k) {
    case TypeKind::Void: return "void";
    case TypeKind::I32: return "i32";
    case TypeKind::I64: return "i64";
    case TypeKind::F64: return "f64";
    case TypeKind::Bool: return "bool";
    case TypeKind::Ref: return "ref";
  }
  return "<bad type>";
}

std::string to_string(Type t) { return std::string(type_kind_name(t.kind)); }

std::optional<Type> parse_type(std::string_view name) {
  if (name == "i32") return Type::i32();
  if (name == "i64") return Type::i64();
  if (name == "f64") return Type::f64();
  if (name == "bool") return Type::bool_();
  if (name == "ref") return Type::ref();
  if (name == "void") return Type::void_();
  return std::nullopt;
}

}  // namespace kit
