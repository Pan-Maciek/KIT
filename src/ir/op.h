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
  ClosureNew, ClosureCap, ClosureCall, RefStore,
};

// An operation independent of the type it works on (ops.def). Add..Neg and
// Eq..Ge are contiguous.
enum class Family : uint8_t {
  None,
  Add, Sub, Mul, Div, Rem, And, Or, Xor, Shl, Shr, Ushr, Neg,
  Eq, Ne, Lt, Le, Gt, Ge,
  Convert, Print, Hash,
  FieldLoad, FieldStore, ArrayNew, ArrayLoad, ArrayStore, GlobalLoad, GlobalStore, RefLoad, RefStore,
};

constexpr bool is_arithmetic(Family f) { return f >= Family::Add && f <= Family::Neg; }
constexpr bool is_compare(Family f) { return f >= Family::Eq && f <= Family::Ge; }

// One base opcode per operation. A parameterized base (arithmetic,
// comparison, memory access, print, hash) is spelled per type: the exact
// spelling is (op, Instr::mod), see ops.def and docs/internals/ir.md (In-memory encoding).
enum class Op : uint8_t {
#define OPCODE(name) name,
#define SPELLING(base, text, family, type, shape, res, a, b, c)
#include "ir/ops.def"
#undef OPCODE
#undef SPELLING
};

inline constexpr std::size_t kNumOps = 0
#define OPCODE(name) +1
#define SPELLING(base, text, family, type, shape, res, a, b, c)
#include "ir/ops.def"
#undef OPCODE
#undef SPELLING
    ;

// A base opcode is one byte, and the compact image stream uses bit 7 as "a
// modifier byte follows" (docs/internals/image.md), so bases must stay below 128.
static_assert(kNumOps < 128, "too many base opcodes for the one-byte opcode encoding");

struct Instr;  // ir.h

struct OpInfo {
  std::string_view name;
  Family family;
  TypeKind type;  // what `family` works on (Void: Family::None)
  Shape shape;
  TypeKind result;  // type written to dst (Void: none or context-dependent)
  TypeKind a, b, c; // operand types (Void: unused or context-dependent)
};

// The base opcode's metadata: family and shape. `name` is the first spelling's
// name and the type columns are Void; use op_info(Instr) for an exact spelling.
const OpInfo& op_info(Op op);
// The exact spelling named by (in.op, in.mod). For an invalid modifier this
// falls back to the base metadata (the verifier and image loader reject those).
const OpInfo& op_info(const Instr& in);
inline std::string_view op_name(const Instr& in) { return op_info(in).name; }
inline Family op_family(Op op) { return op_info(op).family; }

// A text mnemonic decoded to its base opcode and the `Instr::mod` value it
// spells (Void for an unparameterized opcode).
struct OpDecoded {
  Op op{};
  TypeKind mod = TypeKind::Void;
};
std::optional<OpDecoded> op_from_name(std::string_view name);

// True when `mod` is the modifier of a spelling of `op` (Void for an
// unparameterized opcode).
bool op_mod_valid(Op op, TypeKind mod);

// A call of a fallible function: a terminator with an ok edge and an error edge (CallInfo::ok_block / err_block).
inline bool is_try_call(Op op) {
  return op == Op::CallTry || op == Op::CallIfaceTry || op == Op::ClosureCallTry;
}
// What a `.try` call calls, as the plain opcode (call.iface.try -> call.iface); any other opcode is returned as is.
inline Op plain_call(Op op) {
  switch (op) {
    case Op::CallTry: return Op::Call;
    case Op::CallIfaceTry: return Op::CallIface;
    case Op::ClosureCallTry: return Op::ClosureCall;
    default: return op;
  }
}

inline bool is_terminator(Op op) {
  Shape s = op_info(op).shape;
  return s == Shape::Jmp || s == Shape::Br || s == Shape::Switch || s == Shape::Ret || s == Shape::Trap ||
         is_try_call(op);
}

// For field.load/store, array.new/load/store and global.load/store: the storage
// kind (I8, U8, I16, U16, I32, I64, F64, Bool or Ref; Param for the `.t`
// forms), i.e. `Instr::mod`. Void for every other opcode.
TypeKind storage_kind(const Instr& in);

inline bool is_array_new(Op op) { return op_family(op) == Family::ArrayNew; }
inline bool is_array_load(Op op) { return op_family(op) == Family::ArrayLoad; }
inline bool is_array_store(Op op) { return op_family(op) == Family::ArrayStore; }
// The same loads and stores on an inline array field (`field.array.load.*`): they share Family::ArrayLoad/ArrayStore,
// but read the length and the elements at the class's `inline_len_off` and `base_size`, not at an array's 8 and 16.
inline bool is_field_array_op(Op op) { return op == Op::FieldArrayLoad || op == Op::FieldArrayStore || op == Op::FieldArrayLen; }
// The width-neutral `.t` ops (storage_kind() == TypeKind::Param).
bool is_t_op(const Instr& in);
// Vm-internal opcodes (quickened forms): never valid in IR text,
// images or verified modules.
inline bool is_internal_op(Op op) {
  return op == Op::EqVirt || op == Op::HashVirt || op == Op::EqF64Same || op == Op::EqStruct || op == Op::HashStruct ||
         op == Op::RetiredCallVirt || op == Op::RetiredCallVirtTry;
}
// Opcodes that may allocate on the GC heap (and therefore trigger a collection).
inline bool may_allocate(Op op) {
  return op == Op::New || op == Op::NewInline || is_array_new(op) || op == Op::ClosureNew;
}

}  // namespace kit
