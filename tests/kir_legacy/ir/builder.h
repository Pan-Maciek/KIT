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
#include <string_view>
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
  // `mod` (a TypeKind) selects the spelling of a parameterized opcode
  // (`Op::Add` + I32 for `add.i32`); it is Void for one-off opcodes.
  void unary(Op op, Reg dst, Reg a, TypeKind mod = TypeKind::Void);
  void binary(Op op, Reg dst, Reg a, Reg b, TypeKind mod = TypeKind::Void);
  void binary_imm(Op op, Reg dst, Reg a, int64_t imm, TypeKind mod = TypeKind::Void);   // i32/i64/bool imm
  void binary_imm_f64(Op op, Reg dst, Reg a, double imm, TypeKind mod = TypeKind::Void);
  // dst = kNoReg discards the result (or for void callees).
  // `type_args`: the callee's type arguments (call), or those of the named
  // class / interface (call.virt / call.iface); see docs/internals/ir.md "Generics".
  void call(Reg dst, std::string callee, std::vector<Reg> args, std::vector<Type> type_args = {});
  void call_virt(Reg dst, std::string cls, std::string method, std::vector<Reg> args,
                 std::vector<Type> type_args = {});
  void call_iface(Reg dst, std::string iface, std::string method, std::vector<Reg> args,
                  std::vector<Type> type_args = {});
  void is_type(Reg dst, Reg obj, Type target);
  void cast(Reg dst, Reg obj, Type target);
  // Heap ops. Class / field names are resolved by Module::link().
  void const_str(Reg dst, std::string bytes);
  void new_object(Reg dst, std::string cls, std::vector<Type> type_args = {});
  void field_load(Op op, Reg dst, Reg obj, std::string cls, std::string field,
                  TypeKind mod = TypeKind::Void, std::vector<Type> type_args = {});
  void field_store(Op op, Reg obj, std::string cls, std::string field, Reg value,
                   TypeKind mod = TypeKind::Void, std::vector<Type> type_args = {});
  // %d = default (the zero value of %d's type).
  void default_value(Reg dst);
  void global_load(Op op, Reg dst, std::string name, TypeKind mod = TypeKind::Void);
  void global_store(Op op, std::string name, Reg value, TypeKind mod = TypeKind::Void);
  // array.new.T / array.len / string.len / print.T go through unary() / effect();
  // array.load.T through binary() / binary_imm().
  void array_store(Op op, Reg arr, Reg index, Reg value, TypeKind mod = TypeKind::Void);
  void array_store_imm(Op op, Reg arr, int32_t index, Reg value, TypeKind mod = TypeKind::Void);
  void effect(Op op, Reg a, TypeKind mod = TypeKind::Void);  // print.T
  void jmp(BlockId target);
  void br(Reg cond, BlockId then_block, BlockId else_block);
  void switch_(Reg val, BlockId default_block, std::vector<SwitchCase> cases);
  void ret();
  void ret(Reg value);
  void trap(std::string_view msg);

  // The most recently emitted instruction.
  Instr& last();

  // Declares a type parameter (before any use of it); returns it as a Type.
  // `this_param`: bound by the receiver's class (must come first).
  Type type_param(std::string name, Type bound = Type::void_(), bool this_param = false);

  Function finish();
  static Function make_extern(std::string name, std::vector<RegInfo> params, Type ret);

 private:
  Instr& emit(Instr in);
  int32_t intern_string(std::string_view bytes);
  int32_t member(std::string cls, std::string field, std::vector<Type> type_args);
  int32_t global(std::string name);
  int32_t type_op(Type t);

  Function fn_;
  BlockId cur_ = 0;
  bool has_block_ = false;
};

}  // namespace kit
