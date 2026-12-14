#pragma once

#include "../../src/ir/ir.h"

namespace kit {

// Merges separately compiled module parts into one module and links it. A
// part refers to other parts' functions, classes and globals by name only
// (it is not linked on its own). Rejects a name defined twice, two different
// entry functions, a module given twice or a missing dependency, and a
// reference to another module's declaration that is not public or whose module
// is not a (transitive) dependency. The result is linked but not verified:
// verify() checks the types the parts expect of each other.
std::expected<Module, std::string> link_modules(std::vector<Module> parts);

}  // namespace kit
