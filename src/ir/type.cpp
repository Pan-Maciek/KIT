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
  const RefType* get(RefType&& proto) {
    std::lock_guard lock(mu_);
    auto it = map_.find(proto.key);
    if (it != map_.end()) return it->second.get();
    auto rt = std::make_unique<RefType>(std::move(proto));
    RefType* p = rt.get();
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

// The name of a primitive type without its `?`: `i32`, or `u3` for a constrained integer.
std::string primitive_spelling(Type t) {
  if (t.width == 0) return std::string(type_kind_name(t.kind));
  const bool is_signed =
      t.kind == TypeKind::I8 || t.kind == TypeKind::I16 || t.kind == TypeKind::I32 || t.kind == TypeKind::I64;
  return (is_signed ? "i" : "u") + std::to_string(t.width);
}

// Interning key of `t` as an element (with its `?`).
std::string element_key(Type t) {
  std::string s;
  if (t.kind == TypeKind::Ref) s = t.ref_type ? t.ref_type->key : "ref";
  else if (t.kind == TypeKind::Param || t.is_struct() || t.is_byref()) s = t.ref_type->key;
  else s = primitive_spelling(t);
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
  if ((name.size() == 2 || name.size() == 3) && (name[0] == 'i' || name[0] == 'u') && name[1] != '0') {
    uint32_t width = 0;
    for (char c : name.substr(1)) {
      if (c < '0' || c > '9') return std::nullopt;
      width = width * 10 + static_cast<uint32_t>(c - '0');
    }
    if (is_constrained_width(width)) return Type::constrained(width, name[0] == 'i');
  }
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

// Consumes an element from the front of `s`: a primitive, `ref`, a class name
// or an array type, then an optional `?` (parse_type's grammar).
std::optional<Type> parse_element(std::string_view& s) {
  std::size_t len = 0;
  while (len < s.size() && s[len] != '?' && s[len] != '<' && s[len] != '>') ++len;
  std::string_view base = s.substr(0, len);
  s.remove_prefix(len);
  if (!is_ident(base)) return std::nullopt;
  Type t;
  if (base == "struct" || base == "byref") {
    if (!s.starts_with('<')) return std::nullopt;
    s.remove_prefix(1);
    if (base == "struct") {
      std::size_t n = 0;
      while (n < s.size() && s[n] != '>') ++n;
      std::string_view name = s.substr(0, n);
      s.remove_prefix(n);
      if (!is_ident(name) || is_reserved_type_name(name) || !s.starts_with('>')) return std::nullopt;
      t = Type::struct_(name);
    } else {
      auto elem = parse_element(s);
      if (!elem || !s.starts_with('>')) return std::nullopt;
      t = Type::byref(*elem);
    }
    s.remove_prefix(1);
    if (t.is_struct() && s.starts_with('?')) {
      t.nullable = true;
      s.remove_prefix(1);
    }
    return t;
  }
  if (auto kind = array_kind_named(base)) {
    if (!s.starts_with('<')) return std::nullopt;
    s.remove_prefix(1);
    auto elem = parse_element(s);
    if (!elem || !s.starts_with('>')) return std::nullopt;
    s.remove_prefix(1);
    t = Type::ref_array(*elem, *kind);
  } else if (auto prim = parse_primitive(base)) {
    if (prim->is_void()) return std::nullopt;
    t = *prim;  // `ref` is non-null here; `ref?` below
  } else {
    t = Type::ref_class(base);  // also handles String
  }
  if (s.starts_with('?')) {
    if (t.nullable) return std::nullopt;  // Node??
    t.nullable = true;
    s.remove_prefix(1);
  }
  return t;
}

}  // namespace

// A type parameter is written `#Name`; the canonical signature form is already `#N`.
std::string param_spelling(std::string_view name) {
  return name.starts_with('#') ? std::string(name) : "#" + std::string(name);
}

std::string element_spelling(Type t) {
  std::string s;
  if (t.kind == TypeKind::Ref) s = t.ref_type ? t.ref_type->name : "ref";
  else if (t.kind == TypeKind::Param) s = param_spelling(t.ref_type->name);
  else if (t.kind == TypeKind::Struct) s = "struct<" + t.ref_type->name + ">";
  else if (t.kind == TypeKind::Byref) s = t.ref_type->name;
  else s = primitive_spelling(t);
  if (t.nullable) s += '?';
  return s;
}

const RefType* RefType::class_(std::string_view name) { return class_(name, {}); }

const RefType* RefType::class_(std::string_view name, std::span<const Type> args) {
  if (name == "String" && args.empty()) return string();
  RefType p = make(Kind::Class, std::string(name), std::string(name));
  p.cls = std::string(name);
  p.args.assign(args.begin(), args.end());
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
    }
    p.name += '>';
    p.key += '>';
  }
  return table().get(std::move(p));
}

const RefType* RefType::string() {
  static const RefType* s = table().get(make(Kind::String, "String", "String"));
  return s;
}

const RefType* RefType::array(Type elem, ArrayKind kind) {
  auto spell = [kind](const std::string& e) { return std::string(array_type_name(kind)) + "<" + e + ">"; };
  RefType p = make(Kind::Array, spell(element_spelling(elem)), spell(element_key(elem)));
  p.elem = elem;
  p.array_kind = kind;
  p.has_params = elem.has_params();
  return table().get(std::move(p));
}

const RefType* RefType::param(std::string_view name, uint32_t index) {
  RefType p = make(Kind::Param, std::string(name), std::string(name) + "#" + std::to_string(index));
  p.index = index;
  p.has_params = true;
  return table().get(std::move(p));
}

const RefType* RefType::struct_(std::string_view name) { return struct_(name, {}); }

const RefType* RefType::struct_(std::string_view name, std::span<const Type> args) {
  RefType p = make(Kind::Struct, std::string(name), "struct " + std::string(name));
  p.cls = std::string(name);
  p.args.assign(args.begin(), args.end());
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
    }
    p.name += '>';
    p.key += '>';
  }
  return table().get(std::move(p));
}

const RefType* RefType::byref(Type elem) {
  RefType p = make(Kind::Byref, "byref<" + element_spelling(elem) + ">", "byref<" + element_key(elem) + ">");
  p.elem = elem;
  p.has_params = elem.has_params();
  return table().get(std::move(p));
}

const RefType* RefType::func(std::span<const Type> params, Type ret, bool fallible) {
  RefType p = make(Kind::Func, "fn<(", "fn<(");
  p.params.assign(params.begin(), params.end());
  p.ret = ret;
  for (std::size_t i = 0; i < params.size(); ++i) {
    if (i) {
      p.name += ", ";
      p.key += ',';
    }
    p.name += element_spelling(params[i]);
    p.key += element_key(params[i]);
    p.has_params = p.has_params || params[i].has_params();
  }
  p.fallible = fallible;
  p.name += fallible ? ") -> !" : ") -> ";
  p.name += element_spelling(ret);
  p.name += '>';
  p.key += fallible ? ")->!" : ")->";
  p.key += element_key(ret);
  p.key += '>';
  p.has_params = p.has_params || ret.has_params();
  return table().get(std::move(p));
}

Type Type::ref_class(std::string_view class_name) { return Type(RefType::class_(class_name)); }
Type Type::ref_class(std::string_view class_name, std::span<const Type> args) {
  return Type(RefType::class_(class_name, args));
}
Type Type::ref_string() { return Type(RefType::string()); }
Type Type::ref_array(Type elem, ArrayKind kind) { return Type(RefType::array(elem, kind)); }
Type Type::ref_func(std::span<const Type> params, Type ret, bool fallible) {
  return Type(RefType::func(params, ret, fallible));
}
Type Type::param(std::string_view name, uint32_t index) {
  Type t;
  t.kind = TypeKind::Param;
  t.ref_type = RefType::param(name, index);
  return t;
}

Type Type::struct_(std::string_view name) { return struct_(name, {}); }
Type Type::struct_(std::string_view name, std::span<const Type> args) {
  Type t;
  t.kind = TypeKind::Struct;
  t.ref_type = RefType::struct_(name, args);
  return t;
}
Type Type::byref(Type elem) {
  Type t;
  t.kind = TypeKind::Byref;
  t.ref_type = RefType::byref(elem);
  return t;
}
const std::string& Type::struct_name() const {
  static const std::string empty;
  return is_struct() && ref_type ? ref_type->cls : empty;
}
Type Type::byref_elem() const { return is_byref() && ref_type ? ref_type->elem : Type::void_(); }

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
  if (!is_class() && !is_struct()) return {};
  return ref_type->args;
}
std::span<const Type> Type::fn_params() const {
  if (!is_func()) return {};
  return ref_type->params;
}
Type Type::fn_ret() const { return is_func() ? ref_type->ret : Type::void_(); }
bool Type::fn_fallible() const { return is_func() && ref_type->fallible; }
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
    if (!nullable || a.is_nullable()) return a;
    if (a.kind == TypeKind::Byref) return std::nullopt;
    return a.or_null();
  }
  if (is_array()) {
    auto e = element().subst(args);
    if (!e) return std::nullopt;
    return Type(RefType::array(*e, array_kind()), nullable);
  }
  if (is_byref()) {
    auto e = byref_elem().subst(args);
    if (!e) return std::nullopt;
    return Type::byref(*e);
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
    return Type(RefType::func(out_params, *r, fn_fallible()), nullable);
  }
  std::vector<Type> out;
  out.reserve(type_args().size());
  for (Type a : type_args()) {
    auto s = a.subst(args);
    if (!s) return std::nullopt;
    out.push_back(*s);
  }
  if (is_struct()) return Type::struct_(struct_name(), out).with_nullable(nullable);
  return Type(RefType::class_(class_name(), out), nullable);
}

bool mentions_width(Type t) {
  if (t.width != 0) return true;
  if (t.is_array()) return mentions_width(t.element());
  if (t.is_func()) {
    for (Type p : t.fn_params())
      if (mentions_width(p)) return true;
    return mentions_width(t.fn_ret());
  }
  return false;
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
    case TypeKind::Struct: return "struct";
    case TypeKind::Byref: return "byref";
  }
  return "<bad type>";
}

std::string to_string(Type t) {
  if (t.kind == TypeKind::Ref && t.ref_type) return "ref<" + element_spelling(t) + ">";
  return element_spelling(t);
}

Type canonical_params(Type t) {
  if (!t.ref_type) return t;
  switch (t.kind) {
    case TypeKind::Param: {
      uint32_t i = t.param_index();
      if (i == kNamedParam) return t;  // `#Name` in a signature: resolved against its declaration at link time
      return Type::param("#" + std::to_string(i), i).with_nullable(t.nullable);
    }
    case TypeKind::Byref: return Type::byref(canonical_params(t.byref_elem()));
    case TypeKind::Struct: {
      if (!t.ref_type->has_params) return t;
      std::vector<Type> args;
      for (Type a : t.type_args()) args.push_back(canonical_params(a));
      return Type::struct_(t.struct_name(), args).with_nullable(t.nullable);
    }
    case TypeKind::Ref:
      if (!t.ref_type->has_params) return t;
      if (t.is_array()) return Type(RefType::array(canonical_params(t.element()), t.array_kind()), t.nullable);
      if (t.is_func()) {
        std::vector<Type> ps;
        for (Type p : t.fn_params()) ps.push_back(canonical_params(p));
        return Type(RefType::func(ps, canonical_params(t.fn_ret()), t.fn_fallible()), t.nullable);
      }
      if (t.is_class()) {
        std::vector<Type> args;
        for (Type a : t.type_args()) args.push_back(canonical_params(a));
        return Type(RefType::class_(t.class_name(), args), t.nullable);
      }
      return t;
    default: return t;
  }
}

std::string signature_suffix(std::span<const Type> params) {
  std::string s = "[";
  for (std::size_t i = 0; i < params.size(); ++i) {
    if (i) s += ", ";
    s += to_string(canonical_params(params[i]));
  }
  s += ']';
  return s;
}

bool is_reserved_type_name(std::string_view name) {
  return parse_primitive(name).has_value() || name == "fn" || name == "struct" || name == "byref" ||
         array_kind_named(name).has_value();
}

std::optional<Type> parse_type(std::string_view name) {
  if (name == "ref?") return Type::ref();
  if (name.starts_with("struct<") || name.starts_with("byref<")) {
    std::string_view s = name;
    auto t = parse_element(s);
    if (!t || !s.empty()) return std::nullopt;
    return t;
  }
  if (!name.starts_with("ref<")) {
    if (name.ends_with("?")) {  // an optional value
      auto p = parse_primitive(name.substr(0, name.size() - 1));
      if (!p || p->is_void() || p->is_ref()) return std::nullopt;
      return p->or_null();
    }
    return parse_primitive(name);
  }
  if (!name.ends_with(">")) return std::nullopt;
  std::string_view inner = name.substr(4, name.size() - 5);
  auto t = parse_element(inner);
  // ref<i32> and ref<ref> are meaningless: they name no referenced type.
  if (!t || !inner.empty() || !t->ref_type) return std::nullopt;
  return t;
}

}  // namespace kit
