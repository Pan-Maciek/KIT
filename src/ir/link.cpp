#include "ir/link.h"

#include <algorithm>
#include <format>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kit {

namespace {

// Function references: (name, signature), or a bare name while it is unique. Same answers as Module::index_of,
// without its linear search. Holds views of the function names, which linking does not change.
class FunctionRefs {
 public:
  explicit FunctionRefs(const Module& m) : source_(m.source.get()) {
    if (source_) return;
    for (std::size_t i = 0; i < m.functions.size(); ++i) {
      const Function& f = m.functions[i];
      if (!by_name_.try_emplace(f.name, static_cast<uint32_t>(i)).second) overloaded_.insert(f.name);
      by_key_.try_emplace(f.name + f.sig(), static_cast<uint32_t>(i));
    }
  }
  uint32_t index_of(std::string_view ref) const {
    if (source_) return source_->linked_index(ref);
    auto [name, sig] = split_fn_ref(ref);
    if (sig.empty()) {
      auto it = by_name_.find(name);
      return overloaded_.contains(name) || it == by_name_.end() ? kUnresolved : it->second;
    }
    auto it = by_key_.find(std::string(ref));
    return it == by_key_.end() ? kUnresolved : it->second;
  }

 private:
  const FunctionSource* source_;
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
    if (c.is_interface) continue;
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

namespace {

void assign_call_colors(const Module& m, Function& fn) {
  for (CallInfo& ci : fn.calls) {
    ci.color = kNoColor;
    if (ci.method.empty() || ci.callee_index >= m.classes.size() || ci.slot_index == kUnresolved) continue;
    const ClassInfo& callee = m.classes[ci.callee_index];
    if (callee.is_interface && ci.slot_index < callee.vtable.size()) ci.color = callee.vtable[ci.slot_index].color;
  }
}

}  // namespace

void assign_call_colors(Module& m) {
  for (Function& fn : m.functions) assign_call_colors(m, fn);
}

struct LinkNames::Maps {
  explicit Maps(const Module& m) : functions(m) {
    for (std::size_t i = 0; i < m.classes.size(); ++i) classes.try_emplace(m.classes[i].name, static_cast<uint32_t>(i));
    for (std::size_t i = 0; i < m.globals.size(); ++i) globals.try_emplace(m.globals[i].name, static_cast<uint32_t>(i));
  }
  FunctionRefs functions;
  std::unordered_map<std::string_view, uint32_t> classes, globals;
};

LinkNames::LinkNames(const Module& m) : maps_(std::make_unique<Maps>(m)) {}
LinkNames::~LinkNames() = default;
uint32_t LinkNames::function(std::string_view ref) const { return maps_->functions.index_of(ref); }
uint32_t LinkNames::class_(std::string_view name) const {
  auto it = maps_->classes.find(name);
  return it == maps_->classes.end() ? kUnresolved : it->second;
}
uint32_t LinkNames::global(std::string_view name) const {
  auto it = maps_->globals.find(name);
  return it == maps_->globals.end() ? kUnresolved : it->second;
}

std::expected<void, std::string> link_function(const Module& m, const LinkNames& names, Function& fn) {
  for (CallInfo& ci : fn.calls) {
    ci.slot_index = kUnresolved;
    if (ci.callee.empty() && ci.method.empty()) continue;  // closure.call has no static callee
    if (ci.method.empty()) {
      ci.callee_index = names.function(ci.callee + ci.sig);
      if (ci.callee_index == kUnresolved)
        return std::unexpected(std::format("function '{}': call to {} function '{}{}'", fn.name,
                                           m.has_function_named(ci.callee) ? "unknown or ambiguous" : "unknown",
                                           ci.callee, ci.sig));
    } else {
      ci.callee_index = names.class_(ci.callee);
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
    mr.class_index = names.class_(mr.cls);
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
    gr.global_index = names.global(gr.name);
    if (gr.global_index == kUnresolved)
      return std::unexpected(std::format("function '{}': unknown global '{}'", fn.name, gr.name));
  }
  for (const ExceptionHandler& h : fn.handlers) {
    if (names.class_(h.catch_class) == kUnresolved)
      return std::unexpected(std::format("function '{}': catch of unknown class '{}'", fn.name, h.catch_class));
  }
  assign_call_colors(m, fn);
  return {};
}

std::expected<void, std::string> link_module(Module& m) {
  const LinkNames names(m);
  auto fidx = [&](std::string_view ref) { return names.function(ref); };
  auto cidx = [&](std::string_view n) { return names.class_(n); };
  for (GlobalInfo& g : m.globals) {
    if (!g.init.empty() && fidx(g.init) == kUnresolved)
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
    c.immortal_init_index = kUnresolved;
    if (!c.immortal_init.empty()) {
      c.immortal_init_index = fidx(c.immortal_init);
      if (c.immortal_init_index == kUnresolved)
        return std::unexpected(std::format("class '{}': unknown initializer function '{}'", c.name, c.immortal_init));
    }
    for (const std::string& si : c.super_interfaces)
      if (cidx(si) == kUnresolved)
        return std::unexpected(std::format("interface '{}': unknown super-interface '{}'", c.name, si));
    for (IfaceImplInfo& ii : c.iface_impls) {
      ii.iface_index = cidx(ii.iface);
      if (ii.iface_index == kUnresolved)
        return std::unexpected(std::format("class '{}': unknown interface '{}'", c.name, ii.iface));
    }
  }
  if (auto r = link_boxes(m); !r) return r;
  if (auto r = link_dispatch(m); !r) return r;
  for (Function& fn : m.functions)
    if (auto r = link_function(m, names, fn); !r) return r;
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
  const FunctionRefs fns(m);
  auto fidx = [&](std::string_view ref) { return fns.index_of(ref); };
  // The functions named by declarations and interface entries.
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
    for (IfaceImplInfo& ii : c.iface_impls)
      for (IfaceEntryInfo& e : ii.entries)
        if (auto r = resolve(e.impl, e.impl_index, std::format("interface '{}' entry '{}'", ii.iface, e.name)); !r)
          return r;
  }

  auto by_name_sig = [](const VMethodInfo& a, const VMethodInfo& b) {
    if (a.name != b.name) return a.name < b.name;
    return a.sig() < b.sig();
  };
  // Appends the declarations of interface `c` (index `owner`), sorted, to its table as its slots.
  auto add_declared = [&](std::size_t owner, ClassInfo& c) -> std::expected<void, std::string> {
    std::vector<VMethodInfo> sorted = c.vdecls;
    std::ranges::stable_sort(sorted, by_name_sig);
    for (VMethodInfo& vm : sorted) {
      vm.decl_class = static_cast<uint32_t>(owner);
      vm.decl_sig = vm.sig();
      // Equal open signatures of different interfaces are not one: `#0` names each interface's own parameter.
      for (const VMethodInfo& have : c.vtable)
        if (have.name == vm.name && have.sig() == vm.decl_sig)
          return fail(owner, std::format("interface '{}' declares method '{}{}' twice", c.name, vm.name, vm.decl_sig));
      c.vtable.push_back(std::move(vm));
    }
    return {};
  };

  // Interface slots depend on nothing else; a class has none (the verifier rejects a class that declares methods).
  for (std::size_t i = 0; i < m.classes.size(); ++i) {
    ClassInfo& c = m.classes[i];
    c.vtable.clear();
    if (c.is_interface)
      if (auto r = add_declared(i, c); !r) return r;
  }

  // The interface slots each class implements: an explicit entry, else the interface's own default method.
  for (std::size_t i = 0; i < m.classes.size(); ++i) {
    ClassInfo& c = m.classes[i];
    if (c.is_interface) continue;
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
          return fail(i, std::format("class '{}': interface '{}' declares no method '{}{}'", c.name, ii.iface, e.name, e.sig));
        if (explicit_[e.slot])
          return fail(i, std::format("class '{}': '{}.{}{}' is implemented twice", c.name, ii.iface, e.name, e.sig));
        explicit_[e.slot] = true;
        ii.impls[e.slot] = e.impl;
        ii.impl_indices[e.slot] = e.impl_index;
      }
      for (std::size_t k = 0; k < n; ++k) {
        if (explicit_[k]) continue;
        ii.impls[k] = iface.vtable[k].impl;
        ii.impl_indices[k] = iface.vtable[k].impl_index;
      }
    }
  }
  color_selectors(m);
  return {};
}

}  // namespace kit
