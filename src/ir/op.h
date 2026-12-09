#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "ir/type.h"

namespace kit {

// Operand layout of an opcode. See ops.def for the textual form of each.
enum class Shape : uint8_t { Const, Mov, Unary, Binary, Store, Call, Jmp, Br, Ret };

enum class Op : uint8_t {
#define OP(name, text, shape, res, a, b, c) name,
#include "ir/ops.def"
#undef OP
};

inline constexpr std::size_t kNumOps = 0
#define OP(name, text, shape, res, a, b, c) +1
#include "ir/ops.def"
#undef OP
    ;

struct OpInfo {
  std::string_view name;
  Shape shape;
  TypeKind result;  // type written to dst (Void: none or context-dependent)
  TypeKind a, b, c; // operand types (Void: unused or context-dependent)
};

const OpInfo& op_info(Op op);
inline std::string_view op_name(Op op) { return op_info(op).name; }
std::optional<Op> op_from_name(std::string_view name);

inline bool is_terminator(Op op) {
  Shape s = op_info(op).shape;
  return s == Shape::Jmp || s == Shape::Br || s == Shape::Ret;
}

// Ops that are specified but not executable by the current interpreter.
inline bool is_array_op(Op op) {
  return op == Op::ArrayNewI32 || op == Op::ArrayLen || op == Op::ArrayLoadI32 ||
         op == Op::ArrayStoreI32;
}

}  // namespace kit
