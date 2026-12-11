#include "ir/op.h"

#include <array>
#include <unordered_map>

namespace kit {

namespace {

using enum TypeKind;

constexpr std::array<OpInfo, kNumOps> kOpTable = {{
#define OP(name, text, family, type, shape, res, a, b, c) {text, Family::family, type, Shape::shape, res, a, b, c},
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
  const OpInfo& info = op_info(op);
  return info.family >= Family::FieldLoad ? info.type : Void;
}

Op concrete_t_op(Op op, TypeKind k) {
  if (!is_t_op(op)) return op;
  const TypeKind storage = k == Param || k == Void ? Ref : access_kind(k);
  for (std::size_t i = 0; i < kNumOps; ++i)
    if (kOpTable[i].family == op_family(op) && kOpTable[i].type == storage) return static_cast<Op>(i);
  return op;
}

}  // namespace kit
