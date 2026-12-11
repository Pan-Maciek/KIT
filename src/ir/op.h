#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "ir/type.h"

namespace kit {

// Operand layout of an opcode. See ops.def for the textual form of each.
enum class Shape : uint8_t {
  Const, Mov, Unary, Binary, Store, Call, Jmp, Br, Ret,
  ConstStr, New, FieldLoad, FieldStore, GlobalLoad, GlobalStore, TypeOp, Effect,
  ClosureNew, ClosureCap, ClosureCall,
};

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

// For field.load/store.T, array.new/load/store.T: the storage kind T
// (I32, I64, F64, Bool, U8 or Ref; Param for the `.t` forms). Void for every other opcode.
TypeKind storage_kind(Op op);

inline bool is_array_new(Op op) { return op >= Op::ArrayNewI32 && op <= Op::ArrayNewT; }
inline bool is_array_load(Op op) { return op >= Op::ArrayLoadI32 && op <= Op::ArrayLoadT; }
inline bool is_array_store(Op op) { return op >= Op::ArrayStoreI32 && op <= Op::ArrayStoreT; }
// The width-neutral `.t` ops (storage_kind() == TypeKind::Param).
inline bool is_t_op(Op op) {
  return op == Op::FieldLoadT || op == Op::FieldStoreT || op == Op::ArrayNewT || op == Op::ArrayLoadT ||
         op == Op::ArrayStoreT;
}
// The concrete form of a `.t` op for storage kind `k` (I32 I64 F64 Bool Ref).
Op concrete_t_op(Op op, TypeKind k);
// Interpreter-internal opcodes (quickened forms): never valid in IR text,
// images or verified modules.
inline bool is_internal_op(Op op) {
  return op == Op::EqHook || op == Op::HashHook || op == Op::EqVirt || op == Op::HashVirt || op == Op::EqF64Same;
}
// Opcodes that may allocate on the GC heap (and therefore trigger a collection).
inline bool may_allocate(Op op) { return op == Op::New || is_array_new(op) || op == Op::ClosureNew; }

}  // namespace kit
