#include "ir/type.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace kit {

namespace {

// Process-wide intern table for RefTypes. Entries are never freed, so
// `const RefType*` stays valid forever and can be compared by address.
class RefTypeTable {
 public:
  const RefType* get(RefType::Kind kind, std::string_view name, Type elem) {
    std::lock_guard lock(mu_);
    auto it = map_.find(name);
    if (it != map_.end()) return it->second.get();
    auto rt = std::make_unique<RefType>(RefType{kind, std::string(name), elem});
    const RefType* p = rt.get();
    map_.emplace(p->name, std::move(rt));
    return p;
  }

 private:
  std::mutex mu_;
  std::unordered_map<std::string_view, std::unique_ptr<RefType>> map_;  // key views rt->name
};

RefTypeTable& table() {
  static auto* t = new RefTypeTable;  // intentionally leaked (immortal)
  return *t;
}

// Spelling of `t` as an element name inside ref<...>.
std::string element_spelling(Type t) {
  if (t.kind != TypeKind::Ref) return std::string(type_kind_name(t.kind));
  if (!t.ref_type) return "ref";
  return t.ref_type->name;
}

std::optional<Type> parse_primitive(std::string_view name) {
  if (name == "i32") return Type::i32();
  if (name == "i64") return Type::i64();
  if (name == "f64") return Type::f64();
  if (name == "bool") return Type::bool_();
  if (name == "u8") return Type::u8();
  if (name == "ref") return Type::ref();
  if (name == "void") return Type::void_();
  return std::nullopt;
}

bool is_ident(std::string_view s) {
  if (s.empty()) return false;
  auto start = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
  if (!start(s[0])) return false;
  for (char c : s)
    if (!start(c) && !(c >= '0' && c <= '9') && c != '.') return false;
  return true;
}

}  // namespace

const RefType* RefType::class_(std::string_view name) {
  if (name == "String") return string();
  return table().get(Kind::Class, name, Type::void_());
}
const RefType* RefType::string() {
  static const RefType* s = table().get(Kind::String, "String", Type::void_());
  return s;
}
const RefType* RefType::array(Type elem) {
  return table().get(Kind::Array, element_spelling(elem) + "[]", elem);
}

Type Type::ref_class(std::string_view class_name) { return Type(RefType::class_(class_name)); }
Type Type::ref_string() { return Type(RefType::string()); }
Type Type::ref_array(Type elem) { return Type(RefType::array(elem)); }

bool Type::is_class() const { return ref_type && ref_type->kind == RefType::Kind::Class; }
bool Type::is_string() const { return ref_type && ref_type->kind == RefType::Kind::String; }
bool Type::is_array() const { return ref_type && ref_type->kind == RefType::Kind::Array; }
Type Type::element() const { return is_array() ? ref_type->elem : Type::void_(); }

std::string_view type_kind_name(TypeKind k) {
  switch (k) {
    case TypeKind::Void: return "void";
    case TypeKind::I32: return "i32";
    case TypeKind::I64: return "i64";
    case TypeKind::F64: return "f64";
    case TypeKind::Bool: return "bool";
    case TypeKind::U8: return "u8";
    case TypeKind::Ref: return "ref";
  }
  return "<bad type>";
}

std::string to_string(Type t) {
  if (t.kind == TypeKind::Ref && t.ref_type) return "ref<" + t.ref_type->name + ">";
  return std::string(type_kind_name(t.kind));
}

bool is_reserved_type_name(std::string_view name) {
  return parse_primitive(name).has_value() || name == "String";
}

std::optional<Type> parse_type(std::string_view name) {
  if (!name.starts_with("ref<")) return parse_primitive(name);
  if (!name.ends_with(">")) return std::nullopt;
  std::string_view inner = name.substr(4, name.size() - 5);
  int dims = 0;
  while (inner.ends_with("[]")) {
    inner.remove_suffix(2);
    ++dims;
  }
  if (!is_ident(inner)) return std::nullopt;
  Type t;
  if (auto prim = parse_primitive(inner)) {
    if (prim->is_void() || dims == 0) return std::nullopt;  // ref<i32> / ref<ref> are meaningless
    t = *prim;
  } else {
    t = Type::ref_class(inner);  // also handles String
  }
  for (int i = 0; i < dims; ++i) t = Type::ref_array(t);
  return t;
}

}  // namespace kit
