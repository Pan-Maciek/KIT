#include "ir/ir.h"

#include <format>

namespace kit {

uint32_t ClassInfo::field_index(std::string_view field) const {
  for (std::size_t i = 0; i < fields.size(); ++i)
    if (fields[i].name == field) return static_cast<uint32_t>(i);
  return kUnresolved;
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
  for (Function& fn : functions) {
    for (CallInfo& ci : fn.calls) {
      ci.callee_index = index_of(ci.callee);
      if (ci.callee_index == kUnresolved)
        return std::unexpected(
            std::format("function '{}': call to unknown function '{}'", fn.name, ci.callee));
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
