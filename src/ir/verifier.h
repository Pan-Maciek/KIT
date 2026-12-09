#pragma once

#include <string>
#include <vector>

#include "ir/ir.h"

namespace kit {

// Checks that a module is well-formed and well-typed. Returns all problems
// found (empty = valid). The interpreter (and later the JITs) assume
// verified input.
//
// Checks: unique class / field / function / register / label names; registers
// are not void or u8; ref types name existing classes; class / field operands
// resolve and match the opcode's storage type; exact ref types (see
// is_assignable in type.h); string literals are valid UTF-8;
// every block is non-empty and ends in exactly one terminator; operand
// registers exist and have the types the opcode requires; immediates only
// where allowed; branch targets exist; `br` condition is bool; calls are
// resolved and match the callee's arity, parameter types and return type;
// `ret` matches the function's return type.
std::vector<std::string> verify(const Module& m);

}  // namespace kit
