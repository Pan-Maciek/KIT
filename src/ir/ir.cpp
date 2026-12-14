#include "ir/ir.h"

#include <algorithm>
#include <optional>
#include <format>
#include <unordered_map>
#include <unordered_set>

namespace kit {

int32_t Function::add_const(int64_t v) {
  for (std::size_t i = 0; i < consts.size(); ++i)
    if (consts[i] == v) return static_cast<int32_t>(i);
  consts.push_back(v);
  return static_cast<int32_t>(consts.size() - 1);
}

uint32_t ClassInfo::field_index(std::string_view field) const {
  for (std::size_t i = 0; i < fields.size(); ++i)
    if (fields[i].name == field) return static_cast<uint32_t>(i);
  return kUnresolved;
}

uint32_t StructInfo::field_index(std::string_view field) const {
  for (std::size_t i = 0; i < fields.size(); ++i)
    if (fields[i].name == field) return static_cast<uint32_t>(i);
  return kUnresolved;
}

uint32_t ClassInfo::vmethod_index(std::string_view name, std::string_view sig) const {
  uint32_t found = kUnresolved;
  // From the end: with equal signatures from two declaring classes, the most derived declaration is meant.
  for (std::size_t i = vtable.size(); i-- > 0;) {
    if (vtable[i].name != name) continue;
    if (!sig.empty()) {
      if (vtable[i].open_sig() == sig) return static_cast<uint32_t>(i);
      continue;
    }
    if (found != kUnresolved) return kUnresolved;  // ambiguous without a signature
    found = static_cast<uint32_t>(i);
  }
  return found;
}

std::string VMethodInfo::sig() const { return signature_suffix(params); }

bool Function::matches_ref(std::string_view ref) const {
  auto [n, sg] = split_fn_ref(ref);
  return n == name && (sg.empty() || sg == sig());
}

std::string Function::sig() const {
  std::vector<Type> ps;
  ps.reserve(num_params);
  for (uint16_t i = 0; i < num_params; ++i) ps.push_back(regs[i].type);
  return signature_suffix(ps);
}

std::pair<std::string_view, std::string_view> split_fn_ref(std::string_view ref) {
  std::size_t start = 0;
  if (!ref.empty() && ref[0] == '[') {
    start = ref.find(']');
    start = start == std::string_view::npos ? 0 : start + 1;
  }
  std::size_t b = ref.find('[', start);
  if (b == std::string_view::npos) return {ref, {}};
  return {ref.substr(0, b), ref.substr(b)};
}

std::vector<Type> ClassInfo::param_types() const {
  std::vector<Type> out;
  out.reserve(type_params.size());
  for (std::size_t i = 0; i < type_params.size(); ++i)
    out.push_back(Type::param(type_params[i].name, static_cast<uint32_t>(i)));
  return out;
}

Type ClassInfo::self_type() const { return Type::ref_class(name, param_types()); }

std::string Module::resolve_entry(std::string_view name) const {
  if (find(name)) return std::string(name);
  std::string found;
  for (const Function& f : functions) {
    if (f.name.empty() || f.name[0] != '[') continue;
    std::size_t close = f.name.find(']');
    if (close == std::string::npos || std::string_view(f.name).substr(close + 1) != name) continue;
    if (!found.empty()) return {};
    found = f.name;
  }
  return found;
}

const Function* Module::find(std::string_view name) const {
  uint32_t i = index_of(name);
  return i == kUnresolved ? nullptr : &functions[i];
}

uint32_t Module::index_of(std::string_view ref) const {
  auto [name, sig] = split_fn_ref(ref);
  uint32_t found = kUnresolved;
  for (std::size_t i = 0; i < functions.size(); ++i) {
    if (functions[i].name != name) continue;
    if (!sig.empty()) {
      if (functions[i].sig() == sig) return static_cast<uint32_t>(i);
      continue;
    }
    if (found != kUnresolved) return kUnresolved;  // ambiguous without a signature
    found = static_cast<uint32_t>(i);
  }
  return found;
}

bool Module::has_function_named(std::string_view name) const {
  for (const Function& f : functions)
    if (f.name == name) return true;
  return false;
}

const ClassInfo* Module::find_class(std::string_view name) const {
  uint32_t i = class_index(name);
  return i == kUnresolved ? nullptr : &classes[i];
}

uint32_t Module::class_index(std::string_view name) const {
  for (std::size_t i = 0; i < classes.size(); ++i)
    if (classes[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
}

const StructInfo* Module::find_struct(std::string_view name) const {
  uint32_t i = struct_index(name);
  return i == kUnresolved ? nullptr : &structs[i];
}

uint32_t Module::struct_index(std::string_view name) const {
  for (std::size_t i = 0; i < structs.size(); ++i)
    if (structs[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
}

const GlobalInfo* Module::find_global(std::string_view name) const {
  uint32_t i = global_index(name);
  return i == kUnresolved ? nullptr : &globals[i];
}

uint32_t Module::global_index(std::string_view name) const {
  for (std::size_t i = 0; i < globals.size(); ++i)
    if (globals[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
}

namespace {

bool is_name_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_name_char(char c) { return is_name_start(c) || (c >= '0' && c <= '9'); }

// True if the signature writes a type parameter by name (`#T`) and not only by ordinal (`#0`).
bool has_named_params(std::string_view sig) {
  for (std::size_t i = 0; i + 1 < sig.size(); ++i)
    if (sig[i] == '#' && is_name_start(sig[i + 1])) return true;
  return false;
}

// Rewrites each `#Name` of `sig` to `#i`, i being the position of Name in `scope`; nullopt if a name is not in scope.
std::optional<std::string> resolve_param_names(std::string_view sig, std::span<const TypeParam> scope) {
  std::string out;
  for (std::size_t i = 0; i < sig.size(); ++i) {
    if (sig[i] != '#' || i + 1 >= sig.size() || !is_name_start(sig[i + 1])) {
      out += sig[i];
      continue;
    }
    std::size_t end = i + 1;
    while (end < sig.size() && is_name_char(sig[end])) ++end;
    std::string_view name = sig.substr(i + 1, end - i - 1);
    std::size_t k = 0;
    while (k < scope.size() && scope[k].name != name) ++k;
    if (k == scope.size()) return std::nullopt;
    out += '#' + std::to_string(k);
    i = end - 1;
  }
  return out;
}

// The type parameters a signature of `vm`, a method of `c`, can name.
std::vector<TypeParam> method_scope(const ClassInfo& c, const VMethodInfo& vm) {
  std::vector<TypeParam> out = c.type_params;
  out.insert(out.end(), vm.type_params.begin(), vm.type_params.end());
  return out;
}

}  // namespace

std::string Module::name_sig_params(std::string_view sig, std::span<const TypeParam> scope) {
  std::string out;
  for (std::size_t i = 0; i < sig.size(); ++i) {
    if (sig[i] != '#' || i + 1 >= sig.size() || sig[i + 1] < '0' || sig[i + 1] > '9') {
      out += sig[i];
      continue;
    }
    std::size_t end = i + 1;
    std::size_t k = 0;
    while (end < sig.size() && sig[end] >= '0' && sig[end] <= '9') k = k * 10 + static_cast<std::size_t>(sig[end++] - '0');
    out += k < scope.size() ? "#" + scope[k].name : std::string(sig.substr(i, end - i));
    i = end - 1;
  }
  return out;
}

void Module::canonicalize_decl_sigs() {
  std::unordered_map<std::string_view, std::vector<uint32_t>> fns_by_name;
  std::unordered_map<std::string_view, uint32_t> cls_by_name;
  bool indexed = false;
  auto index = [&] {
    if (indexed) return;
    indexed = true;
    for (std::size_t i = 0; i < functions.size(); ++i) fns_by_name[functions[i].name].push_back(static_cast<uint32_t>(i));
    for (std::size_t i = 0; i < classes.size(); ++i) cls_by_name.try_emplace(classes[i].name, static_cast<uint32_t>(i));
  };
  // The signature of the function `name`, which names that function's own type parameters.
  auto fix_fn_sig = [&](std::string_view name, std::string& sig) {
    if (!has_named_params(sig)) return;
    index();
    auto it = fns_by_name.find(name);
    if (it == fns_by_name.end()) return;
    for (uint32_t idx : it->second) {
      const Function& f = functions[idx];
      auto r = resolve_param_names(sig, f.type_params);
      if (r && *r == f.sig()) {
        sig = std::move(*r);
        return;
      }
    }
  };
  auto fix_ref = [&](std::string& ref) {
    auto [n, s] = split_fn_ref(ref);
    if (s.empty() || !has_named_params(s)) return;
    std::string sg(s);
    fix_fn_sig(n, sg);
    if (sg != s) {
      std::string fixed = std::string(n) + sg;
      ref = std::move(fixed);
    }
  };
  // The signature of the virtual method `method` declared by class `cls`, which names the class's type parameters.
  auto fix_decl_sig = [&](std::string_view cls, std::string_view method, std::string& sig) {
    if (!has_named_params(sig)) return;
    index();
    auto it = cls_by_name.find(cls);
    if (it == cls_by_name.end()) return;
    const ClassInfo& c = classes[it->second];
    for (const VMethodInfo& vd : c.vdecls) {
      if (vd.name != method) continue;
      auto r = resolve_param_names(sig, method_scope(c, vd));
      if (r && *r == vd.sig()) {
        sig = std::move(*r);
        return;
      }
    }
  };
  for (GlobalInfo& g : globals) fix_ref(g.init);
  for (StructInfo& st : structs) {
    fix_ref(st.equals_fn);
    fix_ref(st.hash_fn);
  }
  for (ClassInfo& c : classes) {
    for (VMethodInfo& vm : c.vdecls) fix_ref(vm.impl);
    for (OverrideInfo& ov : c.overrides) {
      fix_decl_sig(ov.cls, ov.name, ov.sig);
      fix_ref(ov.impl);
    }
    for (IfaceImplInfo& ii : c.iface_impls)
      for (IfaceEntryInfo& e : ii.entries) {
        fix_decl_sig(ii.iface, e.name, e.sig);
        fix_ref(e.impl);
      }
  }
  for (Function& fn : functions)
    for (CallInfo& ci : fn.calls)
      if (ci.method.empty() && !ci.callee.empty()) fix_fn_sig(ci.callee, ci.sig);
}

void Module::canonicalize_call_sigs() {
  std::unordered_map<std::string_view, uint32_t> cls_by_name;
  for (std::size_t i = 0; i < classes.size(); ++i) cls_by_name.try_emplace(classes[i].name, static_cast<uint32_t>(i));
  for (Function& fn : functions)
    for (CallInfo& ci : fn.calls) {
      if (ci.method.empty() || !has_named_params(ci.sig)) continue;
      auto it = cls_by_name.find(ci.callee);
      if (it == cls_by_name.end()) continue;
      const ClassInfo& c = classes[it->second];
      for (std::size_t i = c.vtable.size(); i-- > 0;) {
        const VMethodInfo& slot = c.vtable[i];
        if (slot.name != ci.method || slot.decl_class >= classes.size()) continue;
        auto r = resolve_param_names(ci.sig, method_scope(classes[slot.decl_class], slot));
        if (r && *r == slot.open_sig()) {
          ci.sig = std::move(*r);
          break;
        }
      }
    }
}

std::expected<void, std::string> Module::link() {
  canonicalize_decl_sigs();
  // Name -> index maps (the first of duplicate names wins, like the linear lookups).
  // Functions are found by (name, signature); a bare name works while it is unique.
  std::unordered_map<std::string_view, uint32_t> fns, cls, gls;
  std::unordered_set<std::string_view> overloaded;
  std::unordered_map<std::string, uint32_t> fn_keys;
  for (std::size_t i = 0; i < functions.size(); ++i) {
    if (!fns.try_emplace(functions[i].name, static_cast<uint32_t>(i)).second) overloaded.insert(functions[i].name);
    fn_keys.try_emplace(functions[i].name + functions[i].sig(), static_cast<uint32_t>(i));
  }
  for (std::size_t i = 0; i < classes.size(); ++i) cls.try_emplace(classes[i].name, static_cast<uint32_t>(i));
  for (std::size_t i = 0; i < globals.size(); ++i) gls.try_emplace(globals[i].name, static_cast<uint32_t>(i));
  auto lookup = [](const auto& map, std::string_view name) {
    auto it = map.find(name);
    return it == map.end() ? kUnresolved : it->second;
  };
  auto fidx = [&](std::string_view ref) {
    auto [name, sig] = split_fn_ref(ref);
    if (sig.empty()) return overloaded.contains(name) ? kUnresolved : lookup(fns, name);
    auto it = fn_keys.find(std::string(ref));
    return it == fn_keys.end() ? kUnresolved : it->second;
  };
  auto cidx = [&](std::string_view n) { return lookup(cls, n); };
  auto gidx = [&](std::string_view n) { return lookup(gls, n); };
  for (GlobalInfo& g : globals) {
    g.init_index = kUnresolved;
    if (g.init.empty()) continue;
    g.init_index = fidx(g.init);
    if (g.init_index == kUnresolved)
      return std::unexpected(std::format("global '{}': unknown initializer function '{}'", g.name, g.init));
  }
  for (StructInfo& st : structs) {
    st.equals_index = st.hash_index = kUnresolved;
    for (auto [name, index] : {std::pair{&st.equals_fn, &st.equals_index}, std::pair{&st.hash_fn, &st.hash_index}}) {
      if (name->empty()) continue;
      *index = fidx(*name);
      if (*index == kUnresolved)
        return std::unexpected(std::format("struct '{}': unknown function '{}'", st.name, *name));
    }
  }
  for (ClassInfo& c : classes) {
    c.parent_index = kUnresolved;
    if (!c.parent.empty()) {
      c.parent_index = cidx(c.parent);
      if (c.parent_index == kUnresolved)
        return std::unexpected(std::format("class '{}': unknown parent class '{}'", c.name, c.parent));
    }
    c.super_interface_indices.assign(c.super_interfaces.size(), kUnresolved);
    for (std::size_t i = 0; i < c.super_interfaces.size(); ++i) {
      c.super_interface_indices[i] = cidx(c.super_interfaces[i]);
      if (c.super_interface_indices[i] == kUnresolved)
        return std::unexpected(
            std::format("interface '{}': unknown super-interface '{}'", c.name, c.super_interfaces[i]));
    }
    for (IfaceImplInfo& ii : c.iface_impls) {
      ii.iface_index = cidx(ii.iface);
      if (ii.iface_index == kUnresolved)
        return std::unexpected(std::format("class '{}': unknown interface '{}'", c.name, ii.iface));
    }
  }
  if (auto r = link_boxes(); !r) return r;
  if (auto r = link_dispatch(); !r) return r;
  canonicalize_call_sigs();
  for (Function& fn : functions) {
    for (CallInfo& ci : fn.calls) {
      ci.slot_index = kUnresolved;
      if (ci.callee.empty() && ci.method.empty()) continue;  // closure.call has no static callee
      if (ci.method.empty()) {
        ci.callee_index = fidx(ci.callee + ci.sig);
        if (ci.callee_index == kUnresolved)
          return std::unexpected(std::format("function '{}': call to {} function '{}{}'", fn.name,
                                             has_function_named(ci.callee) ? "unknown or ambiguous" : "unknown",
                                             ci.callee, ci.sig));
      } else {
        ci.callee_index = cidx(ci.callee);
        if (ci.callee_index == kUnresolved)
          return std::unexpected(
              std::format("function '{}': virtual call on unknown type '{}'", fn.name, ci.callee));
        ci.slot_index = classes[ci.callee_index].vmethod_index(ci.method, ci.sig);
        if (ci.slot_index == kUnresolved)
          return std::unexpected(std::format("function '{}': type '{}' has no (unambiguous) virtual method '{}{}'",
                                             fn.name, ci.callee, ci.method, ci.sig));
      }
    }
    for (MemberRef& mr : fn.members) {
      mr.class_index = cidx(mr.cls);
      mr.struct_index = kUnresolved;
      mr.field_index = kUnresolved;
      if (mr.class_index == kUnresolved) {
        mr.struct_index = struct_index(mr.cls);
        if (mr.struct_index == kUnresolved)
          return std::unexpected(std::format("function '{}': unknown class '{}'", fn.name, mr.cls));
      }
      if (mr.field.empty()) continue;
      mr.field_index = mr.struct_index != kUnresolved ? structs[mr.struct_index].field_index(mr.field)
                                                      : classes[mr.class_index].field_index(mr.field);
      if (mr.field_index == kUnresolved)
        return std::unexpected(std::format("function '{}': {} '{}' has no field '{}'", fn.name,
                                           mr.struct_index != kUnresolved ? "struct" : "class", mr.cls, mr.field));
    }
    for (GlobalRef& gr : fn.globals) {
      gr.global_index = gidx(gr.name);
      if (gr.global_index == kUnresolved)
        return std::unexpected(std::format("function '{}': unknown global '{}'", fn.name, gr.name));
    }
  }
  return {};
}

std::expected<void, std::string> Module::link_boxes() {
  for (StructInfo& st : structs) st.box_class = kUnresolved;
  for (std::size_t i = 0; i < classes.size(); ++i) {
    ClassInfo& c = classes[i];
    c.box_field_index = kUnresolved;
    if (!c.is_box()) continue;
    c.box_field_index = c.field_index(c.box_field);
    if (c.box_field_index == kUnresolved)
      return std::unexpected(std::format("class '{}': box field '{}' is not one of its fields", c.name, c.box_field));
    if (!c.box_of.is_struct()) continue;
    const uint32_t si = struct_index(c.box_of.struct_name());
    if (si == kUnresolved)
      return std::unexpected(std::format("class '{}': boxes unknown struct '{}'", c.name, c.box_of.struct_name()));
    if (structs[si].box_class != kUnresolved)
      return std::unexpected(std::format("struct '{}' has two boxes, '{}' and '{}'", structs[si].name,
                                         classes[structs[si].box_class].name, c.name));
    structs[si].box_class = static_cast<uint32_t>(i);
  }
  return {};
}

std::expected<void, std::string> Module::link_dispatch(uint32_t* at_class) {
  auto fail = [&](std::size_t cls, std::string msg) {
    if (at_class) *at_class = static_cast<uint32_t>(cls);
    return std::unexpected(std::move(msg));
  };
  canonicalize_decl_sigs();
  // Function references: (name, signature), or a bare name while it is unique.
  std::unordered_map<std::string, uint32_t> fn_keys;
  std::unordered_map<std::string_view, uint32_t> fn_names;
  std::unordered_set<std::string_view> overloaded;
  for (std::size_t i = 0; i < functions.size(); ++i) {
    if (!fn_names.try_emplace(functions[i].name, static_cast<uint32_t>(i)).second) overloaded.insert(functions[i].name);
    fn_keys.try_emplace(functions[i].name + functions[i].sig(), static_cast<uint32_t>(i));
  }
  auto fidx = [&](std::string_view ref) -> uint32_t {
    auto [name, sig] = split_fn_ref(ref);
    if (sig.empty()) {
      auto it = fn_names.find(name);
      return overloaded.contains(name) || it == fn_names.end() ? kUnresolved : it->second;
    }
    auto it = fn_keys.find(std::string(ref));
    return it == fn_keys.end() ? kUnresolved : it->second;
  };
  std::unordered_map<std::string_view, uint32_t> cls_names;
  for (std::size_t i = 0; i < classes.size(); ++i) cls_names.try_emplace(classes[i].name, static_cast<uint32_t>(i));

  // The functions named by declarations, overrides and interface entries.
  for (std::size_t ci = 0; ci < classes.size(); ++ci) {
    ClassInfo& c = classes[ci];
    auto resolve = [&](const std::string& impl, uint32_t& index, const std::string& what) -> std::expected<void, std::string> {
      index = kUnresolved;
      if (impl.empty()) return {};
      index = fidx(impl);
      if (index == kUnresolved) return fail(ci, std::format("class '{}': {} references unknown function '{}'", c.name, what, impl));
      return {};
    };
    for (VMethodInfo& vm : c.vdecls)
      if (auto r = resolve(vm.impl, vm.impl_index, std::format("virtual method '{}'", vm.name)); !r) return r;
    for (OverrideInfo& ov : c.overrides)
      if (auto r = resolve(ov.impl, ov.impl_index, std::format("override of '{}::{}'", ov.cls, ov.name)); !r) return r;
    for (IfaceImplInfo& ii : c.iface_impls)
      for (IfaceEntryInfo& e : ii.entries)
        if (auto r = resolve(e.impl, e.impl_index, std::format("interface '{}' entry '{}'", ii.iface, e.name)); !r)
          return r;
  }

  auto by_name_sig = [](const VMethodInfo& a, const VMethodInfo& b) {
    if (a.name != b.name) return a.name < b.name;
    return a.sig() < b.sig();
  };
  // Appends `decls`, sorted, to `table` as the slots of class `owner`.
  auto add_declared = [&](std::size_t owner, ClassInfo& c) -> std::expected<void, std::string> {
    std::vector<VMethodInfo> sorted = c.vdecls;
    std::ranges::stable_sort(sorted, by_name_sig);
    for (VMethodInfo& vm : sorted) {
      vm.decl_class = static_cast<uint32_t>(owner);
      vm.decl_sig = vm.sig();
      // A redeclaration has the parameter types of a slot as seen from here. Equal open signatures of different
      // classes are not one: `#0` names each class's own parameter.
      for (const VMethodInfo& have : c.vtable)
        if (have.name == vm.name && signature_suffix(have.params) == vm.decl_sig)
          return fail(owner, std::format("{} '{}' declares virtual method '{}{}' twice or redeclares an inherited one "
                                         "(use 'override')",
                                         c.is_interface ? "interface" : "class", c.name, vm.name, vm.decl_sig));
      c.vtable.push_back(std::move(vm));
    }
    return {};
  };

  // Interface slots depend on nothing else.
  for (std::size_t i = 0; i < classes.size(); ++i) {
    ClassInfo& c = classes[i];
    c.vtable.clear();
    if (c.is_interface)
      if (auto r = add_declared(i, c); !r) return r;
  }

  // Classes, superclasses first.
  std::vector<uint8_t> state(classes.size(), 0);  // 0 new, 1 in progress, 2 done
  auto build = [&](auto&& self, std::size_t i) -> std::expected<void, std::string> {
    ClassInfo& c = classes[i];
    if (c.is_interface || state[i] == 2) return {};
    if (state[i] == 1) return {};  // a cycle: the verifier reports it
    state[i] = 1;
    c.vtable.clear();
    const ClassInfo* parent = nullptr;
    if (!c.parent.empty()) {
      if (c.parent_index >= classes.size() || classes[c.parent_index].name != c.parent)
        return fail(i, std::format("class '{}': unknown parent class '{}'", c.name, c.parent));
      if (auto r = self(self, c.parent_index); !r) return r;
      if (!classes[c.parent_index].is_interface) parent = &classes[c.parent_index];
    }
    if (parent) {
      if (c.parent_args.size() != parent->type_params.size())
        return fail(i, std::format("class '{}': parent '{}' takes {} type argument(s), got {}", c.name, parent->name,
                                   parent->type_params.size(), c.parent_args.size()));
      for (const VMethodInfo& slot : parent->vtable) {
        VMethodInfo e = slot;  // the parent's slot, in this class's type-parameter context
        // The method's own parameters follow this class's.
        std::vector<Type> args = c.parent_args;
        for (std::size_t j = 0; j < slot.type_params.size(); ++j)
          args.push_back(Type::param(slot.type_params[j].name, static_cast<uint32_t>(c.type_params.size() + j)));
        for (TypeParam& tp : e.type_params) {
          auto t = tp.bound.subst(args);
          if (!t) return fail(i, std::format("class '{}': inherited '{}.{}' is not valid for the parent's type arguments", c.name, parent->name, slot.name));
          tp.bound = *t;
        }
        for (Type& p : e.params) {
          auto t = p.subst(args);
          if (!t) return fail(i, std::format("class '{}': inherited '{}.{}' is not valid for the parent's type arguments", c.name, parent->name, slot.name));
          p = *t;
        }
        auto r = e.ret.subst(args);
        if (!r) return fail(i, std::format("class '{}': inherited '{}.{}' is not valid for the parent's type arguments", c.name, parent->name, slot.name));
        e.ret = *r;
        c.vtable.push_back(std::move(e));
      }
    }
    for (OverrideInfo& ov : c.overrides) {
      ov.cls_index = kUnresolved;
      ov.slot = kUnresolved;
      auto it = cls_names.find(ov.cls);
      if (it == cls_names.end())
        return fail(i, std::format("class '{}': override names unknown class '{}'", c.name, ov.cls));
      ov.cls_index = it->second;
      bool ancestor = false;
      uint32_t p = c.parent_index;
      for (std::size_t steps = 0; p < classes.size() && !ancestor && steps <= classes.size(); ++steps) {
        ancestor = p == ov.cls_index;
        p = classes[p].parent_index;
      }
      if (!ancestor)
        return fail(i, std::format("class '{}': cannot override '{}::{}{}': '{}' is not a superclass", c.name, ov.cls,
                                   ov.name, ov.sig, ov.cls));
      for (std::size_t k = 0; k < c.vtable.size(); ++k) {
        const VMethodInfo& slot = c.vtable[k];
        if (slot.decl_class == ov.cls_index && slot.name == ov.name && slot.decl_sig == ov.sig) {
          ov.slot = static_cast<uint32_t>(k);
          break;
        }
      }
      if (ov.slot == kUnresolved)
        return fail(i, std::format("class '{}': '{}' declares no virtual method '{}{}'", c.name, ov.cls, ov.name, ov.sig));
      for (const OverrideInfo& other : c.overrides) {
        if (&other == &ov) break;
        if (other.slot == ov.slot)
          return fail(i, std::format("class '{}': '{}::{}{}' is overridden twice", c.name, ov.cls, ov.name, ov.sig));
      }
      c.vtable[ov.slot].impl = ov.impl;
      c.vtable[ov.slot].impl_index = ov.impl_index;
    }
    if (auto r = add_declared(i, c); !r) return r;

    for (IfaceImplInfo& ii : c.iface_impls) {
      ii.impls.clear();
      ii.impl_indices.clear();
      if (ii.iface_index >= classes.size() || classes[ii.iface_index].name != ii.iface)
        return fail(i, std::format("class '{}': unknown interface '{}'", c.name, ii.iface));
      const ClassInfo& iface = classes[ii.iface_index];
      if (!iface.is_interface) continue;  // reported by the verifier
      const std::size_t n = iface.vtable.size();
      ii.impls.assign(n, "");
      ii.impl_indices.assign(n, kUnresolved);
      std::vector<bool> explicit_(n, false);
      for (IfaceEntryInfo& e : ii.entries) {
        e.slot = kUnresolved;
        for (std::size_t k = 0; k < n; ++k)
          if (iface.vtable[k].name == e.name && iface.vtable[k].decl_sig == e.sig) {
            e.slot = static_cast<uint32_t>(k);
            break;
          }
        if (e.slot == kUnresolved)
          return fail(i, std::format("class '{}': interface '{}' declares no virtual method '{}{}'", c.name, ii.iface, e.name, e.sig));
        if (explicit_[e.slot])
          return fail(i, std::format("class '{}': '{}.{}{}' is implemented twice", c.name, ii.iface, e.name, e.sig));
        explicit_[e.slot] = true;
        ii.impls[e.slot] = e.impl;
        ii.impl_indices[e.slot] = e.impl_index;
      }
      // Without an entry: what the superclass does for the same instantiation, else the interface's own default.
      const IfaceImplInfo* inherited = nullptr;
      if (parent) {
        Type want = Type::ref_class(ii.iface, ii.iface_args);
        for (const IfaceImplInfo& pii : parent->iface_impls) {
          auto have = Type::ref_class(pii.iface, pii.iface_args).subst(c.parent_args);
          if (pii.iface_index == ii.iface_index && have && *have == want && pii.impls.size() == n) {
            inherited = &pii;
            break;
          }
        }
      }
      for (std::size_t k = 0; k < n; ++k) {
        if (explicit_[k]) continue;
        if (inherited) {
          ii.impls[k] = inherited->impls[k];
          ii.impl_indices[k] = inherited->impl_indices[k];
        } else {
          ii.impls[k] = iface.vtable[k].impl;
          ii.impl_indices[k] = iface.vtable[k].impl_index;
        }
      }
    }
    state[i] = 2;
    return {};
  };
  for (std::size_t i = 0; i < classes.size(); ++i)
    if (auto r = build(build, i); !r) return r;
  return {};
}

}  // namespace kit
