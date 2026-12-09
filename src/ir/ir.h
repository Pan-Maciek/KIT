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
//   ConstStr   dst; imm = index into Function::strings
//   New        dst; imm = index into Function::members (field empty)
//   FieldLoad  dst, a = object; imm = index into Function::members
//   FieldStore a = object, c = value; imm = index into Function::members
//   GlobalLoad dst; imm = index into Function::globals
//   GlobalStore a = value; imm = index into Function::globals
//   TypeOp     dst, a = object; imm = index into Function::type_ops
//   Effect     a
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
//   Call:                 callee = function name, method = "", callee_index = Module::functions index
//   CallVirt / CallIface: callee = class/interface name, method = slot name,
//                         callee_index = Module::classes index, slot_index = ClassInfo::vtable index
struct CallInfo {
  std::string callee;
  uint32_t callee_index = kUnresolved;
  std::vector<Reg> args;
  std::string method = {};
  uint32_t slot_index = kUnresolved;
  bool operator==(const CallInfo&) const = default;
};

// Side table entry naming a class (`new Foo`) or a field (`Foo.x`) used by
// an instruction. Like CallInfo it keeps the names as written plus the
// resolved indices (filled by the parser or Module::link()).
struct MemberRef {
  std::string cls;                         // class name
  std::string field;                       // field name; empty for `new`
  uint32_t class_index = kUnresolved;      // index into Module::classes
  uint32_t field_index = kUnresolved;      // index into ClassInfo::fields
  bool operator==(const MemberRef&) const = default;
};

// Side table entry naming a module global used by GlobalLoad / GlobalStore.
struct GlobalRef {
  std::string name;
  uint32_t global_index = kUnresolved;  // index into Module::globals
  bool operator==(const GlobalRef&) const = default;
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
  bool is_extern = false;      // runtime-implemented native function (no body)
  std::vector<RegInfo> regs;
  std::vector<Block> blocks;   // blocks[0] is the entry block (empty if is_extern)
  std::vector<CallInfo> calls;
  std::vector<MemberRef> members;    // class / field operands (New, FieldLoad, FieldStore)
  std::vector<GlobalRef> globals;    // module global operands (GlobalLoad, GlobalStore)
  std::vector<Type> type_ops;        // target types for IsType / Cast
  std::vector<std::string> strings;  // const.str literals (raw bytes, valid UTF-8), deduplicated

  std::span<const RegInfo> params() const { return {regs.data(), num_params}; }
  bool operator==(const Function&) const = default;
};

struct GlobalInfo {
  std::string name;
  Type type;  // any storage type: i32 i64 f64 bool u8 or a ref type
  bool operator==(const GlobalInfo&) const = default;
};

struct FieldInfo {
  std::string name;
  Type type;  // any storage type: i32 i64 f64 bool u8 or a ref type
  bool operator==(const FieldInfo&) const = default;
};

// A virtual or interface method slot in ClassInfo::vtable.
struct VMethodInfo {
  std::string name;
  std::vector<Type> params;            // parameter types excluding receiver `this`
  Type ret;                            // Void for void
  std::string impl;                    // implementing IR function name, or "" if abstract / interface
  uint32_t impl_index = kUnresolved;   // index into Module::functions (kUnresolved if impl is empty)
  bool operator==(const VMethodInfo&) const = default;
};

// Dispatch table mapping one implemented interface's vtable slots to a class's functions.
struct IfaceImplInfo {
  std::string iface;                   // interface name (in Module::classes)
  uint32_t iface_index = kUnresolved;  // index into Module::classes
  std::vector<std::string> impls;      // one IR function name (or "" on abstract class) per iface vtable slot
  std::vector<uint32_t> impl_indices;  // resolved indices into Module::functions
  bool operator==(const IfaceImplInfo&) const = default;
};

// A class or interface declaration. Field *layout* (offsets, padding) is not
// part of the IR; the runtime computes it (src/runtime/layout.h), placing the
// parent's fields first so subclasses share their parent's prefix.
struct ClassInfo {
  std::string name;
  std::vector<FieldInfo> fields;                 // own fields (parent fields are in parent)
  bool is_interface = false;
  bool is_abstract = false;
  std::string parent = {};                       // superclass name, or ""
  uint32_t parent_index = kUnresolved;           // index into Module::classes
  std::vector<std::string> super_interfaces = {}; // interfaces extended by an interface
  std::vector<uint32_t> super_interface_indices = {};
  std::vector<VMethodInfo> vtable = {};          // classes: full vtable (parent prefix + own); interfaces: own slots
  std::vector<IfaceImplInfo> iface_impls = {};   // classes: all implemented interfaces (transitively)

  uint32_t field_index(std::string_view field) const;  // kUnresolved if missing
  uint32_t vmethod_index(std::string_view name) const; // kUnresolved if missing
  bool operator==(const ClassInfo&) const = default;
};

struct Module {
  std::vector<GlobalInfo> globals;
  std::vector<ClassInfo> classes;
  std::vector<Function> functions;

  // Linear lookup; fine for now. Returns nullptr / kUnresolved if missing.
  const Function* find(std::string_view name) const;
  uint32_t index_of(std::string_view name) const;
  const ClassInfo* find_class(std::string_view name) const;
  uint32_t class_index(std::string_view name) const;
  const GlobalInfo* find_global(std::string_view name) const;
  uint32_t global_index(std::string_view name) const;

  // Resolves CallInfo::callee_index, MemberRef and GlobalRef indices by name.
  // Returns an error message for the first unknown callee / class / field / global.
  std::expected<void, std::string> link();

  bool operator==(const Module&) const = default;
};

}  // namespace kit
