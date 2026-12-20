#pragma once

#include <span>
#include <string>
#include <string_view>

#include "ir/ir.h"

namespace kit {

// Display positional references in a type or signature using declaration names.
std::string name_sig_params(std::string_view sig, std::span<const TypeParam> scope);

// One instruction without indentation or newline. Robust against invalid
// operands (prints `%?N` / `?N`) so the verifier and JIT logs can use it.
std::string print_instr(const Function& fn, const Instr& in);
// The `-> ok, err(%e) -> err_bb` suffix of a `.try` call, "" for every other instruction.
std::string error_edges_text(const Function& fn, const Instr& in);
// Canonical spelling of an f64 literal (shortest round-trip, always has a
// '.', 'e', "inf" or "nan" in it).
std::string format_f64(double d);

}  // namespace kit
