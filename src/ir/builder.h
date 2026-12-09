#pragma once

// Programmatic construction of IR functions. Intended for the future .k
// front end and for tests.
//
//   FunctionBuilder b("sum_to", Type::i32());
//   Reg n = b.param("n", Type::i32());
//   Reg total = b.reg("total", Type::i32());
//   BlockId entry = b.block("entry");
//   b.at(entry);
//   b.const_i32(total, 0);
//   ...
//   module.functions.push_back(b.finish());
//   module.link();

#include <initializer_list>
#include <string>
#include <vector>

#include "ir/ir.h"

namespace kit {

class FunctionBuilder {
 public:
  FunctionBuilder(std::string name, Type ret);

  // Parameters must be declared before any other register.
  Reg param(std::string name, Type type);
  Reg reg(std::string name, Type type);

  BlockId block(std::string label);
  void at(BlockId block);  // set insertion point
  BlockId current() const { return cur_; }

  void const_i32(Reg dst, int32_t v);
  void const_i64(Reg dst, int64_t v);
  void const_f64(Reg dst, double v);
  void const_bool(Reg dst, bool v);
  void const_null(Reg dst);
  void mov(Reg dst, Reg src);
  void unary(Op op, Reg dst, Reg a);
  void binary(Op op, Reg dst, Reg a, Reg b);
  void binary_imm(Op op, Reg dst, Reg a, int64_t imm);   // i32/i64/bool imm
  void binary_imm_f64(Op op, Reg dst, Reg a, double imm);
  // dst = kNoReg discards the result (or for void callees).
  void call(Reg dst, std::string callee, std::vector<Reg> args);
  void jmp(BlockId target);
  void br(Reg cond, BlockId then_block, BlockId else_block);
  void ret();
  void ret(Reg value);

  // The most recently emitted instruction (e.g. to set a profile site).
  Instr& last();

  Function finish();

 private:
  Instr& emit(Instr in);

  Function fn_;
  BlockId cur_ = 0;
  bool has_block_ = false;
};

}  // namespace kit
