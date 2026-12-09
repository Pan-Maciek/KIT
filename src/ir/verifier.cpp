#include "ir/verifier.h"

#include <format>
#include <unordered_set>

#include "ir/printer.h"

namespace kit {

namespace {

class Verifier {
 public:
  explicit Verifier(const Module& m) : m_(m) {}

  std::vector<std::string> run() {
    std::unordered_set<std::string_view> names;
    for (const Function& fn : m_.functions) {
      if (!names.insert(fn.name).second) errors_.push_back(std::format("duplicate function '{}'", fn.name));
      verify_function(fn);
    }
    return std::move(errors_);
  }

 private:
  const Module& m_;
  std::vector<std::string> errors_;

  // Context for messages.
  const Function* fn_ = nullptr;
  const Block* block_ = nullptr;
  const Instr* instr_ = nullptr;

  void error(std::string msg) {
    std::string where = std::format("function '{}'", fn_->name);
    if (block_) where += std::format(", block '{}'", block_->label);
    if (instr_) where += std::format(", `{}`", print_instr(*fn_, *instr_));
    errors_.push_back(where + ": " + msg);
  }

  // Returns false (after reporting) if `r` is not a valid register.
  bool check_reg(uint16_t r, std::string_view role) {
    if (r == kNoReg) {
      error(std::format("missing {} register", role));
      return false;
    }
    if (r >= fn_->regs.size()) {
      error(std::format("{} register index {} out of range", role, r));
      return false;
    }
    return true;
  }

  void check_typed(uint16_t r, Type want, std::string_view role) {
    if (!check_reg(r, role)) return;
    Type got = fn_->regs[r].type;
    if (got != want)
      error(std::format("{} %{} has type {}, expected {}", role, fn_->regs[r].name, to_string(got),
                        to_string(want)));
  }

  void check_block(uint16_t b, std::string_view role) {
    if (b >= fn_->blocks.size()) error(std::format("{} block index {} out of range", role, b));
  }

  void check_no_imm() {
    if (instr_->imm_b()) error("immediate operand not allowed here");
  }

  void verify_function(const Function& fn) {
    fn_ = &fn;
    block_ = nullptr;
    instr_ = nullptr;

    if (fn.num_params > fn.regs.size()) error("num_params exceeds number of registers");
    if (fn.regs.size() > kMaxRegs) error("too many registers");
    std::unordered_set<std::string_view> reg_names;
    for (const RegInfo& r : fn.regs) {
      if (r.type.is_void()) error(std::format("register %{} has type void", r.name));
      if (!reg_names.insert(r.name).second) error(std::format("duplicate register %{}", r.name));
    }
    if (fn.blocks.empty()) error("function has no blocks");
    std::unordered_set<std::string_view> labels;
    for (const Block& b : fn.blocks)
      if (!labels.insert(b.label).second) error(std::format("duplicate block label '{}'", b.label));

    for (const Block& b : fn.blocks) {
      block_ = &b;
      instr_ = nullptr;
      if (b.instrs.empty()) {
        error("empty block (must end in a terminator)");
        continue;
      }
      for (std::size_t i = 0; i < b.instrs.size(); ++i) {
        instr_ = &b.instrs[i];
        bool last = i + 1 == b.instrs.size();
        if (is_terminator(instr_->op) && !last) error("terminator in the middle of a block");
        if (!is_terminator(instr_->op) && last) {
          error("block does not end in a terminator (jmp/br/ret)");
        }
        verify_instr(*instr_);
      }
    }
    fn_ = nullptr;
  }

  void verify_instr(const Instr& in) {
    if (static_cast<std::size_t>(in.op) >= kNumOps) {
      error("invalid opcode");
      return;
    }
    const OpInfo& info = op_info(in.op);
    switch (info.shape) {
      case Shape::Const:
        check_typed(in.dst, info.result, "destination");
        if (in.op == Op::ConstI32 && (in.imm < INT32_MIN || in.imm > INT32_MAX))
          error("i32 constant out of range");
        if (in.op == Op::ConstBool && in.imm != 0 && in.imm != 1) error("bool constant must be 0 or 1");
        check_no_imm();
        break;
      case Shape::Mov:
        check_no_imm();
        if (check_reg(in.dst, "destination") && check_reg(in.a, "source") &&
            fn_->regs[in.dst].type != fn_->regs[in.a].type)
          error(std::format("mov between different types ({} <- {})", to_string(fn_->regs[in.dst].type),
                            to_string(fn_->regs[in.a].type)));
        break;
      case Shape::Unary:
        check_no_imm();
        check_typed(in.dst, info.result, "destination");
        check_typed(in.a, info.a, "operand");
        break;
      case Shape::Binary:
      case Shape::Store:
        if (info.shape == Shape::Binary) check_typed(in.dst, info.result, "destination");
        else if (in.dst != kNoReg) error("store has no destination");
        check_typed(in.a, info.a, "first operand");
        if (in.imm_b()) {
          if (info.b == TypeKind::Ref) error("ref operands cannot be immediates");
          if (info.b == TypeKind::I32 && (in.imm < INT32_MIN || in.imm > INT32_MAX))
            error("i32 immediate out of range");
          if (info.b == TypeKind::Bool && in.imm != 0 && in.imm != 1) error("bool immediate must be 0 or 1");
        } else {
          check_typed(in.b, info.b, "second operand");
        }
        if (info.shape == Shape::Store) check_typed(in.c, info.c, "value operand");
        break;
      case Shape::Call:
        check_no_imm();
        verify_call(in);
        break;
      case Shape::Jmp:
        check_no_imm();
        if (in.dst != kNoReg) error("jmp has no destination");
        check_block(in.b, "target");
        break;
      case Shape::Br:
        check_no_imm();
        if (in.dst != kNoReg) error("br has no destination");
        check_typed(in.a, Type::bool_(), "branch condition");
        check_block(in.b, "then");
        check_block(in.c, "else");
        break;
      case Shape::Ret:
        check_no_imm();
        if (in.dst != kNoReg) error("ret has no destination");
        if (fn_->ret.is_void()) {
          if (in.a != kNoReg) error("void function cannot return a value");
        } else if (in.a == kNoReg) {
          error(std::format("missing return value of type {}", to_string(fn_->ret)));
        } else {
          check_typed(in.a, fn_->ret, "return value");
        }
        break;
    }
  }

  void verify_call(const Instr& in) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->calls.size()) {
      error("call side-table index out of range");
      return;
    }
    const CallInfo& ci = fn_->calls[static_cast<std::size_t>(in.imm)];
    if (ci.callee_index >= m_.functions.size() || m_.functions[ci.callee_index].name != ci.callee) {
      error(std::format("unresolved call to '{}'", ci.callee));
      return;
    }
    const Function& callee = m_.functions[ci.callee_index];
    if (ci.args.size() != callee.num_params) {
      error(std::format("'{}' expects {} argument(s), got {}", callee.name, callee.num_params,
                        ci.args.size()));
    } else {
      for (std::size_t i = 0; i < ci.args.size() && i < callee.regs.size(); ++i)
        check_typed(ci.args[i], callee.regs[i].type, std::format("argument {}", i + 1));
    }
    if (in.dst != kNoReg) {
      if (callee.ret.is_void())
        error(std::format("'{}' returns void; cannot assign its result", callee.name));
      else
        check_typed(in.dst, callee.ret, "call result");
    }
  }
};

}  // namespace

std::vector<std::string> verify(const Module& m) { return Verifier(m).run(); }

}  // namespace kit
