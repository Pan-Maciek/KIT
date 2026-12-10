#include "ir/ir.h"

#include <format>

namespace kit {

uint32_t ClassInfo::field_index(std::string_view field) const {
  for (std::size_t i = 0; i < fields.size(); ++i)
    if (fields[i].name == field) return static_cast<uint32_t>(i);
  return kUnresolved;
}

uint32_t ClassInfo::vmethod_index(std::string_view name) const {
  for (std::size_t i = 0; i < vtable.size(); ++i)
    if (vtable[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
}

std::vector<Type> ClassInfo::param_types() const {
  std::vector<Type> out;
  out.reserve(type_params.size());
  for (std::size_t i = 0; i < type_params.size(); ++i)
    out.push_back(Type::param(type_params[i].name, static_cast<uint32_t>(i)));
  return out;
}

Type ClassInfo::self_type() const { return Type::ref_class(name, param_types()).non_null(); }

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

uint32_t Module::index_of(std::string_view name) const {
  for (std::size_t i = 0; i < functions.size(); ++i)
    if (functions[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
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

const GlobalInfo* Module::find_global(std::string_view name) const {
  uint32_t i = global_index(name);
  return i == kUnresolved ? nullptr : &globals[i];
}

uint32_t Module::global_index(std::string_view name) const {
  for (std::size_t i = 0; i < globals.size(); ++i)
    if (globals[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
}

std::expected<void, std::string> Module::link() {
  for (GlobalInfo& g : globals) {
    g.init_index = kUnresolved;
    if (g.init.empty()) continue;
    g.init_index = index_of(g.init);
    if (g.init_index == kUnresolved)
      return std::unexpected(std::format("global '{}': unknown initializer function '{}'", g.name, g.init));
  }
  for (ClassInfo& c : classes) {
    c.parent_index = kUnresolved;
    if (!c.parent.empty()) {
      c.parent_index = class_index(c.parent);
      if (c.parent_index == kUnresolved)
        return std::unexpected(std::format("class '{}': unknown parent class '{}'", c.name, c.parent));
    }
    c.super_interface_indices.assign(c.super_interfaces.size(), kUnresolved);
    for (std::size_t i = 0; i < c.super_interfaces.size(); ++i) {
      c.super_interface_indices[i] = class_index(c.super_interfaces[i]);
      if (c.super_interface_indices[i] == kUnresolved)
        return std::unexpected(
            std::format("interface '{}': unknown super-interface '{}'", c.name, c.super_interfaces[i]));
    }
    for (VMethodInfo& vm : c.vtable) {
      vm.impl_index = kUnresolved;
      if (!vm.impl.empty()) {
        vm.impl_index = index_of(vm.impl);
        if (vm.impl_index == kUnresolved)
          return std::unexpected(
              std::format("class '{}': vmethod '{}' references unknown function '{}'", c.name, vm.name, vm.impl));
      }
    }
    for (IfaceImplInfo& ii : c.iface_impls) {
      ii.iface_index = class_index(ii.iface);
      if (ii.iface_index == kUnresolved)
        return std::unexpected(std::format("class '{}': unknown interface '{}'", c.name, ii.iface));
      ii.impl_indices.assign(ii.impls.size(), kUnresolved);
      for (std::size_t i = 0; i < ii.impls.size(); ++i) {
        if (ii.impls[i].empty()) continue;
        ii.impl_indices[i] = index_of(ii.impls[i]);
        if (ii.impl_indices[i] == kUnresolved)
          return std::unexpected(std::format("class '{}': interface '{}' references unknown function '{}'", c.name,
                                             ii.iface, ii.impls[i]));
      }
    }
    for (auto [name, index] : {std::pair{&c.equals_fn, &c.equals_fn_index}, std::pair{&c.hash_fn, &c.hash_fn_index}}) {
      *index = kUnresolved;
      if (name->empty()) continue;
      *index = index_of(*name);
      if (*index == kUnresolved)
        return std::unexpected(std::format("class '{}': hook references unknown function '{}'", c.name, *name));
    }
  }
  for (Function& fn : functions) {
    for (CallInfo& ci : fn.calls) {
      ci.slot_index = kUnresolved;
      if (ci.callee.empty() && ci.method.empty()) continue;  // closure.call has no static callee
      if (ci.method.empty()) {
        ci.callee_index = index_of(ci.callee);
        if (ci.callee_index == kUnresolved)
          return std::unexpected(
              std::format("function '{}': call to unknown function '{}'", fn.name, ci.callee));
      } else {
        ci.callee_index = class_index(ci.callee);
        if (ci.callee_index == kUnresolved)
          return std::unexpected(
              std::format("function '{}': virtual call on unknown type '{}'", fn.name, ci.callee));
        ci.slot_index = classes[ci.callee_index].vmethod_index(ci.method);
        if (ci.slot_index == kUnresolved)
          return std::unexpected(
              std::format("function '{}': type '{}' has no virtual method '{}'", fn.name, ci.callee, ci.method));
      }
    }
    for (MemberRef& mr : fn.members) {
      mr.class_index = class_index(mr.cls);
      mr.field_index = kUnresolved;
      if (mr.class_index == kUnresolved)
        return std::unexpected(std::format("function '{}': unknown class '{}'", fn.name, mr.cls));
      if (mr.field.empty()) continue;
      mr.field_index = classes[mr.class_index].field_index(mr.field);
      if (mr.field_index == kUnresolved)
        return std::unexpected(
            std::format("function '{}': class '{}' has no field '{}'", fn.name, mr.cls, mr.field));
    }
    for (GlobalRef& gr : fn.globals) {
      gr.global_index = global_index(gr.name);
      if (gr.global_index == kUnresolved)
        return std::unexpected(std::format("function '{}': unknown global '{}'", fn.name, gr.name));
    }
  }
  return {};
}

}  // namespace kit
