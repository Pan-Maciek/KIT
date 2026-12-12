#include "ir/op.h"

#include <array>
#include <unordered_map>

#include "ir/ir.h"

namespace kit {

namespace {

using enum TypeKind;

// One row per text spelling (ops.def): the base opcode plus its exact metadata.
struct Row {
  Op base;
  OpInfo info;
};

constexpr std::size_t kNumSpellings = 0
#define OPCODE(name)
#define SPELLING(base, text, family, type, shape, res, a, b, c) +1
#include "ir/ops.def"
#undef OPCODE
#undef SPELLING
    ;

constexpr std::array<Row, kNumSpellings> kRows = {{
#define OPCODE(name)
#define SPELLING(base, text, family, type, shape, res, a, b, c) \
  {Op::base, {text, Family::family, type, Shape::shape, res, a, b, c}},
#include "ir/ops.def"
#undef OPCODE
#undef SPELLING
}};

// The contiguous spelling range of one base.
struct Range {
  uint16_t first = 0;
  uint8_t count = 0;
};

constexpr std::array<Range, kNumOps> make_ranges() {
  std::array<Range, kNumOps> r{};
  for (const Row& row : kRows) {
    Range& e = r[static_cast<std::size_t>(row.base)];
    if (e.count == 0) e.first = static_cast<uint16_t>(&row - kRows.data());
    ++e.count;
  }
  return r;
}

constexpr std::array<Range, kNumOps> kRanges = make_ranges();

constexpr bool ranges_ok() {
  std::size_t total = 0;
  for (std::size_t op = 0; op < kNumOps; ++op) {
    const Range r = kRanges[op];
    if (r.count == 0) return false;  // no spelling
    for (std::size_t i = r.first; i < r.first + r.count; ++i)
      if (kRows[i].base != static_cast<Op>(op)) return false;  // not adjacent
    total += r.count;
  }
  return total == kNumSpellings;
}
static_assert(ranges_ok(), "every base needs spellings, and each base's spellings must be adjacent in ops.def");

constexpr bool modifiers_distinct() {
  for (std::size_t op = 0; op < kNumOps; ++op) {
    const Range r = kRanges[op];
    for (std::size_t i = r.first; i < r.first + r.count; ++i)
      for (std::size_t j = i + 1; j < r.first + r.count; ++j)
        if (kRows[i].info.type == kRows[j].info.type) return false;
  }
  return true;
}
static_assert(modifiers_distinct(), "each spelling of a base needs its own modifier (ops.def type column)");

// Family and shape of a base come from its first spelling; the type columns
// stay Void because they depend on the modifier.
constexpr std::array<OpInfo, kNumOps> make_base_info() {
  std::array<OpInfo, kNumOps> out{};
  for (std::size_t op = 0; op < kNumOps; ++op) {
    const OpInfo& sp = kRows[kRanges[op].first].info;
    out[op] = {sp.name, sp.family, Void, sp.shape, Void, Void, Void, Void};
  }
  return out;
}

constexpr std::array<OpInfo, kNumOps> kBaseInfo = make_base_info();

constexpr OpInfo kInvalidInfo{"<invalid>", Family::None, Void, Shape::Const, Void, Void, Void, Void};

}  // namespace

const OpInfo& op_info(Op op) {
  if (static_cast<std::size_t>(op) >= kNumOps) return kInvalidInfo;
  return kBaseInfo[static_cast<std::size_t>(op)];
}

const OpInfo& op_info(const Instr& in) {
  if (static_cast<std::size_t>(in.op) >= kNumOps) return kInvalidInfo;
  const Range r = kRanges[static_cast<std::size_t>(in.op)];
  if (r.count == 1) return kRows[r.first].info;
  for (uint16_t i = 0; i < r.count; ++i)
    if (kRows[r.first + i].info.type == static_cast<TypeKind>(in.mod)) return kRows[r.first + i].info;
  return kBaseInfo[static_cast<std::size_t>(in.op)];
}

std::optional<OpDecoded> op_from_name(std::string_view name) {
  static const std::unordered_map<std::string_view, OpDecoded> map = [] {
    std::unordered_map<std::string_view, OpDecoded> m;
    for (const Row& row : kRows) {
      const bool parameterized = kRanges[static_cast<std::size_t>(row.base)].count > 1;
      m.emplace(row.info.name, OpDecoded{row.base, parameterized ? row.info.type : Void});
    }
    return m;
  }();
  auto it = map.find(name);
  if (it == map.end()) return std::nullopt;
  return it->second;
}

bool op_mod_valid(Op op, TypeKind mod) {
  if (static_cast<std::size_t>(op) >= kNumOps) return false;
  const Range r = kRanges[static_cast<std::size_t>(op)];
  if (r.count == 1) return mod == Void;
  for (uint16_t i = 0; i < r.count; ++i)
    if (kRows[r.first + i].info.type == mod) return true;
  return false;
}

TypeKind storage_kind(const Instr& in) {
  const OpInfo& info = op_info(in);
  return info.family >= Family::FieldLoad ? info.type : Void;
}

bool is_t_op(const Instr& in) {
  return in.mod == static_cast<uint8_t>(Param) && op_mod_valid(in.op, Param);
}

}  // namespace kit
