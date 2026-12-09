#include "ir/builder.h"

#include <bit>
#include <cassert>
#include <utility>

namespace kit {

FunctionBuilder::FunctionBuilder(std::string name, Type ret) {
  fn_.name = std::move(name);
  fn_.ret = ret;
}

Reg FunctionBuilder::param(std::string name, Type type) {
  assert(fn_.regs.size() == fn_.num_params && "params must come before other regs");
  Reg r = reg(std::move(name), type);
  ++fn_.num_params;
  return r;
}

Reg FunctionBuilder::reg(std::string name, Type type) {
  assert(fn_.regs.size() < kMaxRegs);
  fn_.regs.push_back({std::move(name), type});
  return static_cast<Reg>(fn_.regs.size() - 1);
}

BlockId FunctionBuilder::block(std::string label) {
  assert(fn_.blocks.size() < kMaxBlocks);
  fn_.blocks.push_back({std::move(label), {}});
  return static_cast<BlockId>(fn_.blocks.size() - 1);
}

void FunctionBuilder::at(BlockId block) {
  assert(block < fn_.blocks.size());
  cur_ = block;
  has_block_ = true;
}

Instr& FunctionBuilder::emit(Instr in) {
  assert(has_block_ && "call at() before emitting instructions");
  auto& instrs = fn_.blocks[cur_].instrs;
  instrs.push_back(in);
  return instrs.back();
}

Instr& FunctionBuilder::last() {
  assert(has_block_ && !fn_.blocks[cur_].instrs.empty());
  return fn_.blocks[cur_].instrs.back();
}

void FunctionBuilder::const_i32(Reg dst, int32_t v) { emit({.op = Op::ConstI32, .dst = dst, .imm = v}); }
void FunctionBuilder::const_i64(Reg dst, int64_t v) { emit({.op = Op::ConstI64, .dst = dst, .imm = v}); }
void FunctionBuilder::const_f64(Reg dst, double v) {
  emit({.op = Op::ConstF64, .dst = dst, .imm = std::bit_cast<int64_t>(v)});
}
void FunctionBuilder::const_bool(Reg dst, bool v) { emit({.op = Op::ConstBool, .dst = dst, .imm = v ? 1 : 0}); }
void FunctionBuilder::const_null(Reg dst) { emit({.op = Op::ConstNull, .dst = dst}); }
void FunctionBuilder::mov(Reg dst, Reg src) { emit({.op = Op::Mov, .dst = dst, .a = src}); }
void FunctionBuilder::unary(Op op, Reg dst, Reg a) { emit({.op = op, .dst = dst, .a = a}); }
void FunctionBuilder::binary(Op op, Reg dst, Reg a, Reg b) { emit({.op = op, .dst = dst, .a = a, .b = b}); }
void FunctionBuilder::binary_imm(Op op, Reg dst, Reg a, int64_t imm) {
  emit({.op = op, .flags = kImmB, .dst = dst, .a = a, .imm = imm});
}
void FunctionBuilder::binary_imm_f64(Op op, Reg dst, Reg a, double imm) {
  binary_imm(op, dst, a, std::bit_cast<int64_t>(imm));
}

void FunctionBuilder::call(Reg dst, std::string callee, std::vector<Reg> args) {
  fn_.calls.push_back({std::move(callee), kUnresolved, std::move(args)});
  emit({.op = Op::Call, .dst = dst, .imm = static_cast<int64_t>(fn_.calls.size() - 1)});
}

void FunctionBuilder::jmp(BlockId target) { emit({.op = Op::Jmp, .b = target}); }
void FunctionBuilder::br(Reg cond, BlockId t, BlockId e) { emit({.op = Op::Br, .a = cond, .b = t, .c = e}); }
void FunctionBuilder::ret() { emit({.op = Op::Ret}); }
void FunctionBuilder::ret(Reg value) { emit({.op = Op::Ret, .a = value}); }

Function FunctionBuilder::finish() { return std::move(fn_); }

}  // namespace kit
