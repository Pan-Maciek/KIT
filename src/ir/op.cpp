#include "ir/op.h"

#include <array>
#include <string>
#include <unordered_map>

namespace kit {

namespace {

using enum TypeKind;

constexpr std::array<OpInfo, kNumOps> kOpTable = {{
#define OP(name, text, shape, res, a, b, c) {text, Shape::shape, res, a, b, c},
#include "ir/ops.def"
#undef OP
}};

}  // namespace

const OpInfo& op_info(Op op) { return kOpTable[static_cast<std::size_t>(op)]; }

std::optional<Op> op_from_name(std::string_view name) {
  static const std::unordered_map<std::string_view, Op> map = [] {
    std::unordered_map<std::string_view, Op> m;
    for (std::size_t i = 0; i < kNumOps; ++i) m.emplace(kOpTable[i].name, static_cast<Op>(i));
    return m;
  }();
  auto it = map.find(name);
  if (it == map.end()) return std::nullopt;
  return it->second;
}

TypeKind storage_kind(Op op) {
  switch (op) {
    case Op::FieldLoadI32: case Op::FieldStoreI32: case Op::ArrayNewI32:
    case Op::ArrayLoadI32: case Op::ArrayStoreI32: case Op::GlobalLoadI32:
    case Op::GlobalStoreI32: return I32;
    case Op::FieldLoadI64: case Op::FieldStoreI64: case Op::ArrayNewI64:
    case Op::ArrayLoadI64: case Op::ArrayStoreI64: case Op::GlobalLoadI64:
    case Op::GlobalStoreI64: return I64;
    case Op::FieldLoadF64: case Op::FieldStoreF64: case Op::ArrayNewF64:
    case Op::ArrayLoadF64: case Op::ArrayStoreF64: case Op::GlobalLoadF64:
    case Op::GlobalStoreF64: return F64;
    case Op::FieldLoadBool: case Op::FieldStoreBool: case Op::ArrayNewBool:
    case Op::ArrayLoadBool: case Op::ArrayStoreBool: case Op::GlobalLoadBool:
    case Op::GlobalStoreBool: return Bool;
    case Op::FieldLoadU8: case Op::FieldStoreU8: case Op::ArrayNewU8:
    case Op::ArrayLoadU8: case Op::ArrayStoreU8: case Op::GlobalLoadU8:
    case Op::GlobalStoreU8: return U8;
    case Op::FieldLoadI8: case Op::FieldStoreI8: case Op::ArrayNewI8:
    case Op::ArrayLoadI8: case Op::ArrayStoreI8: case Op::GlobalLoadI8:
    case Op::GlobalStoreI8: return I8;
    case Op::FieldLoadI16: case Op::FieldStoreI16: case Op::ArrayNewI16:
    case Op::ArrayLoadI16: case Op::ArrayStoreI16: case Op::GlobalLoadI16:
    case Op::GlobalStoreI16: return I16;
    case Op::FieldLoadU16: case Op::FieldStoreU16: case Op::ArrayNewU16:
    case Op::ArrayLoadU16: case Op::ArrayStoreU16: case Op::GlobalLoadU16:
    case Op::GlobalStoreU16: return U16;
    case Op::FieldLoadRef: case Op::FieldStoreRef: case Op::ArrayNewRef:
    case Op::ArrayLoadRef: case Op::ArrayStoreRef: case Op::GlobalLoadRef:
    case Op::GlobalStoreRef: return Ref;
    case Op::FieldLoadT: case Op::FieldStoreT: case Op::ArrayNewT:
    case Op::ArrayLoadT: case Op::ArrayStoreT: return Param;
    default: return Void;
  }
}

Op concrete_t_op(Op op, TypeKind k) {
  auto pick = [&](std::string_view prefix) {
    std::string name(prefix);
    name += k == Param || k == Void ? "ref" : type_kind_name(access_kind(k));
    return *op_from_name(name);
  };
  switch (op) {
    case Op::FieldLoadT: return pick("field.load.");
    case Op::FieldStoreT: return pick("field.store.");
    case Op::ArrayNewT: return pick("array.new.");
    case Op::ArrayLoadT: return pick("array.load.");
    case Op::ArrayStoreT: return pick("array.store.");
    default: return op;
  }
}

}  // namespace kit
