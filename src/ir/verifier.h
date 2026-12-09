#pragma once

#include <string>
#include <vector>

#include "ir/ir.h"

namespace kit {

// Checks that a module is well-formed and well-typed. Returns all problems
// found (empty = valid). The interpreter (and later the JITs) assume
// verified input.
//
// Checks: unique function / register / label names; registers are non-void;
// every block is non-empty and ends in exactly one terminator; operand
// registers exist and have the types the opcode requires; immediates only
// where allowed; branch targets exist; `br` condition is bool; calls are
// resolved and match the callee's arity, parameter types and return type;
// `ret` matches the function's return type.
std::vector<std::string> verify(const Module& m);

}  // namespace kit
