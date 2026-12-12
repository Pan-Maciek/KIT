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
void FunctionBuilder::const_i64(Reg dst, int64_t v) {
  emit({.op = Op::ConstI64, .dst = dst, .imm = fn_.add_const(v)});
}
void FunctionBuilder::const_f64(Reg dst, double v) {
  emit({.op = Op::ConstF64, .dst = dst, .imm = fn_.add_const(std::bit_cast<int64_t>(v))});
}
void FunctionBuilder::const_bool(Reg dst, bool v) { emit({.op = Op::ConstBool, .dst = dst, .imm = v ? 1 : 0}); }
void FunctionBuilder::const_null(Reg dst) { emit({.op = Op::ConstNull, .dst = dst}); }
void FunctionBuilder::mov(Reg dst, Reg src) { emit({.op = Op::Mov, .dst = dst, .a = src}); }
void FunctionBuilder::unary(Op op, Reg dst, Reg a, TypeKind mod) {
  emit({.op = op, .mod = static_cast<uint8_t>(mod), .dst = dst, .a = a});
}
void FunctionBuilder::binary(Op op, Reg dst, Reg a, Reg b, TypeKind mod) {
  emit({.op = op, .mod = static_cast<uint8_t>(mod), .dst = dst, .a = a, .b = b});
}
void FunctionBuilder::binary_imm(Op op, Reg dst, Reg a, int64_t imm, TypeKind mod) {
  Instr in{.op = op, .mod = static_cast<uint8_t>(mod), .flags = kImmB, .dst = dst, .a = a};
  in.imm = uses_const_pool(in) ? fn_.add_const(imm) : static_cast<int32_t>(imm);
  emit(in);
}
void FunctionBuilder::binary_imm_f64(Op op, Reg dst, Reg a, double imm, TypeKind mod) {
  binary_imm(op, dst, a, std::bit_cast<int64_t>(imm), mod);
}

Type FunctionBuilder::type_param(std::string name, Type bound, bool this_param) {
  assert(!this_param || fn_.num_this_tparams == fn_.type_params.size());
  auto index = static_cast<uint32_t>(fn_.type_params.size());
  Type t = Type::param(name, index);
  fn_.type_params.push_back({std::move(name), bound});
  if (this_param) ++fn_.num_this_tparams;
  return t;
}

void FunctionBuilder::call(Reg dst, std::string callee, std::vector<Reg> args, std::vector<Type> type_args) {
  fn_.calls.push_back({.callee = std::move(callee), .args = std::move(args), .type_args = std::move(type_args)});
  emit({.op = Op::Call, .dst = dst, .imm = static_cast<int32_t>(fn_.calls.size() - 1)});
}

void FunctionBuilder::call_virt(Reg dst, std::string cls, std::string method, std::vector<Reg> args,
                                std::vector<Type> type_args) {
  fn_.calls.push_back({.callee = std::move(cls),
                       .args = std::move(args),
                       .method = std::move(method),
                       .type_args = std::move(type_args)});
  emit({.op = Op::CallVirt, .dst = dst, .imm = static_cast<int32_t>(fn_.calls.size() - 1)});
}

void FunctionBuilder::call_iface(Reg dst, std::string iface, std::string method, std::vector<Reg> args,
                                 std::vector<Type> type_args) {
  fn_.calls.push_back({.callee = std::move(iface),
                       .args = std::move(args),
                       .method = std::move(method),
                       .type_args = std::move(type_args)});
  emit({.op = Op::CallIface, .dst = dst, .imm = static_cast<int32_t>(fn_.calls.size() - 1)});
}

int32_t FunctionBuilder::type_op(Type t) {
  for (std::size_t i = 0; i < fn_.type_ops.size(); ++i)
    if (fn_.type_ops[i] == t) return static_cast<int32_t>(i);
  fn_.type_ops.push_back(t);
  return static_cast<int32_t>(fn_.type_ops.size() - 1);
}

void FunctionBuilder::is_type(Reg dst, Reg obj, Type target) {
  emit({.op = Op::IsType, .dst = dst, .a = obj, .imm = type_op(target)});
}

void FunctionBuilder::cast(Reg dst, Reg obj, Type target) {
  emit({.op = Op::Cast, .dst = dst, .a = obj, .imm = type_op(target)});
}

int32_t FunctionBuilder::intern_string(std::string_view bytes) {
  for (std::size_t i = 0; i < fn_.strings.size(); ++i)
    if (fn_.strings[i] == bytes) return static_cast<int32_t>(i);
  fn_.strings.emplace_back(bytes);
  return static_cast<int32_t>(fn_.strings.size() - 1);
}

void FunctionBuilder::const_str(Reg dst, std::string bytes) {
  emit({.op = Op::ConstStr, .dst = dst, .imm = intern_string(bytes)});
}

int32_t FunctionBuilder::member(std::string cls, std::string field, std::vector<Type> type_args) {
  for (std::size_t i = 0; i < fn_.members.size(); ++i)
    if (fn_.members[i].cls == cls && fn_.members[i].field == field && fn_.members[i].type_args == type_args)
      return static_cast<int32_t>(i);
  fn_.members.push_back({.cls = std::move(cls), .field = std::move(field), .type_args = std::move(type_args)});
  return static_cast<int32_t>(fn_.members.size() - 1);
}

int32_t FunctionBuilder::global(std::string name) {
  for (std::size_t i = 0; i < fn_.globals.size(); ++i)
    if (fn_.globals[i].name == name) return static_cast<int32_t>(i);
  fn_.globals.push_back({std::move(name)});
  return static_cast<int32_t>(fn_.globals.size() - 1);
}

void FunctionBuilder::new_object(Reg dst, std::string cls, std::vector<Type> type_args) {
  emit({.op = Op::New, .dst = dst, .imm = member(std::move(cls), "", std::move(type_args))});
}
void FunctionBuilder::field_load(Op op, Reg dst, Reg obj, std::string cls, std::string field, TypeKind mod,
                                 std::vector<Type> type_args) {
  emit({.op = op,
        .mod = static_cast<uint8_t>(mod),
        .dst = dst,
        .a = obj,
        .imm = member(std::move(cls), std::move(field), std::move(type_args))});
}
void FunctionBuilder::field_store(Op op, Reg obj, std::string cls, std::string field, Reg value, TypeKind mod,
                                  std::vector<Type> type_args) {
  emit({.op = op,
        .mod = static_cast<uint8_t>(mod),
        .a = obj,
        .c = value,
        .imm = member(std::move(cls), std::move(field), std::move(type_args))});
}
void FunctionBuilder::default_value(Reg dst) { emit({.op = Op::Default, .dst = dst}); }
void FunctionBuilder::global_load(Op op, Reg dst, std::string name, TypeKind mod) {
  emit({.op = op, .mod = static_cast<uint8_t>(mod), .dst = dst, .imm = global(std::move(name))});
}
void FunctionBuilder::global_store(Op op, std::string name, Reg value, TypeKind mod) {
  emit({.op = op, .mod = static_cast<uint8_t>(mod), .a = value, .imm = global(std::move(name))});
}
void FunctionBuilder::array_store(Op op, Reg arr, Reg index, Reg value, TypeKind mod) {
  emit({.op = op, .mod = static_cast<uint8_t>(mod), .a = arr, .b = index, .c = value});
}
void FunctionBuilder::array_store_imm(Op op, Reg arr, int32_t index, Reg value, TypeKind mod) {
  emit({.op = op, .mod = static_cast<uint8_t>(mod), .flags = kImmB, .a = arr, .c = value, .imm = index});
}
void FunctionBuilder::effect(Op op, Reg a, TypeKind mod) { emit({.op = op, .mod = static_cast<uint8_t>(mod), .a = a}); }

void FunctionBuilder::jmp(BlockId target) { emit({.op = Op::Jmp, .b = target}); }
void FunctionBuilder::br(Reg cond, BlockId t, BlockId e) { emit({.op = Op::Br, .a = cond, .b = t, .c = e}); }
void FunctionBuilder::switch_(Reg val, BlockId default_block, std::vector<SwitchCase> cases) {
  fn_.switches.push_back({default_block, std::move(cases)});
  emit({.op = Op::Switch, .a = val, .imm = static_cast<int32_t>(fn_.switches.size() - 1)});
}
void FunctionBuilder::ret() { emit({.op = Op::Ret}); }
void FunctionBuilder::ret(Reg value) { emit({.op = Op::Ret, .a = value}); }
void FunctionBuilder::trap(std::string_view msg) { emit({.op = Op::Trap, .imm = intern_string(msg)}); }

Function FunctionBuilder::finish() { return std::move(fn_); }

Function FunctionBuilder::make_extern(std::string name, std::vector<RegInfo> params, Type ret) {
  Function fn;
  fn.name = std::move(name);
  fn.ret = ret;
  fn.num_params = static_cast<uint16_t>(params.size());
  fn.is_extern = true;
  fn.regs = std::move(params);
  return fn;
}

}  // namespace kit
