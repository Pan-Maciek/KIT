#pragma once

// Core in-memory data structures of kit IR: a register-based, non-SSA IR.
// See docs/ir.md for the full specification.

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ir/op.h"
#include "ir/type.h"

namespace kit {

using Reg = uint16_t;        // index into Function::regs
using BlockId = uint16_t;    // index into Function::blocks

inline constexpr Reg kNoReg = 0xFFFF;
inline constexpr uint32_t kNoSite = 0xFFFFFFFF;
inline constexpr uint32_t kUnresolved = 0xFFFFFFFF;
inline constexpr std::size_t kMaxRegs = kNoReg;      // 0..65534
inline constexpr std::size_t kMaxBlocks = 0xFFFF;

enum InstrFlags : uint8_t {
  kImmB = 1 << 0,  // operand b is the immediate in `imm`, not a register
};

// Fixed-size (24 byte) instruction. Field meaning depends on the opcode's
// Shape (see ops.def):
//
//   Const   dst; imm = value (i32/i64 sign-extended, bool 0/1,
//           f64 = std::bit_cast<int64_t>(double), null = 0)
//   Mov     dst, a
//   Unary   dst, a
//   Binary  dst, a, b   or   dst, a, imm (flags & kImmB)
//   Store   a, b|imm, c
//   Call    dst (kNoReg if result discarded/void); imm = index into
//           Function::calls (callee + argument registers)
//   Jmp     b = target block
//   Br      a = condition, b = then block, c = else block
//   Ret     a = value register, or kNoReg for `ret` in a void function
//
// `site` is a profile site id (`!site N` in text) reserved for PGO.
struct Instr {
  Op op{};
  uint8_t flags = 0;
  Reg dst = kNoReg;
  uint16_t a = kNoReg;
  uint16_t b = kNoReg;
  uint16_t c = kNoReg;
  uint32_t site = kNoSite;
  int64_t imm = 0;

  bool imm_b() const { return (flags & kImmB) != 0; }
  bool operator==(const Instr&) const = default;
};
static_assert(sizeof(Instr) == 24, "Instr is meant to stay compact");

struct RegInfo {
  std::string name;  // without the leading '%'
  Type type;
  bool operator==(const RegInfo&) const = default;
};

// Side table entry for a call instruction (variable-length data kept out of
// the fixed-size Instr).
struct CallInfo {
  std::string callee;                     // function name as written
  uint32_t callee_index = kUnresolved;    // index into Module::functions
  std::vector<Reg> args;
  bool operator==(const CallInfo&) const = default;
};

struct Block {
  std::string label;
  std::vector<Instr> instrs;  // last one must be the only terminator
  bool operator==(const Block&) const = default;
};

struct Function {
  std::string name;
  Type ret;                    // Void for no result
  uint16_t num_params = 0;     // params are regs[0 .. num_params)
  std::vector<RegInfo> regs;
  std::vector<Block> blocks;   // blocks[0] is the entry block
  std::vector<CallInfo> calls;

  std::span<const RegInfo> params() const { return {regs.data(), num_params}; }
  bool operator==(const Function&) const = default;
};

struct Module {
  std::vector<Function> functions;

  // Linear lookup; fine for now. Returns nullptr / kUnresolved if missing.
  const Function* find(std::string_view name) const;
  uint32_t index_of(std::string_view name) const;

  // Resolves CallInfo::callee_index for every call by name.
  // Returns an error message for the first unknown callee.
  std::expected<void, std::string> link();

  bool operator==(const Module&) const = default;
};

}  // namespace kit
