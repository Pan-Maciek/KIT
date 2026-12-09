#include "ir/ir.h"

#include <format>

namespace kit {

const Function* Module::find(std::string_view name) const {
  uint32_t i = index_of(name);
  return i == kUnresolved ? nullptr : &functions[i];
}

uint32_t Module::index_of(std::string_view name) const {
  for (std::size_t i = 0; i < functions.size(); ++i)
    if (functions[i].name == name) return static_cast<uint32_t>(i);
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
  }
  return {};
}

}  // namespace kit
