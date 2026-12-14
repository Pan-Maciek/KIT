#include "ir/ir.h"

#include <algorithm>
#include <format>
#include <unordered_map>
#include <unordered_set>

namespace kit {

namespace {

// Checks the references between modules of a linked program.
class ModuleCheck {
 public:
  explicit ModuleCheck(const Module& m) : m_(m) {
    for (const ModuleDef& d : m.modules) {
      defs_.emplace(d.name, &d);
      if (d.implicit) implicit_ = d.name;
    }
  }

  std::expected<void, std::string> run() {
    for (const ModuleDef& d : m_.modules)
      for (const std::string& dep : d.dependencies)
        if (!defs_.contains(dep))
          return std::unexpected(std::format("module '{}' depends on missing module '{}'", d.name, dep));
    for (const Function& fn : m_.functions) function(fn);
    for (const ClassInfo& c : m_.classes) {
      // Method tables name inherited implementations, whatever their visibility: only supertypes are uses.
      if (c.parent_index != kUnresolved) use_class(c.name, c.parent_index);
      for (uint32_t i : c.super_interface_indices) use_class(c.name, i);
      for (const IfaceImplInfo& ii : c.iface_impls) use_class(c.name, ii.iface_index);
    }
    if (!error_.empty()) return std::unexpected(error_);
    return {};
  }

 private:
  void function(const Function& fn) {
    for (const CallInfo& ci : fn.calls) {
      if (ci.callee.empty() && ci.method.empty()) continue;
      if (ci.method.empty()) {
        const Function& to = m_.functions[ci.callee_index];
        use(fn.name, fn.meta, to.name, to.meta);
      } else {
        const ClassInfo& c = m_.classes[ci.callee_index];
        use(fn.name, fn.meta, c.name, c.meta);
        use(fn.name, fn.meta, c.name, c.vtable[ci.slot_index].meta, ci.method);
      }
    }
    for (const MemberRef& mr : fn.members) {
      if (mr.struct_index != kUnresolved) {
        const StructInfo& st = m_.structs[mr.struct_index];
        use(fn.name, fn.meta, st.name, st.meta);
        if (mr.field_index != kUnresolved) use(fn.name, fn.meta, st.name, st.fields[mr.field_index].meta, mr.field);
      } else {
        const ClassInfo& c = m_.classes[mr.class_index];
        use(fn.name, fn.meta, c.name, c.meta);
        if (mr.field_index != kUnresolved) use(fn.name, fn.meta, c.name, c.fields[mr.field_index].meta, mr.field);
      }
    }
    for (const GlobalRef& gr : fn.globals) {
      const GlobalInfo& g = m_.globals[gr.global_index];
      use(fn.name, fn.meta, g.name, g.meta);
    }
  }

  void use_class(const std::string& from, uint32_t index) {
    const ClassInfo& to = m_.classes[index];
    use(from, DeclMeta{}, to.name, to.meta);
  }

  // The module a name belongs to; empty if it declares none. The built-in types `Any` and `String` are std's but
  // carry no prefix.
  std::string_view module_of(std::string_view name) const {
    std::string_view type = name.substr(0, name.find("::"));
    if (type == "Any" || type == "String") return "std";
    if (name.empty() || name[0] != '[') return implicit_;
    std::size_t close = name.find(']');
    return close == std::string_view::npos ? std::string_view() : name.substr(1, close - 1);
  }

  bool depends(const ModuleDef& from, std::string_view to) {
    // std is every module's dependency; a type may arrive through a dependency of a dependency.
    if (from.implicit || to == "std") return true;
    std::vector<const ModuleDef*> queue = {&from};
    std::unordered_set<std::string_view> seen;
    while (!queue.empty()) {
      const ModuleDef* d = queue.back();
      queue.pop_back();
      for (const std::string& dep : d->dependencies) {
        if (dep == to) return true;
        if (seen.insert(dep).second) queue.push_back(defs_.at(dep));
      }
    }
    return false;
  }

  void use(std::string_view from, const DeclMeta& from_meta, std::string_view to, const DeclMeta& to_meta,
           std::string_view member = {}) {
    if (!error_.empty()) return;
    // A tuple shape belongs to every module.
    if (to_meta.generated == GeneratedKind::TupleShape || from_meta.generated == GeneratedKind::TupleShape) return;
    std::string_view a = module_of(from), b = module_of(to);
    if (a == b || !defs_.contains(a) || !defs_.contains(b)) return;
    auto shown = [&] { return member.empty() ? std::string(to) : std::format("{}::{}", to, member); };
    if (to_meta.visibility != Visibility::Public) {
      error_ = std::format("'{}' uses '{}', which is {} to module '{}'", from, shown(),
                           to_meta.visibility == Visibility::Internal ? "internal" : "private", b);
      if (!to_meta.provenance.empty()) error_ += std::format(" (file '{}')", to_meta.provenance);
    } else if (!depends(*defs_.at(a), b)) {
      error_ = std::format("'{}' uses '{}', but module '{}' does not depend on module '{}'", from, shown(), a, b);
    }
  }

  const Module& m_;
  std::unordered_map<std::string_view, const ModuleDef*> defs_;
  std::string_view implicit_;
  std::string error_;
};

}  // namespace

std::expected<Module, std::string> link_modules(std::vector<Module> parts) {
  Module out;
  std::unordered_set<std::string> fns, cls, gls, sts, mods;
  // The hidden classes of tuple shapes belong to no module: every part that
  // uses one defines it (and its methods), and one copy is kept.
  auto shared = [](const DeclMeta& meta) { return meta.generated == GeneratedKind::TupleShape; };
  for (Module& part : parts) {
    for (ModuleDef& d : part.modules) {
      if (!mods.insert(d.name).second) return std::unexpected(std::format("duplicate module '{}'", d.name));
      out.modules.push_back(std::move(d));
    }
    if (!part.entry.empty()) {
      if (!out.entry.empty() && out.entry != part.entry)
        return std::unexpected(std::format("two entry functions, '{}' and '{}'", out.entry, part.entry));
      out.entry = part.entry;
    }
    for (GlobalInfo& g : part.globals) {
      if (!gls.insert(g.name).second) return std::unexpected(std::format("duplicate global '{}'", g.name));
      out.globals.push_back(std::move(g));
    }
    for (StructInfo& st : part.structs) {
      if (!sts.insert(st.name).second) return std::unexpected(std::format("duplicate struct '{}'", st.name));
      out.structs.push_back(std::move(st));
    }
    for (ClassInfo& c : part.classes) {
      if (!cls.insert(c.name).second) {
        auto other = std::ranges::find(out.classes, c.name, &ClassInfo::name);
        if (shared(c.meta) && other != out.classes.end() && *other == c) continue;
        return std::unexpected(std::format("duplicate class '{}'", c.name));
      }
      out.classes.push_back(std::move(c));
    }
    for (Function& f : part.functions) {
      if (!fns.insert(f.name + f.sig()).second) {
        // Several modules may declare the same native function.
        const Function* other = out.find(f.name + f.sig());
        auto sig = [](const Function& g) {
          std::vector<Type> params;
          for (uint32_t i = 0; i < g.num_params; ++i) params.push_back(g.regs[i].type);
          return std::pair{g.ret, params};
        };
        if (other && f.is_extern && other->is_extern && f.binding() == other->binding() && sig(f) == sig(*other))
          continue;
        if (other && shared(f.meta) && *other == f) continue;
        return std::unexpected(std::format("duplicate function '{}' with signature {}", f.name, f.sig()));
      }
      out.functions.push_back(std::move(f));
    }
  }
  if (auto r = out.link(); !r) return std::unexpected(r.error());
  if (auto r = ModuleCheck(out).run(); !r) return std::unexpected(r.error());
  if (!out.entry.empty() && out.index_of(out.entry) == kUnresolved)
    return std::unexpected(std::format("unknown entry function '{}'", out.entry));
  return out;
}

}  // namespace kit
