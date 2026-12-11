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
  // Returns the entry with proto.key, inserting proto if there is none.
  // A null proto.erased means "the new entry itself".
  const RefType* get(RefType&& proto) {
    std::lock_guard lock(mu_);
    auto it = map_.find(proto.key);
    if (it != map_.end()) return it->second.get();
    auto rt = std::make_unique<RefType>(std::move(proto));
    RefType* p = rt.get();
    if (!p->erased) p->erased = p;
    map_.emplace(p->key, std::move(rt));
    return p;
  }

 private:
  std::mutex mu_;
  std::unordered_map<std::string_view, std::unique_ptr<RefType>> map_;  // key views rt->key
};

RefTypeTable& table() {
  static auto* t = new RefTypeTable;  // intentionally leaked (immortal)
  return *t;
}

// Interning key of `t` as an element (with its `?`).
std::string element_key(Type t) {
  std::string s;
  if (t.kind == TypeKind::Ref) s = t.ref_type ? t.ref_type->key : "ref";
  else if (t.kind == TypeKind::Param) s = t.ref_type->key;
  else s = std::string(type_kind_name(t.kind));
  if (t.nullable) s += '?';
  return s;
}

std::optional<Type> parse_primitive(std::string_view name) {
  if (name == "i32") return Type::i32();
  if (name == "i64") return Type::i64();
  if (name == "f64") return Type::f64();
  if (name == "bool") return Type::bool_();
  if (name == "u8") return Type::u8();
  if (name == "i8") return Type::i8();
  if (name == "i16") return Type::i16();
  if (name == "u16") return Type::u16();
  if (name == "u32") return Type::u32();
  if (name == "u64") return Type::u64();
  if (name == "char") return Type::char_();
  if (name == "ref") return Type::ref().non_null();
  if (name == "void") return Type::void_();
  return std::nullopt;
}

RefType make(RefType::Kind kind, std::string name, std::string key) {
  RefType p;
  p.kind = kind;
  p.name = std::move(name);
  p.key = std::move(key);
  return p;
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

std::string element_spelling(Type t) {
  std::string s;
  if (t.kind == TypeKind::Ref) s = t.ref_type ? t.ref_type->name : "ref";
  else if (t.kind == TypeKind::Param) s = t.ref_type->name;
  else s = std::string(type_kind_name(t.kind));
  if (t.nullable) s += '?';
  return s;
}

const RefType* RefType::class_(std::string_view name) { return class_(name, {}); }

const RefType* RefType::class_(std::string_view name, std::span<const Type> args) {
  if (name == "String" && args.empty()) return string();
  RefType p = make(Kind::Class, std::string(name), std::string(name));
  p.cls = std::string(name);
  p.args.assign(args.begin(), args.end());
  std::vector<Type> erased_args;
  bool differs = false;
  if (!args.empty()) {
    p.name += '<';
    p.key += '<';
    for (std::size_t i = 0; i < args.size(); ++i) {
      if (i) {
        p.name += ", ";
        p.key += ',';
      }
      p.name += element_spelling(args[i]);
      p.key += element_key(args[i]);
      p.has_params = p.has_params || args[i].has_params();
      erased_args.push_back(args[i].erased());
      differs = differs || erased_args.back() != args[i];
    }
    p.name += '>';
    p.key += '>';
  }
  if (differs) p.erased = class_(name, erased_args);
  return table().get(std::move(p));
}

const RefType* RefType::string() {
  static const RefType* s = table().get(make(Kind::String, "String", "String"));
  return s;
}

const RefType* RefType::array(Type elem, ArrayKind kind) {
  Type erased_elem = elem.erased();
  const RefType* erased = erased_elem == elem ? nullptr : array(erased_elem, kind);
  std::string brackets = "[" + std::string(array_kind_tag(kind)) + "]";
  RefType p = make(Kind::Array, element_spelling(elem) + brackets, element_key(elem) + brackets);
  p.elem = elem;
  p.array_kind = kind;
  p.erased = erased;
  p.has_params = elem.has_params();
  return table().get(std::move(p));
}

const RefType* RefType::param(std::string_view name, uint32_t index) {
  RefType p = make(Kind::Param, std::string(name), std::string(name) + "#" + std::to_string(index));
  p.index = index;
  p.has_params = true;
  return table().get(std::move(p));
}

const RefType* RefType::func(std::span<const Type> params, Type ret) {
  RefType p = make(Kind::Func, "fn<(", "fn<(");
  p.params.assign(params.begin(), params.end());
  p.ret = ret;
  std::vector<Type> erased_params;
  erased_params.reserve(params.size());
  bool differs = false;
  for (std::size_t i = 0; i < params.size(); ++i) {
    if (i) {
      p.name += ", ";
      p.key += ',';
    }
    p.name += element_spelling(params[i]);
    p.key += element_key(params[i]);
    p.has_params = p.has_params || params[i].has_params();
    erased_params.push_back(params[i].erased());
    differs = differs || erased_params.back() != params[i];
  }
  p.name += ") -> ";
  p.name += element_spelling(ret);
  p.name += '>';
  p.key += ")->";
  p.key += element_key(ret);
  p.key += '>';
  p.has_params = p.has_params || ret.has_params();
  Type erased_ret = ret.erased();
  differs = differs || erased_ret != ret;
  if (differs) p.erased = func(erased_params, erased_ret);
  return table().get(std::move(p));
}

Type Type::erased() const {
  if (kind == TypeKind::Param) return non_null();
  if (kind != TypeKind::Ref) return *this;
  return Type(ref_type ? ref_type->erased : nullptr, false);
}

Type Type::ref_class(std::string_view class_name) { return Type(RefType::class_(class_name)); }
Type Type::ref_class(std::string_view class_name, std::span<const Type> args) {
  return Type(RefType::class_(class_name, args));
}
Type Type::ref_string() { return Type(RefType::string()); }
Type Type::ref_array(Type elem, ArrayKind kind) { return Type(RefType::array(elem, kind)); }
Type Type::ref_func(std::span<const Type> params, Type ret) { return Type(RefType::func(params, ret)); }
Type Type::param(std::string_view name, uint32_t index) {
  Type t;
  t.kind = TypeKind::Param;
  t.ref_type = RefType::param(name, index);
  return t;
}

bool Type::is_class() const { return kind == TypeKind::Ref && ref_type && ref_type->kind == RefType::Kind::Class; }
bool Type::is_string() const { return kind == TypeKind::Ref && ref_type && ref_type->kind == RefType::Kind::String; }
bool Type::is_array() const { return kind == TypeKind::Ref && ref_type && ref_type->kind == RefType::Kind::Array; }
bool Type::is_func() const { return kind == TypeKind::Ref && ref_type && ref_type->kind == RefType::Kind::Func; }
Type Type::element() const { return is_array() ? ref_type->elem : Type::void_(); }
ArrayKind Type::array_kind() const { return is_array() ? ref_type->array_kind : ArrayKind::Mutable; }

const std::string& Type::class_name() const {
  static const std::string empty;
  if (is_class()) return ref_type->cls;
  return is_string() ? ref_type->name : empty;
}
std::span<const Type> Type::type_args() const {
  if (!is_class()) return {};
  return ref_type->args;
}
std::span<const Type> Type::fn_params() const {
  if (!is_func()) return {};
  return ref_type->params;
}
Type Type::fn_ret() const { return is_func() ? ref_type->ret : Type::void_(); }
uint32_t Type::param_index() const { return is_param() ? ref_type->index : 0; }
const std::string& Type::param_name() const {
  static const std::string empty;
  return is_param() ? ref_type->name : empty;
}
bool Type::has_params() const { return ref_type && ref_type->has_params; }

std::optional<Type> Type::subst(std::span<const Type> args) const {
  if (!has_params()) return *this;
  if (kind == TypeKind::Param) {
    uint32_t i = param_index();
    if (i >= args.size()) return std::nullopt;
    Type a = args[i];
    if (!nullable) return a;
    if (a.kind != TypeKind::Ref && a.kind != TypeKind::Param) return std::nullopt;  // `T?` of a primitive
    return a.or_null();
  }
  if (is_array()) {
    auto e = element().subst(args);
    if (!e) return std::nullopt;
    return Type(RefType::array(*e, array_kind()), nullable);
  }
  if (is_func()) {
    std::vector<Type> out_params;
    out_params.reserve(fn_params().size());
    for (Type a : fn_params()) {
      auto s = a.subst(args);
      if (!s) return std::nullopt;
      out_params.push_back(*s);
    }
    auto r = fn_ret().subst(args);
    if (!r) return std::nullopt;
    return Type(RefType::func(out_params, *r), nullable);
  }
  std::vector<Type> out;
  out.reserve(type_args().size());
  for (Type a : type_args()) {
    auto s = a.subst(args);
    if (!s) return std::nullopt;
    out.push_back(*s);
  }
  return Type(RefType::class_(class_name(), out), nullable);
}

std::string_view type_kind_name(TypeKind k) {
  switch (k) {
    case TypeKind::Void: return "void";
    case TypeKind::I32: return "i32";
    case TypeKind::I64: return "i64";
    case TypeKind::F64: return "f64";
    case TypeKind::Bool: return "bool";
    case TypeKind::U8: return "u8";
    case TypeKind::I8: return "i8";
    case TypeKind::I16: return "i16";
    case TypeKind::U16: return "u16";
    case TypeKind::U32: return "u32";
    case TypeKind::U64: return "u64";
    case TypeKind::Char: return "char";
    case TypeKind::Ref: return "ref";
    case TypeKind::Param: return "type parameter";
  }
  return "<bad type>";
}

std::string to_string(Type t) {
  if (t.kind == TypeKind::Ref && t.ref_type) return "ref<" + element_spelling(t) + ">";
  return element_spelling(t);
}

bool is_reserved_type_name(std::string_view name) { return parse_primitive(name).has_value() || name == "fn"; }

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
    } else if (inner.substr(i).starts_with("[imm]")) {
      t = Type::ref_array(t, ArrayKind::Immutable).non_null();
      has_dims = true;
      i += 5;
    } else if (inner.substr(i).starts_with("[ro]")) {
      t = Type::ref_array(t, ArrayKind::ReadOnly).non_null();
      has_dims = true;
      i += 4;
    } else {
      return std::nullopt;
    }
  }
  // ref<i32> and ref<ref> are meaningless: a primitive or untyped base needs []
  if (!has_dims && (!t.ref_type)) return std::nullopt;
  return t;
}

}  // namespace kit
