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
  // `erased` is the erased twin for arrays (nullptr: the new entry itself).
  const RefType* get(RefType::Kind kind, std::string_view name, Type elem, const RefType* erased) {
    std::lock_guard lock(mu_);
    auto it = map_.find(name);
    if (it != map_.end()) return it->second.get();
    auto rt = std::make_unique<RefType>(RefType{kind, std::string(name), elem, erased});
    RefType* p = rt.get();
    if (!p->erased) p->erased = p;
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

// Spelling of `t` as an element name inside ref<...> (with its `?`).
std::string element_spelling(Type t) {
  if (t.kind != TypeKind::Ref) return std::string(type_kind_name(t.kind));
  std::string s = t.ref_type ? t.ref_type->name : "ref";
  if (t.nullable) s += '?';
  return s;
}

std::optional<Type> parse_primitive(std::string_view name) {
  if (name == "i32") return Type::i32();
  if (name == "i64") return Type::i64();
  if (name == "f64") return Type::f64();
  if (name == "bool") return Type::bool_();
  if (name == "u8") return Type::u8();
  if (name == "ref") return Type::ref().non_null();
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
  return table().get(Kind::Class, name, Type::void_(), nullptr);
}
const RefType* RefType::string() {
  static const RefType* s = table().get(Kind::String, "String", Type::void_(), nullptr);
  return s;
}
const RefType* RefType::array(Type elem) {
  Type erased_elem = elem.erased();
  const RefType* erased = erased_elem == elem ? nullptr : array(erased_elem);
  return table().get(Kind::Array, element_spelling(elem) + "[]", elem, erased);
}

Type Type::erased() const {
  if (kind != TypeKind::Ref) return *this;
  return Type(ref_type ? ref_type->erased : nullptr, false);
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
  if (t.kind == TypeKind::Ref && t.ref_type) return "ref<" + element_spelling(t) + ">";
  return element_spelling(t);
}

bool is_reserved_type_name(std::string_view name) { return parse_primitive(name).has_value(); }

std::optional<Type> parse_type(std::string_view name) {
  if (name == "ref?") return Type::ref();
  if (!name.starts_with("ref<")) return parse_primitive(name);
  if (!name.ends_with(">")) return std::nullopt;
  std::string_view inner = name.substr(4, name.size() - 5);
  std::size_t base_len = 0;
  while (base_len < inner.size() && inner[base_len] != '?' && inner[base_len] != '[') ++base_len;
  std::string_view base = inner.substr(0, base_len);
  if (!is_ident(base)) return std::nullopt;
  Type t;
  bool has_dims = false;
  if (auto prim = parse_primitive(base)) {
    if (prim->is_void()) return std::nullopt;
    t = *prim;  // `ref` is non-null here; `ref?` below
  } else {
    t = Type::ref_class(base).non_null();  // also handles String
  }
  // Suffixes, innermost first: `?` makes the type so far nullable, `[]` wraps it in an array.
  for (std::size_t i = base_len; i < inner.size();) {
    if (inner[i] == '?') {
      if (!t.is_ref() || t.nullable) return std::nullopt;  // i32? / Node??
      t.nullable = true;
      ++i;
    } else if (inner.substr(i).starts_with("[]")) {
      t = Type::ref_array(t).non_null();
      has_dims = true;
      i += 2;
    } else {
      return std::nullopt;
    }
  }
  // ref<i32> and ref<ref> are meaningless: a primitive or untyped base needs []
  if (!has_dims && (!t.ref_type)) return std::nullopt;
  return t;
}

}  // namespace kit
