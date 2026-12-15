#include "ir/link.h"

#include <algorithm>
#include <format>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kit {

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

// Function references: (name, signature), or a bare name while it is unique. Same answers as Module::index_of,
// without its linear search. Holds views of the function names, which linking does not change.
class FunctionRefs {
 public:
  explicit FunctionRefs(const Module& m) {
    for (std::size_t i = 0; i < m.functions.size(); ++i) {
      const Function& f = m.functions[i];
      if (!by_name_.try_emplace(f.name, static_cast<uint32_t>(i)).second) overloaded_.insert(f.name);
      by_key_.try_emplace(f.name + f.sig(), static_cast<uint32_t>(i));
    }
  }
  uint32_t index_of(std::string_view ref) const {
    auto [name, sig] = split_fn_ref(ref);
    if (sig.empty()) {
      auto it = by_name_.find(name);
      return overloaded_.contains(name) || it == by_name_.end() ? kUnresolved : it->second;
    }
    auto it = by_key_.find(std::string(ref));
    return it == by_key_.end() ? kUnresolved : it->second;
  }

 private:
  std::unordered_map<std::string_view, uint32_t> by_name_;
  std::unordered_set<std::string_view> overloaded_;
  std::unordered_map<std::string, uint32_t> by_key_;
};

// Selector coloring (docs/design/traits-and-composition.md §5B). A selector is an interface slot; a call.iface names
// one, and the receiver's class answers it by a single indexed load of MethodTable::dispatch_ids[color]. Two selectors
// conflict when some class that can have instances implements both interfaces, so colors are assigned to whole
// interfaces, greedily: an interface takes, for its slots, the lowest colors that no class implementing it has used for
// another interface. `Any`, when it is an interface, comes first so that its slots are colors 0..N-1, which the arrays
// and closures (that implement no other interface) share.
// An interface that some class lists twice (two instantiations, which the verifier rejects) stays uncolored: its
// calls search the interface table, which tells the instantiations apart.
void color_selectors(Module& m) {
  const std::size_t n = m.classes.size();
  for (ClassInfo& c : m.classes)
    if (c.is_interface)
      for (VMethodInfo& vm : c.vtable) vm.color = kNoColor;
  std::vector<std::vector<uint32_t>> implementors(n);  // per interface: the classes with instances that implement it
  std::vector<uint8_t> uncolored(n, 0);
  for (std::size_t ci = 0; ci < n; ++ci) {
    const ClassInfo& c = m.classes[ci];
    if (c.is_interface || c.is_abstract) continue;
    std::vector<uint32_t> seen;
    for (const IfaceImplInfo& ii : c.iface_impls) {
      if (ii.iface_index >= n || !m.classes[ii.iface_index].is_interface) continue;
      if (std::ranges::find(seen, ii.iface_index) != seen.end()) {
        uncolored[ii.iface_index] = 1;
        continue;
      }
      seen.push_back(ii.iface_index);
      implementors[ii.iface_index].push_back(static_cast<uint32_t>(ci));
    }
  }
  std::vector<uint32_t> order;
  for (std::size_t i = 0; i < n; ++i)
    if (m.classes[i].is_interface && !uncolored[i]) order.push_back(static_cast<uint32_t>(i));
  const auto is_any = [&](uint32_t i) { return m.classes[i].name == "Any"; };
  std::ranges::stable_sort(order, [&](uint32_t a, uint32_t b) {
    if (is_any(a) != is_any(b)) return is_any(a);
    if (implementors[a].size() != implementors[b].size()) return implementors[a].size() > implementors[b].size();
    return m.classes[a].vtable.size() > m.classes[b].vtable.size();
  });
  std::vector<std::vector<uint32_t>> used(n);  // per class: the colors of the slots it implements so far
  uint32_t colors = 0;
  for (uint32_t i : order) {
    ClassInfo& iface = m.classes[i];
    const std::size_t want = iface.vtable.size();
    std::vector<uint8_t> taken;
    for (uint32_t c : implementors[i])
      for (uint32_t k : used[c]) {
        if (k >= taken.size()) taken.resize(k + 1, 0);
        taken[k] = 1;
      }
    std::vector<uint32_t> mine;
    for (uint32_t k = 0; mine.size() < want; ++k)
      if (k >= taken.size() || !taken[k]) mine.push_back(k);
    for (std::size_t s = 0; s < want; ++s) iface.vtable[s].color = mine[s];
    for (uint32_t c : implementors[i]) used[c].insert(used[c].end(), mine.begin(), mine.end());
    if (!mine.empty()) colors = std::max(colors, mine.back() + 1);
  }
  m.num_dispatch_colors = colors;
}

}  // namespace

std::string name_sig_params(std::string_view sig, std::span<const TypeParam> scope) {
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

void canonicalize_decl_sigs(Module& m) {
  std::unordered_map<std::string_view, std::vector<uint32_t>> fns_by_name;
  std::unordered_map<std::string_view, uint32_t> cls_by_name;
  bool indexed = false;
  auto index = [&] {
    if (indexed) return;
    indexed = true;
    for (std::size_t i = 0; i < m.functions.size(); ++i)
      fns_by_name[m.functions[i].name].push_back(static_cast<uint32_t>(i));
    for (std::size_t i = 0; i < m.classes.size(); ++i)
      cls_by_name.try_emplace(m.classes[i].name, static_cast<uint32_t>(i));
  };
  // The signature of the function `name`, which names that function's own type parameters.
  auto fix_fn_sig = [&](std::string_view name, std::string& sig) {
    if (!has_named_params(sig)) return;
    index();
    auto it = fns_by_name.find(name);
    if (it == fns_by_name.end()) return;
    for (uint32_t idx : it->second) {
      const Function& f = m.functions[idx];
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
    const ClassInfo& c = m.classes[it->second];
    for (const VMethodInfo& vd : c.vdecls) {
      if (vd.name != method) continue;
      auto r = resolve_param_names(sig, method_scope(c, vd));
      if (r && *r == vd.sig()) {
        sig = std::move(*r);
        return;
      }
    }
  };
  for (GlobalInfo& g : m.globals) fix_ref(g.init);
  for (StructInfo& st : m.structs) {
    fix_ref(st.equals_fn);
    fix_ref(st.hash_fn);
  }
  for (ClassInfo& c : m.classes) {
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
  for (Function& fn : m.functions)
    for (CallInfo& ci : fn.calls)
      if (ci.method.empty() && !ci.callee.empty()) fix_fn_sig(ci.callee, ci.sig);
}

void canonicalize_call_sigs(Module& m) {
  std::unordered_map<std::string_view, uint32_t> cls_by_name;
  for (std::size_t i = 0; i < m.classes.size(); ++i)
    cls_by_name.try_emplace(m.classes[i].name, static_cast<uint32_t>(i));
  for (Function& fn : m.functions)
    for (CallInfo& ci : fn.calls) {
      if (ci.method.empty() || !has_named_params(ci.sig)) continue;
      auto it = cls_by_name.find(ci.callee);
      if (it == cls_by_name.end()) continue;
      const ClassInfo& c = m.classes[it->second];
      for (std::size_t i = c.vtable.size(); i-- > 0;) {
        const VMethodInfo& slot = c.vtable[i];
        if (slot.name != ci.method || slot.decl_class >= m.classes.size()) continue;
        auto r = resolve_param_names(ci.sig, method_scope(m.classes[slot.decl_class], slot));
        if (r && *r == slot.open_sig()) {
          ci.sig = std::move(*r);
          break;
        }
      }
    }
}

void assign_call_colors(Module& m) {
  for (Function& fn : m.functions)
    for (CallInfo& ci : fn.calls) {
      ci.color = kNoColor;
      if (ci.method.empty() || ci.callee_index >= m.classes.size() || ci.slot_index == kUnresolved) continue;
      const ClassInfo& callee = m.classes[ci.callee_index];
      if (callee.is_interface && ci.slot_index < callee.vtable.size()) ci.color = callee.vtable[ci.slot_index].color;
    }
}

std::expected<void, std::string> link_module(Module& m) {
  canonicalize_decl_sigs(m);
  // Name -> index maps (the first of duplicate names wins, like the linear lookups).
  const FunctionRefs fns(m);
  std::unordered_map<std::string_view, uint32_t> cls, gls;
  for (std::size_t i = 0; i < m.classes.size(); ++i) cls.try_emplace(m.classes[i].name, static_cast<uint32_t>(i));
  for (std::size_t i = 0; i < m.globals.size(); ++i) gls.try_emplace(m.globals[i].name, static_cast<uint32_t>(i));
  auto lookup = [](const auto& map, std::string_view name) {
    auto it = map.find(name);
    return it == map.end() ? kUnresolved : it->second;
  };
  auto fidx = [&](std::string_view ref) { return fns.index_of(ref); };
  auto cidx = [&](std::string_view n) { return lookup(cls, n); };
  auto gidx = [&](std::string_view n) { return lookup(gls, n); };
  for (GlobalInfo& g : m.globals) {
    g.init_index = kUnresolved;
    if (g.init.empty()) continue;
    g.init_index = fidx(g.init);
    if (g.init_index == kUnresolved)
      return std::unexpected(std::format("global '{}': unknown initializer function '{}'", g.name, g.init));
  }
  for (StructInfo& st : m.structs) {
    st.equals_index = st.hash_index = kUnresolved;
    for (auto [name, index] : {std::pair{&st.equals_fn, &st.equals_index}, std::pair{&st.hash_fn, &st.hash_index}}) {
      if (name->empty()) continue;
      *index = fidx(*name);
      if (*index == kUnresolved)
        return std::unexpected(std::format("struct '{}': unknown function '{}'", st.name, *name));
    }
  }
  for (ClassInfo& c : m.classes) {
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
  if (auto r = link_boxes(m); !r) return r;
  if (auto r = link_dispatch(m); !r) return r;
  canonicalize_call_sigs(m);
  for (Function& fn : m.functions) {
    for (CallInfo& ci : fn.calls) {
      ci.slot_index = kUnresolved;
      if (ci.callee.empty() && ci.method.empty()) continue;  // closure.call has no static callee
      if (ci.method.empty()) {
        ci.callee_index = fidx(ci.callee + ci.sig);
        if (ci.callee_index == kUnresolved)
          return std::unexpected(std::format("function '{}': call to {} function '{}{}'", fn.name,
                                             m.has_function_named(ci.callee) ? "unknown or ambiguous" : "unknown",
                                             ci.callee, ci.sig));
      } else {
        ci.callee_index = cidx(ci.callee);
        if (ci.callee_index == kUnresolved)
          return std::unexpected(
              std::format("function '{}': virtual call on unknown type '{}'", fn.name, ci.callee));
        ci.slot_index = m.classes[ci.callee_index].vmethod_index(ci.method, ci.sig);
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
        mr.struct_index = m.struct_index(mr.cls);
        if (mr.struct_index == kUnresolved)
          return std::unexpected(std::format("function '{}': unknown class '{}'", fn.name, mr.cls));
      }
      if (mr.field.empty()) continue;
      mr.field_index = mr.struct_index != kUnresolved ? m.structs[mr.struct_index].field_index(mr.field)
                                                      : m.classes[mr.class_index].field_index(mr.field);
      if (mr.field_index == kUnresolved)
        return std::unexpected(std::format("function '{}': {} '{}' has no field '{}'", fn.name,
                                           mr.struct_index != kUnresolved ? "struct" : "class", mr.cls, mr.field));
    }
    for (GlobalRef& gr : fn.globals) {
      gr.global_index = gidx(gr.name);
      if (gr.global_index == kUnresolved)
        return std::unexpected(std::format("function '{}': unknown global '{}'", fn.name, gr.name));
    }
    for (ExceptionHandler& h : fn.handlers) {
      h.catch_class_index = cidx(h.catch_class);
      if (h.catch_class_index == kUnresolved)
        return std::unexpected(std::format("function '{}': catch of unknown class '{}'", fn.name, h.catch_class));
    }
  }
  assign_call_colors(m);
  return {};
}

std::expected<void, std::string> link_boxes(Module& m) {
  for (StructInfo& st : m.structs) st.box_class = kUnresolved;
  for (std::size_t i = 0; i < m.classes.size(); ++i) {
    ClassInfo& c = m.classes[i];
    c.box_field_index = kUnresolved;
    if (!c.is_box()) continue;
    c.box_field_index = c.field_index(c.box_field);
    if (c.box_field_index == kUnresolved)
      return std::unexpected(std::format("class '{}': box field '{}' is not one of its fields", c.name, c.box_field));
    if (!c.box_of.is_struct()) continue;
    const uint32_t si = m.struct_index(c.box_of.struct_name());
    if (si == kUnresolved)
      return std::unexpected(std::format("class '{}': boxes unknown struct '{}'", c.name, c.box_of.struct_name()));
    if (m.structs[si].box_class != kUnresolved)
      return std::unexpected(std::format("struct '{}' has two boxes, '{}' and '{}'", m.structs[si].name,
                                         m.classes[m.structs[si].box_class].name, c.name));
    m.structs[si].box_class = static_cast<uint32_t>(i);
  }
  return {};
}

std::expected<void, std::string> link_dispatch(Module& m, uint32_t* at_class) {
  auto fail = [&](std::size_t cls, std::string msg) {
    if (at_class) *at_class = static_cast<uint32_t>(cls);
    return std::unexpected(std::move(msg));
  };
  canonicalize_decl_sigs(m);
  const FunctionRefs fns(m);
  auto fidx = [&](std::string_view ref) { return fns.index_of(ref); };
  std::unordered_map<std::string_view, uint32_t> cls_names;
  for (std::size_t i = 0; i < m.classes.size(); ++i) cls_names.try_emplace(m.classes[i].name, static_cast<uint32_t>(i));

  // The functions named by declarations, overrides and interface entries.
  for (std::size_t ci = 0; ci < m.classes.size(); ++ci) {
    ClassInfo& c = m.classes[ci];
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
  for (std::size_t i = 0; i < m.classes.size(); ++i) {
    ClassInfo& c = m.classes[i];
    c.vtable.clear();
    if (c.is_interface)
      if (auto r = add_declared(i, c); !r) return r;
  }

  // Classes, superclasses first.
  std::vector<uint8_t> state(m.classes.size(), 0);  // 0 new, 1 in progress, 2 done
  auto build = [&](auto&& self, std::size_t i) -> std::expected<void, std::string> {
    ClassInfo& c = m.classes[i];
    if (c.is_interface || state[i] == 2) return {};
    if (state[i] == 1) return {};  // a cycle: the verifier reports it
    state[i] = 1;
    c.vtable.clear();
    const ClassInfo* parent = nullptr;
    if (!c.parent.empty()) {
      if (c.parent_index >= m.classes.size() || m.classes[c.parent_index].name != c.parent)
        return fail(i, std::format("class '{}': unknown parent class '{}'", c.name, c.parent));
      if (auto r = self(self, c.parent_index); !r) return r;
      if (!m.classes[c.parent_index].is_interface) parent = &m.classes[c.parent_index];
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
      for (std::size_t steps = 0; p < m.classes.size() && !ancestor && steps <= m.classes.size(); ++steps) {
        ancestor = p == ov.cls_index;
        p = m.classes[p].parent_index;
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
      if (ii.iface_index >= m.classes.size() || m.classes[ii.iface_index].name != ii.iface)
        return fail(i, std::format("class '{}': unknown interface '{}'", c.name, ii.iface));
      const ClassInfo& iface = m.classes[ii.iface_index];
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
  for (std::size_t i = 0; i < m.classes.size(); ++i)
    if (auto r = build(build, i); !r) return r;
  color_selectors(m);
  return {};
}

}  // namespace kit
