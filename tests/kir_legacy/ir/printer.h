#pragma once

#include "../../src/ir/printer.h"

#include <string>

#include "ir/ir.h"

namespace kit {

std::string print_function(const Function& fn);
std::string print_class(const ClassInfo& c);
std::string print_struct(const StructInfo& st);
std::string print_module(const Module& m);

}  // namespace kit
