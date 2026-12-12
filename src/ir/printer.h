#pragma once

#include <string>

#include "ir/ir.h"

namespace kit {

// Canonical text form. print -> parse -> print is the identity.
// Classes are printed first (in order), then functions.
std::string print_module(const Module& m);
std::string print_function(const Function& fn);
std::string print_class(const ClassInfo& c);
std::string print_struct(const StructInfo& st);
// One instruction without indentation or newline. Robust against invalid
// operands (prints `%?N` / `?N`) so the verifier can use it for messages.
std::string print_instr(const Function& fn, const Instr& in);
// Canonical spelling of an f64 literal (shortest round-trip, always has a
// '.', 'e', "inf" or "nan" in it).
std::string format_f64(double d);

}  // namespace kit
