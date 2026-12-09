#pragma once

#include <optional>

#include "front/diag.h"
#include "front/sema.h"
#include "ir/ir.h"

namespace kit::front {

// Lowers a checked Program (check_program returned true) to a linked IR
// module, one IR function per source function, in declaration order.
// Returns nullopt (after reporting) only if a function exceeds IR limits.
std::optional<Module> lower_program(const Program& program, Diagnostics& diags);

// IR type of a source type: Int -> i32, Long -> i64, Double -> f64,
// Boolean -> bool; Unit and Nothing -> void (no value).
kit::Type ir_type(const Type* t);

}  // namespace kit::front
