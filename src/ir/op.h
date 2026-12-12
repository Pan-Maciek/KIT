#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "ir/type.h"

namespace kit {

// Operand layout of an opcode. See ops.def for the textual form of each.
enum class Shape : uint8_t {
  Const, Mov, Unary, Binary, Store, Call, Jmp, Br, Switch, Ret, Trap,
  ConstStr, New, FieldLoad, FieldStore, GlobalLoad, GlobalStore, TypeOp, Effect,
  ClosureNew, ClosureCap, ClosureCall,
};

// An operation independent of the type it works on (ops.def). Add..Neg and
// Eq..Ge are contiguous.
enum class Family : uint8_t {
  None,
  Add, Sub, Mul, Div, Rem, And, Or, Xor, Shl, Shr, Ushr, Neg,
  Eq, Ne, Lt, Le, Gt, Ge,
  Convert, Print, Hash,
  FieldLoad, FieldStore, ArrayNew, ArrayLoad, ArrayStore, GlobalLoad, GlobalStore,
};

constexpr bool is_arithmetic(Family f) { return f >= Family::Add && f <= Family::Neg; }
constexpr bool is_compare(Family f) { return f >= Family::Eq && f <= Family::Ge; }

enum class Op : uint8_t {
#define OP(name, text, family, type, shape, res, a, b, c) name,
#include "ir/ops.def"
#undef OP
};

inline constexpr std::size_t kNumOps = 0
#define OP(name, text, family, type, shape, res, a, b, c) +1
#include "ir/ops.def"
#undef OP
    ;

struct OpInfo {
  std::string_view name;
  Family family;
  TypeKind type;  // what `family` works on (Void: Family::None)
  Shape shape;
  TypeKind result;  // type written to dst (Void: none or context-dependent)
  TypeKind a, b, c; // operand types (Void: unused or context-dependent)
};

const OpInfo& op_info(Op op);
inline std::string_view op_name(Op op) { return op_info(op).name; }
inline Family op_family(Op op) { return op_info(op).family; }
std::optional<Op> op_from_name(std::string_view name);

inline bool is_terminator(Op op) {
  Shape s = op_info(op).shape;
  return s == Shape::Jmp || s == Shape::Br || s == Shape::Switch || s == Shape::Ret || s == Shape::Trap;
}

// For field.load/store.T, array.new/load/store.T: the storage kind T
// (I8, U8, I16, U16, I32, I64, F64, Bool or Ref; Param for the `.t` forms). Void for every other opcode.
TypeKind storage_kind(Op op);

inline bool is_array_new(Op op) { return op_family(op) == Family::ArrayNew; }
inline bool is_array_load(Op op) { return op_family(op) == Family::ArrayLoad; }
inline bool is_array_store(Op op) { return op_family(op) == Family::ArrayStore; }
// The width-neutral `.t` ops (storage_kind() == TypeKind::Param).
inline bool is_t_op(Op op) {
  return op == Op::FieldLoadT || op == Op::FieldStoreT || op == Op::ArrayNewT || op == Op::ArrayLoadT ||
         op == Op::ArrayStoreT;
}
// The concrete form of a `.t` op for a storage type of kind `k`.
Op concrete_t_op(Op op, TypeKind k);
// Vm-internal opcodes (quickened forms): never valid in IR text,
// images or verified modules.
inline bool is_internal_op(Op op) {
  return op == Op::EqVirt || op == Op::HashVirt || op == Op::EqF64Same;
}
// Opcodes that may allocate on the GC heap (and therefore trigger a collection).
inline bool may_allocate(Op op) { return op == Op::New || is_array_new(op) || op == Op::ClosureNew; }

}  // namespace kit
