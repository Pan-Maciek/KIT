#include "ir/verifier.h"

#include <algorithm>
#include <format>
#include <optional>
#include <unordered_set>

#include "ir/printer.h"
#include "ir/string_literal.h"

namespace kit {

namespace {

class Verifier {
 public:
  explicit Verifier(const Module& m) : m_(m) {}

  std::vector<std::string> run() {
    if (!m_.entry.empty() && !m_.find(m_.entry)) errors_.push_back(std::format("unknown entry function '{}'", m_.entry));
    std::unordered_set<std::string_view> global_names;
    for (const GlobalInfo& g : m_.globals) {
      if (!global_names.insert(g.name).second) errors_.push_back(std::format("duplicate global '{}'", g.name));
      std::string what = std::format("global '{}'", g.name);
      if (!g.type.is_storage_type() || g.type.is_wide())
        errors_.push_back(std::format("{} has type {}", what, to_string(g.type)));
      if (g.type.has_params()) error(std::format("{} has type {}, which mentions a type parameter", what, to_string(g.type)));
      else check_type_wf(g.type, what);
      if (!g.init.empty()) {
        const Function* f = m_.find(g.init);
        if (!f) errors_.push_back(std::format("{}: unknown initializer function '{}'", what, g.init));
        else if (f->is_extern || f->num_params != 0 || !f->ret.is_void() || f->is_generic() || !f->captures.empty())
          errors_.push_back(std::format("{}: initializer '{}' must be a non-generic function with no parameters and no result",
                                        what, g.init));
      }
    }
    std::unordered_set<std::string_view> struct_names;
    for (const StructInfo& st : m_.structs) {
      if (!struct_names.insert(st.name).second) errors_.push_back(std::format("duplicate struct '{}'", st.name));
      verify_struct(st);
      verify_struct_equality(st);
    }
    std::unordered_set<std::string_view> class_names;
    for (const ClassInfo& c : m_.classes) {
      if (struct_names.contains(c.name)) errors_.push_back(std::format("'{}' names both a class and a struct", c.name));
      if (!class_names.insert(c.name).second) errors_.push_back(std::format("duplicate class '{}'", c.name));
      verify_class(c);
    }
    std::unordered_set<std::string> names;  // functions are identified by (name, open signature)
    for (const Function& fn : m_.functions) {
      if (!names.insert(fn.name + fn.sig()).second)
        errors_.push_back(std::format("duplicate function '{}' with signature {}", fn.name, fn.sig()));
      verify_function(fn);
    }
    return std::move(errors_);
  }

 private:
  const Module& m_;
  std::vector<std::string> errors_;

  // Context for messages.
  const Function* fn_ = nullptr;
  const Block* block_ = nullptr;
  const Instr* instr_ = nullptr;

  void error(std::string msg) {
    if (!fn_) {
      errors_.push_back(std::move(msg));
      return;
    }
    std::string where = std::format("function '{}'", fn_->name);
    if (block_) where += std::format(", block '{}'", block_->label);
    if (instr_) where += std::format(", `{}`", print_instr(*fn_, *instr_));
    errors_.push_back(where + ": " + msg);
  }

  // Type parameters in scope (of the class or function being verified).
  const std::vector<TypeParam>* ctx_ = nullptr;

  // The bound of type parameter `p` in the current context (void: none).
  Type bound_of(Type p) const {
    if (!ctx_ || p.param_index() >= ctx_->size()) return Type::void_();
    return (*ctx_)[p.param_index()].bound;
  }

  // A type parameter whose instantiation is always a ref: `T?` (a primitive
  // argument is rejected for it), or a `T` with a (ref) bound.
  bool known_ref(Type t) const { return t.is_ref() || (t.is_param() && (t.nullable || !bound_of(t).is_void())); }

  // The storage class of a field / element type: its kind, Ref for a type
  // parameter known to be a ref, Param for one of unknown kind (`.t` ops).
  TypeKind storage_class(Type t) const {
    if (t.is_struct()) return TypeKind::Param;  // copied whole by the `.t` ops
    if (t.is_param()) return known_ref(t) ? TypeKind::Ref : TypeKind::Param;
    return access_kind(t.kind);
  }

  // Well-formedness of a type in the current context: classes exist, take
  // the right number of type arguments that satisfy their bounds, and type
  // parameters are in scope. Returns the first problem.
  std::optional<std::string> wf_error(Type t) const {
    if (t.is_param()) {
      if (!ctx_ || t.param_index() >= ctx_->size() || (*ctx_)[t.param_index()].name != t.param_name())
        return std::format("names unknown type parameter '{}'", t.param_name());
      return std::nullopt;
    }
    if (t.is_struct()) {
      if (!m_.find_struct(t.struct_name())) return std::string("names an unknown struct");
      return std::nullopt;
    }
    if (t.is_byref()) {
      const Type e = t.byref_elem();
      if (!e.is_struct() && !is_struct_field_type(e))
        return std::string("points at a type that is neither a primitive nor a struct");
      return wf_error(e);
    }
    if (t.is_array()) {
      if (t.element().is_byref()) return std::string("is an array of byrefs");
      return wf_error(t.element());
    }
    if (t.is_func()) {
      if (t.fn_ret().is_byref()) return std::string("returns a byref");
      for (Type p : t.fn_params()) {
        if (p.is_byref()) return std::string("has a byref parameter");
        if (!p.is_register_type())
          return std::format("has parameter type {}, which is not a register type", to_string(p));
        if (auto e = wf_error(p)) return e;
      }
      Type r = t.fn_ret();
      if (!r.is_void()) {
        if (!r.is_register_type())
          return std::format("has return type {}, which is not a register type", to_string(r));
        if (auto e = wf_error(r)) return e;
      }
      return std::nullopt;
    }
    if (!t.is_class()) return std::nullopt;
    if (t.class_name() == "Any") {  // built in, and may be declared (for its methods)
      if (!t.type_args().empty()) return std::string("gives 'Any' type arguments");
      return std::nullopt;
    }
    const ClassInfo* c = m_.find_class(t.class_name());
    if (!c) return std::string("names an unknown class");
    // In the text format a type parameter shadows a class of the same name,
    // so a generic cannot refer to such a class (elsewhere the name is free:
    // std's `HashMap<K, V>` and a user's `class K` coexist).
    if (ctx_)
      for (const TypeParam& tp : *ctx_)
        if (tp.name == c->name) return std::format("names class '{}', which type parameter '{}' shadows", c->name, tp.name);
    std::span<const Type> args = t.type_args();
    if (args.size() != c->type_params.size())
      return std::format("names class '{}' with {} type argument(s), it takes {}", c->name, args.size(),
                         c->type_params.size());
    for (Type a : args) {
      if (!a.is_register_type() || a.is_byref())
        return std::format("has type argument {}, which is not a register type", to_string(a));
      if (auto e = wf_error(a)) return e;
    }
    for (std::size_t i = 0; i < args.size(); ++i) {
      Type bound = c->type_params[i].bound;
      if (bound.is_void()) continue;
      auto b = bound.subst(args);
      if (!b || !is_subtype(args[i], *b))
        return std::format("has type argument {} for '{}', which is not within its bound {}", element_spelling(args[i]),
                           c->type_params[i].name, b ? to_string(*b) : to_string(bound));
    }
    return std::nullopt;
  }

  // The types a struct's fields may have.
  static bool is_struct_field_type(Type t) {
    switch (t.kind) {
      case TypeKind::I8: case TypeKind::U8: case TypeKind::I16: case TypeKind::U16: case TypeKind::I32:
      case TypeKind::U32: case TypeKind::I64: case TypeKind::U64: case TypeKind::F64: case TypeKind::Bool:
      case TypeKind::Char: return true;
      default: return false;
    }
  }

  // Whether struct `name` holds `outer` by value, directly or not.
  bool struct_contains(std::string_view name, std::string_view outer, std::unordered_set<std::string_view>& seen) {
    if (name == outer) return true;
    const StructInfo* st = m_.find_struct(name);
    if (!st || !seen.insert(st->name).second) return false;
    return std::ranges::any_of(st->fields, [&](const StructField& f) {
      return f.type.is_struct() && struct_contains(f.type.struct_name(), outer, seen);
    });
  }

  // Layout rules (docs/ir.md "Structs"): primitive or struct fields inside the size,
  // an alignment of 1, 2, 4 or 8 that divides the size. Fields may overlap.
  // A struct's `equals` / `hash` function, and that of a struct holding one.
  void verify_struct_equality(const StructInfo& st) {
    const Type self = Type::struct_(st.name);
    auto check = [&](const std::string& name, uint32_t index, std::string_view what, std::size_t params, Type ret) {
      if (name.empty()) return;
      if (index >= m_.functions.size() || !m_.functions[index].matches_ref(name)) {
        error(std::format("struct '{}': unresolved {} function '{}'", st.name, what, name));
        return;
      }
      const Function& f = m_.functions[index];
      bool ok = !f.is_extern && !f.is_generic() && f.captures.empty() && f.num_params == params && f.ret == ret &&
                f.regs.size() >= params;
      for (std::size_t i = 0; ok && i < params; ++i) ok = f.regs[i].type == self;
      if (!ok) error(std::format("struct '{}': '{}' does not have the signature of its {} function", st.name, name, what));
    };
    check(st.equals_fn, st.equals_index, "equals", 2, Type::bool_());
    check(st.hash_fn, st.hash_index, "hash", 1, Type::u64());
    // The runtime compares fields itself, so it cannot call into one.
    for (const StructField& f : st.fields) {
      if (!f.type.is_struct()) continue;
      const StructInfo* inner = m_.find_struct(f.type.struct_name());
      if (!inner) continue;
      if (st.equals_fn.empty() && !inner->equals_fn.empty())
        error(std::format("struct '{}' needs an 'equals' function, as its field {} has one", st.name, f.name));
      if (st.hash_fn.empty() && !inner->hash_fn.empty())
        error(std::format("struct '{}' needs a 'hash' function, as its field {} has one", st.name, f.name));
    }
  }

  void verify_struct(const StructInfo& st) {
    if (is_reserved_type_name(st.name) || st.name == "String" || st.name == "Any")
      error(std::format("struct name '{}' is reserved", st.name));
    if (st.size == 0 || st.size > kMaxStructSize)
      error(std::format("struct '{}' has size {}, it must be 1 to {}", st.name, st.size, kMaxStructSize));
    if (st.align != 1 && st.align != 2 && st.align != 4 && st.align != 8)
      error(std::format("struct '{}' has alignment {}, it must be 1, 2, 4 or 8", st.name, st.align));
    else if (st.size % st.align != 0)
      error(std::format("struct '{}': size {} is not a multiple of alignment {}", st.name, st.size, st.align));
    std::unordered_set<std::string_view> names;
    for (const StructField& f : st.fields) {
      std::string what = std::format("struct field {}.{}", st.name, f.name);
      if (!names.insert(f.name).second) error(std::format("duplicate {}", what));
      uint64_t size = 0;
      if (f.type.is_struct()) {
        const StructInfo* inner = m_.find_struct(f.type.struct_name());
        std::unordered_set<std::string_view> seen;
        if (!inner) {
          error(std::format("{} names unknown struct '{}'", what, f.type.struct_name()));
          continue;
        }
        if (struct_contains(inner->name, st.name, seen)) {
          error(std::format("{}: struct '{}' cannot contain itself", what, st.name));
          continue;
        }
        size = inner->size;
      } else if (is_struct_field_type(f.type)) {
        size = type_size(f.type);
      } else {
        error(std::format("{} has type {}, only primitives and structs are allowed", what, to_string(f.type)));
        continue;
      }
      const uint64_t end = uint64_t{f.offset} + size;
      if (end > st.size) error(std::format("{} ends at byte {}, past the size {}", what, end, st.size));
    }
  }

  static uint32_t type_size(Type t) {
    switch (t.kind) {
      case TypeKind::I64: case TypeKind::U64: case TypeKind::F64: return 8;
      case TypeKind::I32: case TypeKind::U32: case TypeKind::Char: return 4;
      case TypeKind::I16: case TypeKind::U16: return 2;
      default: return 1;
    }
  }

  bool check_type_wf(Type t, std::string_view what) {
    if (auto e = wf_error(t)) {
      error(std::format("{} has type {}, which {}", what, to_string(t), *e));
      return false;
    }
    return true;
  }

  // Checks a list of type parameters (class or function): unique names that
  // are not reserved type names, ref-typed well-formed bounds. (A class of
  // the same name may exist; wf_error() rejects referring to it in scope.)
  void check_type_params(const std::vector<TypeParam>& tps, std::string_view owner) {
    std::unordered_set<std::string_view> names;
    for (const TypeParam& tp : tps) {
      if (!names.insert(tp.name).second) error(std::format("{} has duplicate type parameter '{}'", owner, tp.name));
      if (is_reserved_type_name(tp.name) || tp.name == "String" || tp.name == "Any")
        error(std::format("{}: type parameter '{}' clashes with a type name", owner, tp.name));
      if (!tp.bound.is_void()) {
        if (!tp.bound.is_ref())
          error(std::format("{}: bound of '{}' must be a ref type, got {}", owner, tp.name, to_string(tp.bound)));
        else
          check_type_wf(tp.bound, std::format("{}: bound of '{}'", owner, tp.name));
      }
    }
  }

  bool interface_extends(uint32_t sub_idx, uint32_t target_idx, std::unordered_set<uint32_t>& seen) const {
    if (sub_idx == target_idx) return true;
    if (!seen.insert(sub_idx).second) return false;
    const ClassInfo& c = m_.classes[sub_idx];
    for (uint32_t si : c.super_interface_indices) {
      if (si < m_.classes.size() && interface_extends(si, target_idx, seen)) return true;
    }
    return false;
  }

  // The supertype of class type `t` whose class is `target` (with its type
  // arguments in t's terms), following parents and interfaces.
  std::optional<Type> as_super(Type t, std::string_view target, int depth = 0) const {
    if (depth > 64 || !t.is_class()) return std::nullopt;  // cycles are reported elsewhere
    if (t.class_name() == target) return t.non_null();
    const ClassInfo* c = m_.find_class(t.class_name());
    if (!c) return std::nullopt;
    std::span<const Type> args = t.type_args();
    auto lift = [&](const std::string& name, std::span<const Type> a) {
      return Type::ref_class(name, a).subst(args);
    };
    if (!c->is_interface) {
      for (const IfaceImplInfo& ii : c->iface_impls)
        if (ii.iface == target) return lift(ii.iface, ii.iface_args);
      if (!c->parent.empty())
        if (auto p = lift(c->parent, c->parent_args)) return as_super(*p, target, depth + 1);
      return std::nullopt;
    }
    for (std::size_t i = 0; i < c->super_interfaces.size(); ++i) {
      std::span<const Type> sa;
      if (i < c->super_interface_args.size()) sa = c->super_interface_args[i];
      if (auto p = lift(c->super_interfaces[i], sa))
        if (auto r = as_super(*p, target, depth + 1)) return r;
    }
    return std::nullopt;
  }

  // Assignability (kit::is_assignable) plus class / interface subtyping and
  // type-parameter bounds: a non-null ref goes anywhere its nullable twin or
  // a supertype goes; a nullable ref never goes where a non-null one is
  // expected. Type arguments are invariant. A type parameter is a subtype of
  // itself, of its `?` twin and of its bound.
  bool is_subtype(Type from, Type to) const {
    if (is_assignable(from, to)) return true;
    if (from.is_nullable() && !to.is_nullable()) return false;
    if (from.is_param()) {
      Type b = bound_of(from);
      if (b.is_void()) return false;
      return is_subtype(b.with_nullable(b.nullable || from.nullable), to);
    }
    if (!from.is_ref() || !to.is_ref()) return false;
    from = from.non_null();
    to = to.non_null();
    if (from == to) return true;
    if (to.is_class() && to.class_name() == "Any") return true;  // every ref is an Any
    if (from.is_class() && to.is_class()) {
      auto s = as_super(from, to.class_name());
      return s && *s == to;
    }
    return false;
  }

  // `impl` implements a slot of class `owner` whose signature (in owner's
  // type-parameter context, which is current) is params -> ret. The impl may
  // be inherited (its receiver class is an ancestor of owner) and generic in
  // its receiver's type parameters only (`this T`).
  void verify_vmethod_impl(const ClassInfo& owner, std::string_view label, std::span<const Type> params, Type ret,
                           const std::string& impl_name, uint32_t impl_idx) {
    if (impl_idx >= m_.functions.size() || !m_.functions[impl_idx].matches_ref(impl_name)) {
      error(std::format("{} references unknown function '{}'", label, impl_name));
      return;
    }
    const Function& fn = m_.functions[impl_idx];
    if (restricted_init_body(fn)) {
      error(std::format("{} implementation '{}' initializes readonly fields and cannot be a method", label, fn.name));
      return;
    }
    if (fn.num_params != 1 + params.size()) {
      error(std::format("{} implementation '{}' expects {} parameter(s), slot needs {}", label, fn.name,
                        fn.num_params, 1 + params.size()));
      return;
    }
    if (fn.type_params.size() != fn.num_this_tparams) {
      error(std::format("{} implementation '{}' has its own type parameters (generic virtual methods are not supported)",
                        label, fn.name));
      return;
    }
    // The impl's types, seen from owner: its `this` parameters are its
    // receiver class's, as owner's view of that class instantiates them.
    std::vector<Type> view;
    Type self = owner.self_type();
    if (fn.num_this_tparams > 0) {
      auto v = as_super(self, fn.regs[0].type.class_name());
      if (!v) {
        error(std::format("{} implementation '{}' receiver type {} is not compatible with {}", label, fn.name,
                          to_string(fn.regs[0].type), to_string(self)));
        return;
      }
      view.assign(v->type_args().begin(), v->type_args().end());
    }
    auto seen = [&](Type t) { return t.subst(view).value_or(Type::void_()); };
    // Dispatch never passes null: the receiver parameter may be non-null.
    if (!is_subtype(self, seen(fn.regs[0].type))) {
      error(std::format("{} implementation '{}' receiver type {} is not compatible with {}", label, fn.name,
                        to_string(fn.regs[0].type), to_string(self)));
    }
    for (std::size_t k = 0; k < params.size(); ++k) {
      if (seen(fn.regs[1 + k].type) != params[k]) {
        error(std::format("{} implementation '{}' parameter {} has type {}, expected {}", label, fn.name, k + 2,
                          to_string(fn.regs[1 + k].type), to_string(params[k])));
      }
    }
    if (seen(fn.ret) != ret) {
      error(std::format("{} implementation '{}' returns {}, expected {}", label, fn.name, to_string(fn.ret),
                        to_string(ret)));
    }
  }

  // `equals = F` / `hash = F` (docs/ir.md "Equality and hashing"): F takes
  // an instance of `c` (and for equals a second one) and returns bool / i32.
  // Like a vtable implementation, F may be a method of an ancestor, generic in
  // its receiver's type parameters only.
  void verify_class(const ClassInfo& c) {
    uint32_t c_idx = static_cast<uint32_t>(&c - m_.classes.data());
    ctx_ = &c.type_params;
    if (is_reserved_type_name(c.name)) error(std::format("class name '{}' is reserved", c.name));
    check_type_params(c.type_params, std::format("class '{}'", c.name));
    if (c.super_interface_args.size() > c.super_interfaces.size())
      error(std::format("interface '{}' has more super-interface argument lists than super-interfaces", c.name));
    for (std::size_t i = 0; i < c.super_interfaces.size() && i < c.super_interface_args.size(); ++i)
      check_type_wf(Type::ref_class(c.super_interfaces[i], c.super_interface_args[i]),
                    std::format("interface '{}': super-interface", c.name));
    if (c.is_interface) {
      if (!c.parent.empty()) error(std::format("interface '{}' cannot have a parent class", c.name));
      if (!c.fields.empty()) error(std::format("interface '{}' cannot have fields", c.name));
      if (!c.iface_impls.empty()) error(std::format("interface '{}' cannot have iface impls", c.name));
      std::unordered_set<uint32_t> seen_si;
      for (std::size_t i = 0; i < c.super_interfaces.size(); ++i) {
        uint32_t si = i < c.super_interface_indices.size() ? c.super_interface_indices[i] : kUnresolved;
        if (si >= m_.classes.size() || m_.classes[si].name != c.super_interfaces[i]) {
          error(std::format("interface '{}' has unknown super-interface '{}'", c.name, c.super_interfaces[i]));
        } else if (!m_.classes[si].is_interface) {
          error(std::format("interface '{}' cannot extend class '{}'", c.name, c.super_interfaces[i]));
        } else {
          if (!seen_si.insert(si).second)
            error(std::format("interface '{}' lists super-interface '{}' twice", c.name, c.super_interfaces[i]));
          std::unordered_set<uint32_t> cycle_seen;
          if (interface_extends(si, c_idx, cycle_seen))
            error(std::format("interface '{}' has an inheritance cycle", c.name));
        }
      }
    } else if (!c.super_interfaces.empty()) {
      error(std::format("class '{}' cannot declare super_interfaces (use iface impls)", c.name));
    }

    const ClassInfo* parent = nullptr;
    if (!c.parent.empty() && !c.is_interface) {
      if (c.parent_index >= m_.classes.size() || m_.classes[c.parent_index].name != c.parent) {
        error(std::format("class '{}' has unknown parent '{}'", c.name, c.parent));
      } else if (m_.classes[c.parent_index].is_interface) {
        error(std::format("class '{}' cannot extend interface '{}'", c.name, c.parent));
      } else {
        // Cycle detection.
        std::unordered_set<uint32_t> seen{c_idx};
        uint32_t cur = c.parent_index;
        bool cycle = false;
        while (cur < m_.classes.size()) {
          if (!seen.insert(cur).second) {
            cycle = true;
            break;
          }
          cur = m_.classes[cur].parent_index;
        }
        if (cycle) error(std::format("class '{}' has an inheritance cycle", c.name));
        else if (check_type_wf(Type::ref_class(c.parent, c.parent_args), std::format("class '{}': parent", c.name)))
          parent = &m_.classes[c.parent_index];
      }
    }

    std::unordered_set<std::string_view> fields;
    for (const FieldInfo& f : c.fields) {
      std::string what = std::format("field {}.{}", c.name, f.name);
      if (!fields.insert(f.name).second) error(std::format("duplicate field {}", what));
      if (!f.type.is_storage_type() || f.type.is_byref()) error(std::format("{} has type {}", what, to_string(f.type)));
      check_type_wf(f.type, what);
    }

    // Verify vtable.
    std::unordered_set<std::string> vnames;  // slots are identified by (name, open signature)
    for (std::size_t i = 0; i < c.vtable.size(); ++i) {
      const VMethodInfo& vm = c.vtable[i];
      std::string what = std::format("vmethod {}.{}", c.name, vm.name);
      if (!vnames.insert(vm.name + vm.sig()).second) error(std::format("duplicate {}{}", what, vm.sig()));
      check_type_wf(vm.ret, what);
      if (vm.ret.is_byref()) error(std::format("{} returns a byref", what));
      for (Type pt : vm.params) {
        if (!pt.is_register_type() || pt.is_byref()) error(std::format("{} has invalid parameter type {}", what, to_string(pt)));
        check_type_wf(pt, what);
      }
      if (c.is_interface) {
        if (!vm.impl.empty()) error(std::format("interface {} cannot have an implementation", what));
      } else if (vm.impl.empty()) {
        if (!c.is_abstract) error(std::format("concrete class '{}' has abstract {}", c.name, what));
      } else {
        verify_vmethod_impl(c, what, vm.params, vm.ret, vm.impl, vm.impl_index);
      }
    }
    if (parent) {
      if (c.vtable.size() < parent->vtable.size()) {
        error(std::format("class '{}' vtable is shorter than parent '{}' vtable", c.name, parent->name));
      } else {
        // The parent's slot signatures, with the parent's type arguments.
        auto inherited = [&](Type t) { return t.subst(c.parent_args).value_or(Type::void_()); };
        for (std::size_t i = 0; i < parent->vtable.size(); ++i) {
          const VMethodInfo& pvm = parent->vtable[i];
          const VMethodInfo& cvm = c.vtable[i];
          bool same = cvm.name == pvm.name && cvm.params.size() == pvm.params.size() && cvm.ret == inherited(pvm.ret);
          for (std::size_t k = 0; same && k < pvm.params.size(); ++k) same = cvm.params[k] == inherited(pvm.params[k]);
          if (!same) {
            error(std::format("class '{}' vtable slot {} ('{}') does not match parent '{}' slot ('{}')", c.name, i,
                              cvm.name, parent->name, pvm.name));
          }
        }
      }
    }

    // Verify interface implementations.
    std::unordered_set<uint32_t> implemented_ifaces;
    for (const IfaceImplInfo& ii : c.iface_impls) {
      if (ii.iface_index >= m_.classes.size() || m_.classes[ii.iface_index].name != ii.iface) {
        error(std::format("class '{}' implements unknown interface '{}'", c.name, ii.iface));
        continue;
      }
      const ClassInfo& iface = m_.classes[ii.iface_index];
      if (!iface.is_interface) {
        error(std::format("class '{}' iface entry '{}' is not an interface", c.name, ii.iface));
        continue;
      }
      if (!implemented_ifaces.insert(ii.iface_index).second)
        error(std::format("class '{}' lists interface '{}' twice", c.name, ii.iface));
      if (!check_type_wf(Type::ref_class(ii.iface, ii.iface_args), std::format("class '{}': interface", c.name)))
        continue;
      if (ii.impls.size() != iface.vtable.size()) {
        error(std::format("class '{}' impl for interface '{}' has {} slot(s), expected {}", c.name, ii.iface,
                          ii.impls.size(), iface.vtable.size()));
        continue;
      }
      for (std::size_t j = 0; j < ii.impls.size(); ++j) {
        std::string label = std::format("class '{}' iface '{}.{}'", c.name, ii.iface, iface.vtable[j].name);
        if (ii.impls[j].empty()) {
          if (!c.is_abstract) error(std::format("{} is unimplemented on concrete class", label));
        } else {
          uint32_t fn_idx = j < ii.impl_indices.size() ? ii.impl_indices[j] : kUnresolved;
          // The interface's slot signature with the interface's type arguments.
          const VMethodInfo& slot = iface.vtable[j];
          std::vector<Type> params;
          for (Type t : slot.params) params.push_back(t.subst(ii.iface_args).value_or(Type::void_()));
          verify_vmethod_impl(c, label, params, slot.ret.subst(ii.iface_args).value_or(Type::void_()), ii.impls[j],
                              fn_idx);
        }
      }
    }
    // Every super-interface of an implemented interface must also be listed.
    for (uint32_t iface_idx : implemented_ifaces) {
      for (uint32_t si : m_.classes[iface_idx].super_interface_indices) {
        if (si < m_.classes.size() && !implemented_ifaces.contains(si)) {
          error(std::format("class '{}' implements '{}' but is missing its super-interface '{}'", c.name,
                            m_.classes[iface_idx].name, m_.classes[si].name));
        }
      }
    }

    if (c.name == "Any" && (c.is_interface || !c.parent.empty() || c.is_generic() || !c.fields.empty()))
      error("class 'Any' cannot be an interface, generic, or have a parent or fields");
    if (c.name == "String") {
      if (c.is_interface || c.is_abstract || (!c.parent.empty() && c.parent != "Any") || c.is_generic())
        error("class 'String' cannot be an interface, abstract, generic, or have a parent other than 'Any'");
      if (c.fields.size() != 2 ||
          c.fields[0].type != Type::ref_array(Type::u8(), ArrayKind::Immutable) ||
          c.fields[1].type != Type::i32()) {
        error("class 'String' must have fields (ref<ImmutableArray<u8>>, i32)");
      }
    }
    ctx_ = nullptr;
  }

  // Returns false (after reporting) if `r` is not a valid register.
  bool check_reg(uint16_t r, std::string_view role) {
    if (r == kNoReg) {
      error(std::format("missing {} register", role));
      return false;
    }
    if (r >= fn_->regs.size()) {
      error(std::format("{} register index {} out of range", role, r));
      return false;
    }
    return true;
  }

  Type reg_type(uint16_t r) const { return fn_->regs[r].type; }

  // Exact or subtype-compatible type (from the register to `want`).
  bool check_typed(uint16_t r, Type want, std::string_view role) {
    if (!check_reg(r, role)) return false;
    Type got = reg_type(r);
    if (!is_subtype(got, want)) {
      error(std::format("{} %{} has type {}, expected {}", role, fn_->regs[r].name, to_string(got),
                        to_string(want)));
      return false;
    }
    return true;
  }

  // Kind only: any ref type satisfies TypeKind::Ref. Used for the generic
  // columns of ops.def; heap ops then check the exact ref types. An operand
  // may be narrower than the op wants, a destination wider than its result.
  bool check_kind(uint16_t r, TypeKind want, std::string_view role, bool is_dst = false) {
    if (!check_reg(r, role)) return false;
    if (want == TypeKind::Void) return true;  // context-dependent (`.t` ops): checked by the op
    Type got = reg_type(r);
    bool fits = is_dst ? widens(want, got.kind) : widens(got.kind, want);
    if (!fits && !(want == TypeKind::Ref && known_ref(got))) {
      error(std::format("{} %{} has type {}, expected {}", role, fn_->regs[r].name, to_string(got),
                        want == TypeKind::Ref ? "a ref type" : type_kind_name(want)));
      return false;
    }
    return true;
  }

  void check_block(uint16_t b, std::string_view role) {
    if (b >= fn_->blocks.size()) error(std::format("{} block index {} out of range", role, b));
  }

  void check_no_imm() {
    if (instr_->imm_b()) error("immediate operand not allowed here");
  }

  void verify_function(const Function& fn) {
    const std::size_t errors_before = errors_.size();
    fn_ = &fn;
    block_ = nullptr;
    instr_ = nullptr;
    ctx_ = &fn.type_params;

    if (fn.num_params > fn.regs.size()) error("num_params exceeds number of registers");
    if (fn.regs.size() > kMaxRegs) error("too many registers");
    check_type_params(fn.type_params, "function");
    check_receiver_params(fn);
    check_type_wf(fn.ret, "return value");
    if (fn.ret.is_byref()) error("a function cannot return a byref");
    for (std::size_t i = 0; i < fn.captures.size(); ++i) {
      if (!fn.captures[i].is_register_type() || fn.captures[i].is_byref())
        error(std::format("capture {} has type {}", i, to_string(fn.captures[i])));
      check_type_wf(fn.captures[i], std::format("capture {}", i));
    }
    if (!fn.captures.empty() && (fn.num_params == 0 || fn.regs.empty() || !fn.regs[0].type.is_untyped_ref()))
      error("capturing function must take '%env: ref' as its first parameter");
    std::unordered_set<std::string_view> reg_names;
    for (const RegInfo& r : fn.regs) {
      if (!r.type.is_register_type()) error(std::format("register %{} has type {}", r.name, to_string(r.type)));
      check_type_wf(r.type, std::format("register %{}", r.name));
      if (!reg_names.insert(r.name).second) error(std::format("duplicate register %{}", r.name));
    }
    if (fn.is_extern) {
      if (fn.ret.is_wide() || std::ranges::any_of(fn.regs, [](const RegInfo& r) { return r.type.is_wide(); }))
        error("extern function cannot take or return structs or byrefs");
      if (fn.is_generic()) error("extern function cannot be generic");
      if (!fn.captures.empty()) error("extern function cannot have captures");
      if (fn.regs.size() != fn.num_params) error("extern function cannot declare local registers");
      if (!fn.blocks.empty() || !fn.calls.empty() || !fn.members.empty() || !fn.globals.empty() ||
          !fn.type_ops.empty() || !fn.strings.empty() || !fn.switches.empty())
        error("extern function cannot have a body");
      fn_ = nullptr;
      ctx_ = nullptr;
      return;
    }
    for (const std::string& s : fn.strings)
      if (!is_valid_utf8(s)) error("string literal is not valid UTF-8");
    if (fn.blocks.empty()) error("function has no blocks");
    std::unordered_set<std::string_view> labels;
    for (const Block& b : fn.blocks)
      if (!labels.insert(b.label).second) error(std::format("duplicate block label '{}'", b.label));

    for (const Block& b : fn.blocks) {
      block_ = &b;
      instr_ = nullptr;
      if (b.instrs.empty()) {
        error("empty block (must end in a terminator)");
        continue;
      }
      for (std::size_t i = 0; i < b.instrs.size(); ++i) {
        instr_ = &b.instrs[i];
        bool last = i + 1 == b.instrs.size();
        if (is_terminator(instr_->op) && !last) error("terminator in the middle of a block");
        if (!is_terminator(instr_->op) && last) {
          error("block does not end in a terminator (jmp/br/switch/ret/trap)");
        }
        verify_instr(*instr_);
      }
    }
    if (errors_.size() == errors_before) check_definite_assignment(fn);
    fn_ = nullptr;
    ctx_ = nullptr;
  }

  // `fun C.m<this T, this U, ...>(%this: ref<C<T, U>>, ...)`: the first
  // num_this_tparams type parameters are exactly C's (names and bounds), in
  // order, and parameter 0 is the receiver ref<C<T, U>> (or its `?` twin).
  void check_receiver_params(const Function& fn) {
    if (fn.num_this_tparams == 0) return;
    if (fn.num_this_tparams > fn.type_params.size()) {
      error("more 'this' type parameters than type parameters");
      return;
    }
    const ClassInfo* c = fn.num_params > 0 && fn.regs[0].type.is_class() ? m_.find_class(fn.regs[0].type.class_name())
                                                                        : nullptr;
    bool ok = c && c->type_params.size() == fn.num_this_tparams;
    for (std::size_t i = 0; ok && i < fn.num_this_tparams; ++i)
      ok = c->type_params[i] == fn.type_params[i];
    if (ok) ok = fn.regs[0].type.non_null() == c->self_type();
    if (!ok)
      error(std::format("'this' type parameters need a first parameter of type ref<C<...>> whose class C declares "
                        "exactly these type parameters (got {})",
                        fn.num_params > 0 ? to_string(fn.regs[0].type) : "no parameters"));
  }

  // Calls f(reg) for every register `in` reads. Assumes the instruction
  // passed verify_instr (side-table indices in range).
  template <typename F>
  void for_each_read(const Instr& in, F&& f) const {
    const OpInfo& info = op_info(in);
    switch (info.shape) {
      case Shape::Const:
      case Shape::ConstStr:
      case Shape::New:
      case Shape::GlobalLoad:
      case Shape::Jmp:
      case Shape::Trap:
        break;
      case Shape::Mov:
      case Shape::Unary:
      case Shape::Br:
      case Shape::Switch:
      case Shape::FieldLoad:
      case Shape::GlobalStore:
      case Shape::TypeOp:
      case Shape::Effect:
        f(in.a);
        break;
      case Shape::Ret:
        if (in.a != kNoReg) f(in.a);
        break;
      case Shape::Binary:
        f(in.a);
        if (!in.imm_b()) f(in.b);
        break;
      case Shape::Store:
        f(in.a);
        if (!in.imm_b()) f(in.b);
        f(in.c);
        break;
      case Shape::FieldStore:
      case Shape::RefStore:
        f(in.a);
        f(in.c);
        break;
      case Shape::Call:
      case Shape::ClosureNew:
        for (Reg r : fn_->calls[static_cast<std::size_t>(in.imm)].args) f(r);
        break;
      case Shape::ClosureCap:
        f(in.a);
        break;
      case Shape::ClosureCall:
        f(in.a);
        for (Reg r : fn_->calls[static_cast<std::size_t>(in.imm)].args) f(r);
        break;
    }
  }

  // Definite assignment (docs/ir.md "Definite assignment"): no register is
  // read on any path from the entry before it is written. Parameters are
  // written on entry. A forward "must" dataflow over the CFG: a register is
  // assigned at a block's start iff it is assigned at the end of every
  // predecessor. Unreachable blocks are not checked (their state stays "all
  // assigned"). Edges come from successors(); exceptional edges into handler
  // blocks, when the IR gets them, are added there.
  void successors(const Block& b, std::vector<BlockId>& out) const {
    out.clear();
    const Instr& t = b.instrs.back();
    switch (op_info(t).shape) {
      case Shape::Jmp: out.push_back(t.b); break;
      case Shape::Br: out.push_back(t.b); out.push_back(t.c); break;
      case Shape::Switch:
        if (t.imm >= 0 && static_cast<std::size_t>(t.imm) < fn_->switches.size()) {
          const SwitchInfo& sw = fn_->switches[static_cast<std::size_t>(t.imm)];
          out.push_back(sw.default_block);
          for (const SwitchCase& c : sw.cases) out.push_back(c.target);
        }
        break;
      default: break;
    }
  }

  // Registers start zeroed, and the zero is a valid value of every primitive
  // and nullable ref type, so reading one of those before its first write is
  // well-defined. Only for non-null refs is the zero (null) not a value of
  // the type; definite assignment is what makes non-null register types a
  // guarantee.
  // A type parameter `T` counts as non-null: its argument may be a non-null ref.
  static bool needs_definite_assignment(Type t) {
    return ((t.is_ref() || t.is_param()) && !t.nullable) || t.is_byref();
  }

  void check_definite_assignment(const Function& fn) {
    const std::size_t nregs = fn.regs.size(), nwords = (nregs + 63) / 64, nblocks = fn.blocks.size();
    if (nblocks == 0) return;
    using Bits = std::vector<uint64_t>;
    auto set = [](Bits& b, std::size_t r) { b[r / 64] |= uint64_t{1} << (r % 64); };
    auto test = [](const Bits& b, std::size_t r) { return (b[r / 64] >> (r % 64)) & 1; };
    // in[b]: registers assigned on every path to b's start. Start at "all"
    // (top) and shrink; reached[b] marks blocks reached from the entry.
    std::vector<Bits> in(nblocks, Bits(nwords, ~uint64_t{0}));
    std::vector<char> reached(nblocks, 0);
    Bits entry(nwords, 0);
    for (std::size_t r = 0; r < fn.num_params; ++r) set(entry, r);
    in[0] = entry;
    reached[0] = 1;
    std::vector<BlockId> work{0}, succ;
    std::vector<char> queued(nblocks, 0);
    queued[0] = 1;
    while (!work.empty()) {
      BlockId b = work.back();
      work.pop_back();
      queued[b] = 0;
      Bits cur = in[b];
      for (const Instr& in_ : fn.blocks[b].instrs)
        if (in_.dst != kNoReg && in_.dst < nregs) set(cur, in_.dst);
      successors(fn.blocks[b], succ);
      for (BlockId s : succ) {
        bool changed = !reached[s];
        reached[s] = 1;
        for (std::size_t w = 0; w < nwords; ++w) {
          uint64_t v = in[s][w] & cur[w];
          if (v != in[s][w]) changed = true;
          in[s][w] = v;
        }
        if (changed && !queued[s]) {
          queued[s] = 1;
          work.push_back(s);
        }
      }
    }
    for (std::size_t bi = 0; bi < nblocks; ++bi) {
      if (!reached[bi]) continue;
      block_ = &fn.blocks[bi];
      Bits cur = in[bi];
      for (const Instr& i : fn.blocks[bi].instrs) {
        instr_ = &i;
        for_each_read(i, [&](Reg r) {
          if (r < nregs && !test(cur, r) && needs_definite_assignment(fn.regs[r].type)) {
            error(std::format("register %{} may be read before it is written", fn.regs[r].name));
            set(cur, r);  // report once per path segment
          }
        });
        if (i.dst != kNoReg && i.dst < nregs) set(cur, i.dst);
      }
    }
    block_ = nullptr;
    instr_ = nullptr;
  }

  void verify_instr(const Instr& in) {
    if (static_cast<std::size_t>(in.op) >= kNumOps) {
      error("invalid opcode");
      return;
    }
    if (!op_mod_valid(in.op, static_cast<TypeKind>(in.mod))) {
      error("invalid opcode modifier");
      return;
    }
    const OpInfo& info = op_info(in);
    if (is_internal_op(in.op)) {
      error(std::format("'{}' is a runtime-internal opcode", info.name));
      return;
    }
    if (uses_const_pool(in) && (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->consts.size()))
      error("constant pool index out of range");
    switch (info.shape) {
      case Shape::Const:
        if (in.op == Op::Default) {  // any register type: its zero value
          if (check_reg(in.dst, "destination") && reg_type(in.dst).is_byref()) error("a byref has no default value");
          check_no_imm();
          if (in.imm != 0) error("'default' takes no operand");
          break;
        }
        check_kind(in.dst, info.result, "destination", true);  // const.null: any nullable ref type
        if (in.op == Op::ConstNull && in.dst < fn_->regs.size() && known_ref(reg_type(in.dst)) &&
            !reg_type(in.dst).is_nullable())
          error(std::format("const.null into non-null register %{} of type {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst))));
        if (in.op == Op::ConstBool && in.imm != 0 && in.imm != 1) error("bool constant must be 0 or 1");
        check_no_imm();
        break;
      case Shape::Mov:
        check_no_imm();
        if (check_reg(in.dst, "destination") && check_reg(in.a, "source") &&
            !is_subtype(reg_type(in.a), reg_type(in.dst)))
          error(std::format("mov between different types ({} <- {})", to_string(reg_type(in.dst)),
                            to_string(reg_type(in.a))));
        break;
      case Shape::Unary:
        check_no_imm();
        // nonnull from `T?` into an unbounded `T`: T? is a reference, so the
        // instantiation's T is one too.
        if (!(in.op == Op::NonNull && in.dst < fn_->regs.size() && in.a < fn_->regs.size() &&
              reg_type(in.dst).is_param() && !reg_type(in.dst).is_nullable() &&
              reg_type(in.a) == reg_type(in.dst).or_null()))
          check_kind(in.dst, info.result, "destination", true);
        if (check_kind(in.a, info.a, "operand") && in.op == Op::NonNull && check_reg(in.dst, "destination") &&
            !is_subtype(reg_type(in.a).non_null(), reg_type(in.dst)))
          error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(reg_type(in.a).non_null())));
        break;
      case Shape::Binary:
      case Shape::Store:
        // Array elements have their exact types checked by verify_heap_types.
        if (info.shape == Shape::Binary) {
          if (!is_array_load(in.op)) check_kind(in.dst, info.result, "destination", true);
        } else if (in.dst != kNoReg) error("store has no destination");
        check_kind(in.a, info.a, "first operand");
        if (in.imm_b()) {
          if (info.b == TypeKind::Ref) error("ref operands cannot be immediates");
          if (info.b == TypeKind::Bool && in.imm != 0 && in.imm != 1) error("bool immediate must be 0 or 1");
        } else {
          check_kind(in.b, info.b, "second operand");
        }
        if (info.shape == Shape::Store && !is_array_store(in.op)) check_kind(in.c, info.c, "value operand");
        break;
      case Shape::Call:
        check_no_imm();
        verify_call(in);
        break;
      case Shape::Jmp:
        check_no_imm();
        if (in.dst != kNoReg) error("jmp has no destination");
        check_block(in.b, "target");
        break;
      case Shape::Br:
        check_no_imm();
        if (in.dst != kNoReg) error("br has no destination");
        check_typed(in.a, Type::bool_(), "branch condition");
        check_block(in.b, "then");
        check_block(in.c, "else");
        break;
      case Shape::Switch: {
        check_no_imm();
        if (in.dst != kNoReg) error("switch has no destination");
        if (check_reg(in.a, "switch scrutinee")) {
          Type got = reg_type(in.a);
          if (got.kind != TypeKind::U32 && !widens(got.kind, TypeKind::I32)) {
            error(std::format("switch scrutinee %{} has type {}, expected i32/u32/char", fn_->regs[in.a].name,
                              to_string(got)));
          }
        }
        if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->switches.size()) {
          error("switch side-table index out of range");
          break;
        }
        const SwitchInfo& sw = fn_->switches[static_cast<std::size_t>(in.imm)];
        check_block(sw.default_block, "default");
        std::unordered_set<int32_t> seen;
        for (const SwitchCase& c : sw.cases) {
          check_block(c.target, "case");
          if (!seen.insert(c.value).second)
            error(std::format("duplicate switch case key {}", c.value));
        }
        break;
      }
      case Shape::Ret:
        check_no_imm();
        if (in.dst != kNoReg) error("ret has no destination");
        if (fn_->ret.is_void()) {
          if (in.a != kNoReg) error("void function cannot return a value");
        } else if (in.a == kNoReg) {
          error(std::format("missing return value of type {}", to_string(fn_->ret)));
        } else {
          check_typed(in.a, fn_->ret, "return value");
        }
        break;
      case Shape::ConstStr:
        check_no_imm();
        if (check_reg(in.dst, "destination") && !is_subtype(Type::ref_string(), reg_type(in.dst)))
          error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(Type::ref_string())));
        if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->strings.size())
          error("string literal index out of range");
        break;
      case Shape::Trap:
        check_no_imm();
        if (in.dst != kNoReg) error("trap has no destination");
        if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->strings.size())
          error("string literal index out of range");
        break;
      case Shape::New:
      case Shape::FieldLoad:
      case Shape::FieldStore:
        check_no_imm();
        verify_member_op(in, info);
        break;
      case Shape::GlobalLoad:
      case Shape::GlobalStore:
        check_no_imm();
        verify_global_op(in, info);
        break;
      case Shape::TypeOp:
        check_no_imm();
        verify_type_op(in);
        break;
      case Shape::Effect:
        check_no_imm();
        if (in.dst != kNoReg) error(std::format("'{}' has no destination", info.name));
        check_kind(in.a, info.a, "operand");
        break;
      case Shape::ClosureNew:
        check_no_imm();
        verify_closure_new(in);
        break;
      case Shape::ClosureCap:
        check_no_imm();
        verify_closure_cap(in);
        break;
      case Shape::ClosureCall:
        check_no_imm();
        verify_closure_call(in);
        break;
      case Shape::RefStore:
        check_no_imm();
        if (in.dst != kNoReg) error("ref.store has no destination");
        check_reg(in.a, "byref operand");
        check_reg(in.c, "value operand");
        break;
    }
    verify_heap_types(in);
    verify_ref_op(in);
  }

  // The byref in register `r`, else null (after reporting).
  std::optional<Type> byref_operand(uint16_t r, std::string_view role) {
    if (r >= fn_->regs.size()) return std::nullopt;  // already reported
    if (!reg_type(r).is_byref()) {
      error(std::format("{} %{} has type {}, expected a byref", role, fn_->regs[r].name, to_string(reg_type(r))));
      return std::nullopt;
    }
    return reg_type(r);
  }

  void check_byref_dst(uint16_t r, Type want_elem) {
    if (!check_reg(r, "destination")) return;
    const Type want = Type::byref(want_elem);
    if (reg_type(r) != want)
      error(std::format("destination %{} has type {}, expected {}", fn_->regs[r].name, to_string(reg_type(r)),
                        to_string(want)));
  }

  // ref.local / ref.elem / ref.view / ref.load.* / ref.store.* (ref.field is checked with the members).
  void verify_ref_op(const Instr& in) {
    const Family fam = op_family(in.op);
    if (in.op == Op::RefLocal) {
      if (!check_reg(in.a, "operand")) return;
      if (!reg_type(in.a).is_struct()) {
        error(std::format("'ref.local' needs a struct register, got {}", to_string(reg_type(in.a))));
        return;
      }
      check_byref_dst(in.dst, reg_type(in.a));
    } else if (in.op == Op::RefElem || in.op == Op::RefView) {
      if (in.a >= fn_->regs.size() || !reg_type(in.a).is_ref()) return;  // already reported
      const Type arr = reg_type(in.a);
      if (!arr.is_array() || arr.array_kind() != ArrayKind::Mutable) {
        error(std::format("'{}' needs a mutable array, got {}", op_name(in), to_string(arr)));
        return;
      }
      if (in.op == Op::RefElem) {
        const Type e = arr.element();
        if (!e.is_struct() && !is_struct_field_type(e)) {
          error(std::format("'ref.elem' cannot point at an element of type {}", to_string(e)));
          return;
        }
        check_byref_dst(in.dst, e);
      } else {
        if (arr.element() != Type::u8()) {
          error(std::format("'ref.view' needs ref<Array<u8>>, got {}", to_string(arr)));
          return;
        }
        if (!check_reg(in.dst, "destination")) return;
        if (!reg_type(in.dst).is_byref() || !reg_type(in.dst).byref_elem().is_struct())
          error(std::format("'ref.view' destination must be a byref to a struct, got {}", to_string(reg_type(in.dst))));
      }
    } else if (fam == Family::RefLoad || fam == Family::RefStore) {
      const bool load = fam == Family::RefLoad;
      auto br = byref_operand(in.a, "byref operand");
      if (!br) return;
      const Type e = br->byref_elem();
      if (!check_storage(e, "byref target")) return;
      if (load) {
        if (check_reg(in.dst, "destination") && !is_subtype(e, reg_type(in.dst)))
          error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(e)));
      } else {
        check_typed(in.c, stored_type(e), "value operand");
      }
    }
  }

  // --- Readonly fields (docs/ir.md "Readonly fields") ---

  // The class C if `fn` is named `C<suffix>`, else null.
  const ClassInfo* class_of_member(const Function& fn, std::string_view suffix) const {
    std::string_view name = fn.name;
    if (!name.ends_with(suffix)) return nullptr;
    return m_.find_class(name.substr(0, name.size() - suffix.size()));
  }

  // Whether `c` or one of its superclasses declares a readonly field.
  bool has_readonly_fields(const ClassInfo* c) const {
    // Bounded: an inheritance cycle is reported separately.
    for (std::size_t i = 0; c && i < m_.classes.size(); ++i) {
      for (const FieldInfo& f : c->fields)
        if (f.readonly) return true;
      c = c->parent_index < m_.classes.size() ? &m_.classes[c->parent_index] : nullptr;
    }
    return false;
  }

  // The class C if `fn` is a `C::__init_body` that may write readonly fields,
  // directly or through its superclasses' initializers.
  const ClassInfo* restricted_init_body(const Function& fn) const {
    const ClassInfo* c = class_of_member(fn, "::__init_body");
    return has_readonly_fields(c) ? c : nullptr;
  }

  bool writes_register(uint16_t r) const {
    for (const Block& b : fn_->blocks)
      for (const Instr& i : b.instrs)
        if (i.dst == r) return true;
    return false;
  }

  // In `C::init`: `r` is a local that only ever holds a `new C`.
  bool holds_new_object(uint16_t r, const ClassInfo& c) const {
    if (r < fn_->num_params) return false;
    for (const Block& b : fn_->blocks)
      for (const Instr& i : b.instrs) {
        if (i.dst != r) continue;
        if (i.op != Op::New || i.imm < 0 || static_cast<std::size_t>(i.imm) >= fn_->members.size() ||
            fn_->members[static_cast<std::size_t>(i.imm)].cls != c.name)
          return false;
      }
    return true;
  }

  // In `C::__init_body`: `r` is the receiver, never reassigned.
  bool holds_receiver(uint16_t r) const { return r == 0 && fn_->num_params > 0 && !writes_register(0); }

  void check_readonly_store(const Instr& in, const ClassInfo& c, const FieldInfo& f) {
    if (class_of_member(*fn_, "::init") == &c && holds_new_object(in.a, c)) return;
    if (class_of_member(*fn_, "::__init_body") == &c && holds_receiver(in.a)) return;
    error(std::format("field {}.{} is readonly: only {}::init may store to it, on the object it allocates, "
                      "and {}::__init_body, on its first parameter",
                      c.name, f.name, c.name, c.name));
  }

  // A restricted `P::__init_body` runs only as part of constructing its
  // receiver: called by P's own `init`, or by the `init` / `__init_body` of a
  // direct subclass.
  void check_init_body_call(const CallInfo& ci, const Function& callee) {
    const ClassInfo* p = restricted_init_body(callee);
    if (!p || ci.args.empty()) return;
    auto extends_p = [&](const ClassInfo* k) {
      return k && k->parent_index < m_.classes.size() && &m_.classes[k->parent_index] == p;
    };
    const ClassInfo* k = class_of_member(*fn_, "::init");
    if (k && (k == p || extends_p(k)) && holds_new_object(ci.args[0], *k)) return;
    if (extends_p(class_of_member(*fn_, "::__init_body")) && holds_receiver(ci.args[0])) return;
    error(std::format("'{}' initializes readonly fields: only a constructor of '{}' or of a direct subclass may "
                      "call it, on the object being constructed",
                      callee.name, p->name));
  }

  // Resolves the MemberRef of a New / FieldLoad / FieldStore.
  const MemberRef* member(const Instr& in) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->members.size()) {
      error("member side-table index out of range");
      return nullptr;
    }
    const MemberRef& mr = fn_->members[static_cast<std::size_t>(in.imm)];
    if (mr.struct_index < m_.structs.size() && m_.structs[mr.struct_index].name == mr.cls) {
      const StructInfo& st = m_.structs[mr.struct_index];
      if (in.op != Op::RefField) {
        error(std::format("'{}' is a struct: use 'ref.field' to reach its fields", mr.cls));
        return nullptr;
      }
      if (mr.field_index >= st.fields.size() || st.fields[mr.field_index].name != mr.field) {
        error(std::format("unresolved field '{}.{}'", mr.cls, mr.field));
        return nullptr;
      }
      return &mr;
    }
    if (mr.class_index >= m_.classes.size() || m_.classes[mr.class_index].name != mr.cls) {
      error(std::format("unresolved class '{}'", mr.cls));
      return nullptr;
    }
    const ClassInfo& c = m_.classes[mr.class_index];
    if (!mr.field.empty() &&
        (mr.field_index >= c.fields.size() || c.fields[mr.field_index].name != mr.field)) {
      error(std::format("unresolved field '{}.{}'", mr.cls, mr.field));
      return nullptr;
    }
    return &mr;
  }

  // The type a value stored into storage of type `t` must fit: narrow storage
  // takes an i32 and truncates it.
  static Type stored_type(Type t) { return is_narrow(t.kind) ? Type::i32() : t; }

  // The storage type `t` must match the op's suffix: `.t` exactly for a type
  // parameter of unknown kind, the concrete suffix everywhere else.
  bool check_storage(Type t, std::string_view what) {
    TypeKind want = storage_kind(*instr_), got = storage_class(t);
    if (got == want) return true;
    if (want == TypeKind::Param)
      error(std::format("{} has type {}, so '{}' cannot be used ('.t' is only for a type parameter of unknown kind; use .{})",
                        what, to_string(t), op_name(*instr_), type_kind_name(got)));
    else if (got == TypeKind::Param)
      error(std::format("{} has type {}, whose kind depends on the instantiation: use '.t', not '{}'", what,
                        to_string(t), op_name(*instr_)));
    else
      error(std::format("{} has type {}, but '{}' accesses {}", what, to_string(t), op_name(*instr_),
                        type_kind_name(want)));
    return false;
  }

  void verify_member_op(const Instr& in, const OpInfo& info) {
    const MemberRef* mr = member(in);
    if (!mr) return;
    if (mr->struct_index != kUnresolved) {
      verify_struct_ref_field(in, *mr);
      return;
    }
    const ClassInfo& c = m_.classes[mr->class_index];
    Type obj_type = Type::ref_class(c.name, mr->type_args).with_nullable(true);  // a null object operand traps
    if (!check_type_wf(obj_type, "class operand")) return;
    if (info.shape == Shape::New) {
      obj_type = obj_type.non_null();
      if (!mr->field.empty()) error("'new' takes a class, not a field");
      if (c.is_interface) error(std::format("cannot instantiate interface '{}'", c.name));
      if (c.is_abstract) error(std::format("cannot instantiate abstract class '{}'", c.name));
      if (check_reg(in.dst, "destination") && !is_subtype(obj_type, reg_type(in.dst)))
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(obj_type)));
      return;
    }
    if (mr->field.empty()) {
      error("expected a field reference (Class.field)");
      return;
    }
    check_typed(in.a, obj_type, "object operand");
    const FieldInfo& f = c.fields[mr->field_index];
    auto ft = f.type.subst(mr->type_args);
    std::string what = std::format("field {}.{}", element_spelling(obj_type.non_null()), f.name);
    if (!ft) {
      error(std::format("{} has type {}, which is not valid for these type arguments", what, to_string(f.type)));
      return;
    }
    if (in.op == Op::RefField) {
      // A byref allows later writes, so a readonly field has none.
      if (f.readonly) error(std::format("{} is readonly: 'ref.field' would allow writes to it", what));
      else if (!ft->is_struct() && !is_struct_field_type(*ft))
        error(std::format("{} has type {}: 'ref.field' needs a primitive or a struct", what, to_string(*ft)));
      else check_byref_dst(in.dst, *ft);
      return;
    }
    if (!check_storage(*ft, what)) return;
    if (info.shape == Shape::FieldLoad) {
      if (in.c != kNoReg) error("field.load has no value operand");
      if (check_reg(in.dst, "destination") && !is_subtype(*ft, reg_type(in.dst)))
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(*ft)));
    } else {
      if (in.dst != kNoReg) error("field.store has no destination");
      check_typed(in.c, stored_type(*ft), "value operand");
      if (f.readonly) check_readonly_store(in, c, f);
    }
  }

  // ref.field %a, S::f where %a is a byref<struct<S>>.
  void verify_struct_ref_field(const Instr& in, const MemberRef& mr) {
    const StructInfo& st = m_.structs[mr.struct_index];
    if (!mr.type_args.empty()) {
      error(std::format("struct '{}' takes no type arguments", st.name));
      return;
    }
    auto br = byref_operand(in.a, "object operand");
    if (!br) return;
    if (br->byref_elem() != Type::struct_(st.name)) {
      error(std::format("object operand has type {}, expected byref<struct<{}>>", to_string(*br), st.name));
      return;
    }
    check_byref_dst(in.dst, st.fields[mr.field_index].type);
  }

  void verify_type_op(const Instr& in) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->type_ops.size()) {
      error("type_ops side-table index out of range");
      return;
    }
    Type target = fn_->type_ops[static_cast<std::size_t>(in.imm)];
    if (!target.is_ref() || target.is_untyped_ref()) {  // (a type parameter is not a target either)
      error(std::format("'{}' target type must be a typed ref, got {}", op_name(in), to_string(target)));
      return;
    }
    if (!check_type_wf(target, op_name(in))) return;
    bool operand_ok = check_kind(in.a, TypeKind::Ref, "operand");
    if (in.op == Op::IsType) {
      check_typed(in.dst, Type::bool_(), "destination");  // the target's `?` is ignored: null is never an instance
    } else {
      // null passes through a cast, so the result is nullable if the operand is.
      Type result = target.with_nullable(target.nullable || (operand_ok && reg_type(in.a).nullable));
      if (check_reg(in.dst, "destination") && !is_subtype(result, reg_type(in.dst)))
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(result)));
    }
  }

  void verify_global_op(const Instr& in, const OpInfo& info) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->globals.size()) {
      error("global side-table index out of range");
      return;
    }
    const GlobalRef& gr = fn_->globals[static_cast<std::size_t>(in.imm)];
    if (gr.global_index >= m_.globals.size() || m_.globals[gr.global_index].name != gr.name) {
      error(std::format("unresolved global '{}'", gr.name));
      return;
    }
    const GlobalInfo& g = m_.globals[gr.global_index];
    if (!check_storage(g.type, std::format("global '{}'", g.name))) return;
    if (info.shape == Shape::GlobalLoad) {
      if (check_reg(in.dst, "destination") && !is_subtype(g.type, reg_type(in.dst)))
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(g.type)));
    } else {
      if (in.dst != kNoReg) error("global.store has no destination");
      check_typed(in.a, stored_type(g.type), "value operand");
    }
  }

  // Exact ref types for the array and string ops (the generic shape checks
  // already ran and checked kinds).
  void verify_heap_types(const Instr& in) {
    auto check_array = [&](uint16_t r, std::string_view role) -> std::optional<Type> {
      if (r >= fn_->regs.size()) return std::nullopt;
      Type t = reg_type(r);
      if (!t.is_ref()) return std::nullopt;  // already reported by check_kind
      if (!t.is_array()) {
        error(std::format("{} %{} has type {}, expected an array type", role, fn_->regs[r].name, to_string(t)));
        return std::nullopt;
      }
      return t;
    };
    // Only `ref<Array<E>>` can be allocated, written to or frozen.
    auto check_mutable = [&](uint16_t r, Type arr, std::string_view role) {
      if (arr.array_kind() == ArrayKind::Mutable) return true;
      error(std::format("{} %{} has type {}, expected a mutable array", role, fn_->regs[r].name, to_string(arr)));
      return false;
    };
    if (is_array_new(in.op)) {
      if (auto arr = check_array(in.dst, "destination")) {
        check_mutable(in.dst, *arr, "destination");
        check_storage(arr->element(), "array element");
      }
    } else if (in.op == Op::ArrayFreeze) {
      auto from = check_array(in.a, "operand");
      if (!from || !check_mutable(in.a, *from, "operand")) return;
      // Exactly ImmutableArray<E> (maybe nullable): the header gets the destination's own type.
      Type result = Type::ref_array(from->element(), ArrayKind::Immutable);
      if (check_reg(in.dst, "destination") && reg_type(in.dst).non_null() != result)
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(result)));
    } else if (in.op == Op::ArrayLen) {
      check_array(in.a, "operand");
    } else if (is_array_load(in.op) || is_array_store(in.op)) {
      auto arr = check_array(in.a, "array operand");
      if (!arr) return;
      if (is_array_store(in.op) && !check_mutable(in.a, *arr, "array operand")) return;
      Type elem = arr->element();
      if (!check_storage(elem, "array element")) return;
      if (is_array_load(in.op)) {
        if (check_reg(in.dst, "destination") && !is_subtype(elem, reg_type(in.dst)))
          error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(elem)));
      } else {
        check_typed(in.c, stored_type(elem), "value operand");
      }
    } else if (in.op == Op::StringLen ||
               (op_family(in.op) == Family::Print && op_info(in).type == TypeKind::Ref)) {
      if (in.a < fn_->regs.size() && reg_type(in.a).is_ref())
        check_typed(in.a, Type::ref_string().with_nullable(true), "operand");  // a null operand traps
    }
  }

  // Substitutes a callee / slot type with the call's type arguments.
  std::optional<Type> instantiate(Type t, std::span<const Type> args) {
    auto r = t.subst(args);
    if (!r) error(std::format("type {} is not valid for these type arguments", to_string(t)));
    return r;
  }

  // call.t Any::equals / Any::hashCode on values of a type parameter, a primitive or a struct.
  void verify_call_t(const Instr& in, const CallInfo& ci) {
    bool eq = ci.method == "equals";
    if (ci.callee != "Any" || (!eq && ci.method != "hashCode") || !ci.type_args.empty()) {
      error("'call.t' supports only Any::equals and Any::hashCode");
      return;
    }
    if (ci.callee_index >= m_.classes.size() || ci.slot_index >= m_.classes[ci.callee_index].vtable.size()) {
      error(std::format("unresolved virtual method 'Any.{}'", ci.method));
      return;
    }
    const VMethodInfo& vm = m_.classes[ci.callee_index].vtable[ci.slot_index];
    Type ret = eq ? Type::bool_() : Type::u64();
    if (vm.params.size() != (eq ? 1u : 0u) || vm.ret != ret) {
      error(std::format("'Any.{}' does not have the signature 'call.t' needs", ci.method));
      return;
    }
    if (ci.args.size() != (eq ? 2u : 1u)) {
      error(std::format("'call.t Any::{}' expects {} argument(s)", ci.method, eq ? 2 : 1));
      return;
    }
    for (uint16_t r : ci.args) {
      if (!check_reg(r, "argument")) return;
      const Type t = reg_type(r);
      if (!t.is_param() && !t.is_struct() && !is_struct_field_type(t)) {
        error("'call.t' arguments must have a type parameter, primitive or struct type");
        return;
      }
    }
    if (eq && reg_type(ci.args[0]).non_null() != reg_type(ci.args[1]).non_null()) {
      error("'call.t Any::equals' arguments must have the same type");
      return;
    }
    check_typed(in.dst, ret, "destination");
  }

  void verify_call(const Instr& in) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->calls.size()) {
      error("call side-table index out of range");
      return;
    }
    const CallInfo& ci = fn_->calls[static_cast<std::size_t>(in.imm)];
    for (Type ta : ci.type_args) {
      if (!ta.is_register_type() || ta.is_byref()) {
        error(std::format("type argument {} is not a register type", to_string(ta)));
        return;
      }
      if (!check_type_wf(ta, "type argument")) return;
    }
    if (in.op == Op::Call) {
      if (!ci.method.empty()) {
        error("direct 'call' cannot name a virtual method");
        return;
      }
      if (ci.callee_index >= m_.functions.size() || m_.functions[ci.callee_index].name != ci.callee) {
        error(std::format("unresolved call to '{}'", ci.callee));
        return;
      }
      const Function& callee = m_.functions[ci.callee_index];
      if (!ci.sig.empty() && callee.sig() != ci.sig) {
        error(std::format("call to '{}{}' resolved to '{}{}'", ci.callee, ci.sig, callee.name, callee.sig()));
        return;
      }
      if (!callee.captures.empty()) {
        error(std::format("cannot directly call capturing closure '{}' (use 'closure.new')", callee.name));
        return;
      }
      if (ci.type_args.size() != callee.type_params.size()) {
        error(std::format("'{}' takes {} type argument(s), got {}", callee.name, callee.type_params.size(),
                          ci.type_args.size()));
        return;
      }
      for (std::size_t i = 0; i < ci.type_args.size(); ++i) {
        Type bound = callee.type_params[i].bound;
        if (bound.is_void()) continue;
        auto b = instantiate(bound, ci.type_args);
        if (b && !is_subtype(ci.type_args[i], *b))
          error(std::format("type argument {} for '{}' is not within its bound {}", element_spelling(ci.type_args[i]),
                            callee.type_params[i].name, to_string(*b)));
      }
      check_init_body_call(ci, callee);
      if (ci.args.size() != callee.num_params) {
        error(std::format("'{}' expects {} argument(s), got {}", callee.name, callee.num_params,
                          ci.args.size()));
      } else {
        for (std::size_t i = 0; i < ci.args.size() && i < callee.regs.size(); ++i)
          if (auto pt = instantiate(callee.regs[i].type, ci.type_args))
            check_typed(ci.args[i], *pt, std::format("argument {}", i + 1));
      }
      if (in.dst != kNoReg) {
        auto ret = instantiate(callee.ret, ci.type_args);
        if (callee.ret.is_void())
          error(std::format("'{}' returns void; cannot assign its result", callee.name));
        else if (ret && check_reg(in.dst, "call result") && !is_subtype(*ret, reg_type(in.dst)))
          error(std::format("call result %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(*ret)));
      }
      return;
    }
    if (in.op == Op::CallT) {
      verify_call_t(in, ci);
      return;
    }
    // CallVirt or CallIface.
    if (ci.method.empty() || ci.callee_index >= m_.classes.size() || m_.classes[ci.callee_index].name != ci.callee) {
      error(std::format("unresolved virtual call to '{}.{}'", ci.callee, ci.method));
      return;
    }
    const ClassInfo& cls = m_.classes[ci.callee_index];
    if (in.op == Op::CallVirt && cls.is_interface) {
      error(std::format("'call.virt' cannot target interface '{}' (use 'call.iface')", cls.name));
      return;
    }
    if (in.op == Op::CallIface && !cls.is_interface) {
      error(std::format("'call.iface' cannot target class '{}' (use 'call.virt')", cls.name));
      return;
    }
    if (ci.slot_index >= cls.vtable.size() || cls.vtable[ci.slot_index].name != ci.method ||
        (!ci.sig.empty() && cls.vtable[ci.slot_index].sig() != ci.sig)) {
      error(std::format("unresolved virtual method '{}.{}{}'", ci.callee, ci.method, ci.sig));
      return;
    }
    Type owner = Type::ref_class(cls.name, ci.type_args).with_nullable(true);  // a null receiver traps
    if (!check_type_wf(owner, "call target")) return;
    const VMethodInfo& vm = cls.vtable[ci.slot_index];
    if (ci.args.size() != 1 + vm.params.size()) {
      error(std::format("'{}.{}' expects {} argument(s) (including receiver), got {}", cls.name, vm.name,
                        1 + vm.params.size(), ci.args.size()));
    } else {
      check_typed(ci.args[0], owner, "receiver");
      for (std::size_t i = 0; i < vm.params.size(); ++i)
        if (auto pt = instantiate(vm.params[i], ci.type_args))
          check_typed(ci.args[1 + i], *pt, std::format("argument {}", i + 2));
    }
    if (in.dst != kNoReg) {
      auto ret = instantiate(vm.ret, ci.type_args);
      if (vm.ret.is_void())
        error(std::format("'{}.{}' returns void; cannot assign its result", cls.name, vm.name));
      else if (ret && check_reg(in.dst, "call result") && !is_subtype(*ret, reg_type(in.dst)))
        error(std::format("call result %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(*ret)));
    }
  }

  void verify_closure_new(const Instr& in) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->calls.size()) {
      error("call side-table index out of range");
      return;
    }
    const CallInfo& ci = fn_->calls[static_cast<std::size_t>(in.imm)];
    for (Type ta : ci.type_args) {
      if (!ta.is_register_type() || ta.is_byref()) {
        error(std::format("type argument {} is not a register type", to_string(ta)));
        return;
      }
      if (!check_type_wf(ta, "type argument")) return;
    }
    if (!ci.method.empty()) {
      error("'closure.new' cannot name a virtual method");
      return;
    }
    if (ci.callee_index >= m_.functions.size() || m_.functions[ci.callee_index].name != ci.callee) {
      error(std::format("unresolved closure body '{}'", ci.callee));
      return;
    }
    const Function& callee = m_.functions[ci.callee_index];
    if (callee.is_extern) {
      error(std::format("extern function '{}' cannot be wrapped in a closure", callee.name));
      return;
    }
    if (restricted_init_body(callee)) {
      error(std::format("'{}' initializes readonly fields and cannot be wrapped in a closure", callee.name));
      return;
    }
    if (callee.num_this_tparams != 0) {
      error(std::format("closure body '{}' cannot have 'this' type parameters", callee.name));
      return;
    }
    if (callee.num_params == 0 || callee.regs.empty() || !callee.regs[0].type.is_untyped_ref()) {
      error(std::format("closure body '{}' must take 'ref' as its first parameter", callee.name));
      return;
    }
    if (ci.type_args.size() != callee.type_params.size()) {
      error(std::format("'{}' takes {} type argument(s), got {}", callee.name, callee.type_params.size(),
                        ci.type_args.size()));
      return;
    }
    for (std::size_t i = 0; i < ci.type_args.size(); ++i) {
      Type bound = callee.type_params[i].bound;
      if (bound.is_void()) continue;
      auto b = instantiate(bound, ci.type_args);
      if (b && !is_subtype(ci.type_args[i], *b))
        error(std::format("type argument {} for '{}' is not within its bound {}", element_spelling(ci.type_args[i]),
                          callee.type_params[i].name, to_string(*b)));
    }
    if (ci.args.size() != callee.captures.size()) {
      error(std::format("'closure.new {}' expects {} capture(s), got {}", callee.name, callee.captures.size(),
                        ci.args.size()));
    } else {
      for (std::size_t i = 0; i < ci.args.size(); ++i)
        if (auto ct = instantiate(callee.captures[i], ci.type_args))
          check_typed(ci.args[i], *ct, std::format("capture {}", i));
    }
    std::vector<Type> params;
    params.reserve(callee.num_params - 1);
    for (std::size_t i = 1; i < callee.num_params && i < callee.regs.size(); ++i) {
      auto pt = instantiate(callee.regs[i].type, ci.type_args);
      if (!pt) return;
      params.push_back(*pt);
    }
    auto ret = instantiate(callee.ret, ci.type_args);
    if (!ret) return;
    Type fn_ty = Type::ref_func(params, *ret);
    if (check_reg(in.dst, "destination") && !is_subtype(fn_ty, reg_type(in.dst)))
      error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                        to_string(reg_type(in.dst)), to_string(fn_ty)));
  }

  void verify_closure_cap(const Instr& in) {
    if (fn_->captures.empty()) {
      error("'closure.cap' used in non-capturing function");
      return;
    }
    if (!check_reg(in.a, "closure operand")) return;
    if (in.a != 0) error("'closure.cap' must read from parameter 0 (%env)");
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->captures.size()) {
      error(std::format("closure capture index {} out of range (function has {})", in.imm, fn_->captures.size()));
      return;
    }
    Type ct = fn_->captures[static_cast<std::size_t>(in.imm)];
    if (check_reg(in.dst, "destination") && !is_subtype(ct, reg_type(in.dst)))
      error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                        to_string(reg_type(in.dst)), to_string(ct)));
  }

  void verify_closure_call(const Instr& in) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->calls.size()) {
      error("call side-table index out of range");
      return;
    }
    const CallInfo& ci = fn_->calls[static_cast<std::size_t>(in.imm)];
    if (!ci.callee.empty() || !ci.method.empty() || !ci.type_args.empty()) {
      error("'closure.call' must not have a static callee, method, or type arguments");
      return;
    }
    if (!check_kind(in.a, TypeKind::Ref, "closure operand")) return;
    Type fn_t = reg_type(in.a);
    if (!fn_t.is_func()) {
      error(std::format("closure operand %{} has type {}, expected a function type", fn_->regs[in.a].name,
                        to_string(fn_t)));
      return;
    }
    std::span<const Type> params = fn_t.fn_params();
    if (ci.args.size() != params.size()) {
      error(std::format("closure call expects {} argument(s), got {}", params.size(), ci.args.size()));
    } else {
      for (std::size_t i = 0; i < ci.args.size(); ++i)
        check_typed(ci.args[i], params[i], std::format("argument {}", i + 1));
    }
    Type ret = fn_t.fn_ret();
    if (in.dst != kNoReg) {
      if (ret.is_void())
        error("closure returns void; cannot assign its result");
      else if (check_reg(in.dst, "call result") && !is_subtype(ret, reg_type(in.dst)))
        error(std::format("call result %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(ret)));
    }
  }
};

}  // namespace

std::vector<std::string> verify(const Module& m) { return Verifier(m).run(); }

}  // namespace kit
