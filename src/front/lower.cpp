// AST -> kit IR.
//
// Every local variable gets its own register. Expression temporaries come
// from a per-type pool and are recycled at statement boundaries (a stack
// discipline: temps allocated during a statement are released when it ends).
// Control flow is built from basic blocks; `&&`, `||`, `!` and `in` in
// conditions are lowered to branches ("jumping code"). Code after a
// terminator (e.g. after `return`) goes into a fresh unreachable block so
// every block stays well-formed.

#include "front/lower.h"

#include <array>
#include <format>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ir/builder.h"

namespace kit::front {

kit::Type ir_type(const Type* t) {
  switch (t->kind()) {
    case TypeKind::Int: return kit::Type::i32();
    case TypeKind::Long: return kit::Type::i64();
    case TypeKind::Double: return kit::Type::f64();
    case TypeKind::Boolean: return kit::Type::bool_();
    default: return kit::Type::void_();
  }
}

namespace {

struct TooLarge {};

// Leave a little headroom below the IR's 16-bit limits for fix-up registers.
constexpr std::size_t kRegLimit = kMaxRegs - 16;
constexpr std::size_t kBlockLimit = kMaxBlocks - 16;

Op arith_op(BinaryOp op, TypeKind k) {
  switch (k) {
    case TypeKind::Int:
      switch (op) {
        case BinaryOp::Add: return Op::AddI32;
        case BinaryOp::Sub: return Op::SubI32;
        case BinaryOp::Mul: return Op::MulI32;
        case BinaryOp::Div: return Op::DivI32;
        case BinaryOp::Rem: return Op::RemI32;
        case BinaryOp::Eq: return Op::EqI32;
        case BinaryOp::Ne: return Op::NeI32;
        case BinaryOp::Lt: return Op::LtI32;
        case BinaryOp::Le: return Op::LeI32;
        case BinaryOp::Gt: return Op::GtI32;
        case BinaryOp::Ge: return Op::GeI32;
        default: break;
      }
      break;
    case TypeKind::Long:
      switch (op) {
        case BinaryOp::Add: return Op::AddI64;
        case BinaryOp::Sub: return Op::SubI64;
        case BinaryOp::Mul: return Op::MulI64;
        case BinaryOp::Div: return Op::DivI64;
        case BinaryOp::Rem: return Op::RemI64;
        case BinaryOp::Eq: return Op::EqI64;
        case BinaryOp::Ne: return Op::NeI64;
        case BinaryOp::Lt: return Op::LtI64;
        case BinaryOp::Le: return Op::LeI64;
        case BinaryOp::Gt: return Op::GtI64;
        case BinaryOp::Ge: return Op::GeI64;
        default: break;
      }
      break;
    case TypeKind::Double:
      switch (op) {
        case BinaryOp::Add: return Op::AddF64;
        case BinaryOp::Sub: return Op::SubF64;
        case BinaryOp::Mul: return Op::MulF64;
        case BinaryOp::Div: return Op::DivF64;
        case BinaryOp::Rem: return Op::RemF64;
        case BinaryOp::Eq: return Op::EqF64;
        case BinaryOp::Ne: return Op::NeF64;
        case BinaryOp::Lt: return Op::LtF64;
        case BinaryOp::Le: return Op::LeF64;
        case BinaryOp::Gt: return Op::GtF64;
        case BinaryOp::Ge: return Op::GeF64;
        default: break;
      }
      break;
    case TypeKind::Boolean:
      if (op == BinaryOp::Eq) return Op::EqBool;
      if (op == BinaryOp::Ne) return Op::NeBool;
      break;
    default: break;
  }
  return Op::Jmp;  // unreachable for checked programs
}

Op bitwise_op(Builtin b, TypeKind k) {
  bool l = k == TypeKind::Long;
  switch (b) {
    case Builtin::And: return k == TypeKind::Boolean ? Op::AndBool : l ? Op::AndI64 : Op::AndI32;
    case Builtin::Or: return k == TypeKind::Boolean ? Op::OrBool : l ? Op::OrI64 : Op::OrI32;
    case Builtin::Xor: return k == TypeKind::Boolean ? Op::XorBool : l ? Op::XorI64 : Op::XorI32;
    case Builtin::Shl: return l ? Op::ShlI64 : Op::ShlI32;
    case Builtin::Shr: return l ? Op::ShrI64 : Op::ShrI32;
    case Builtin::Ushr: return l ? Op::UshrI64 : Op::UshrI32;
    default: return Op::Jmp;
  }
}

// A literal usable as an immediate operand; sets `imm` (raw IR encoding).
bool literal_imm(const Expr& e, int64_t& imm) {
  if (const auto* i = e.as<IntLit>()) {
    if (e.type->is(TypeKind::Double)) imm = std::bit_cast<int64_t>(static_cast<double>(i->value()));
    else imm = i->value();
    return true;
  }
  if (const auto* d = e.as<DoubleLit>()) {
    imm = std::bit_cast<int64_t>(d->value);
    return true;
  }
  if (const auto* b = e.as<BoolLit>()) {
    imm = b->value ? 1 : 0;
    return true;
  }
  return false;
}

class FnLowerer {
 public:
  explicit FnLowerer(const FunSym& fn) : fn_(fn), b_(fn.name, ir_type(fn.ret)), ret_ir_(ir_type(fn.ret)) {}

  Function run() {
    for (const VarSym* p : fn_.params) {
      Reg r = b_.param(unique_name(p->name), ir_type(p->type));
      count_reg(r, true);
      vars_[p] = r;
    }
    BlockId entry = b_.block("entry");
    ++num_blocks_;
    at(entry);

    const FunDecl& decl = *fn_.decl;
    if (decl.expr_body) {
      std::size_t mark = live_.size();
      if (!ret_ir_.is_void()) {
        Reg r = lower(*decl.body);
        emit_ret(r);
      } else {
        gen(*decl.body, kNoReg);
        emit_ret(kNoReg);
      }
      release(mark);
    } else {
      gen_block(*decl.body->as<BlockExpr>(), kNoReg);
      // The checker guarantees that non-Unit functions cannot fall off the end.
      if (open_) emit_ret(ret_ir_.is_void() ? kNoReg : zero_reg());
    }

    Function fn = b_.finish();
    layout_blocks(fn);
    // Blocks that are unreachable and left unterminated get a dummy return.
    Reg zero = kNoReg;
    for (Block& blk : fn.blocks) {
      if (!blk.instrs.empty() && is_terminator(blk.instrs.back().op)) continue;
      Instr ret{.op = Op::Ret};
      if (!fn.ret.is_void()) {
        if (zero == kNoReg) {
          fn.regs.push_back({unique_name("zero"), fn.ret});
          zero = static_cast<Reg>(fn.regs.size() - 1);
        }
        ret.a = zero;
      }
      blk.instrs.push_back(ret);
    }
    return fn;
  }

 private:
  struct LoopTargets {
    BlockId brk, cont;
  };

  // --- registers -----------------------------------------------------------------------

  std::string unique_name(const std::string& base) {
    if (names_.insert(base).second) return base;
    for (int i = 1;; ++i) {
      std::string n = std::format("{}.{}", base, i);
      if (names_.insert(n).second) return n;
    }
  }

  void count_reg(Reg r, bool is_var) {
    if (r >= kRegLimit) throw TooLarge{};
    if (is_var_.size() <= r) is_var_.resize(r + 1u, false);
    is_var_[r] = is_var;
  }

  bool is_var(Reg r) const { return r < is_var_.size() && is_var_[r]; }

  Reg var_reg(const VarSym* v) {
    kit::Type t = ir_type(v->type);
    if (t.is_void()) return kNoReg;
    if (is_var_.size() >= kRegLimit) throw TooLarge{};
    Reg r = b_.reg(unique_name(v->name), t);
    count_reg(r, true);
    vars_[v] = r;
    return r;
  }

  Reg lookup(const VarSym* v) const {
    auto it = vars_.find(v);
    return it == vars_.end() ? kNoReg : it->second;
  }

  Reg temp(kit::Type t) {
    auto& pool = free_[static_cast<std::size_t>(t.kind)];
    Reg r;
    if (!pool.empty()) {
      r = pool.back();
      pool.pop_back();
    } else {
      if (is_var_.size() >= kRegLimit) throw TooLarge{};
      r = b_.reg(unique_name(std::format("t.{}", temp_counter_++)), t);
      count_reg(r, false);
      temp_type_.resize(is_var_.size());
      temp_type_[r] = t;
    }
    live_.push_back(r);
    return r;
  }
  Reg temp(const Type* t) { return temp(ir_type(t)); }

  void release(std::size_t mark) {
    while (live_.size() > mark) {
      Reg r = live_.back();
      live_.pop_back();
      free_[static_cast<std::size_t>(temp_type_[r].kind)].push_back(r);
    }
  }

  Reg zero_reg() {
    if (zero_ == kNoReg) {
      zero_ = b_.reg(unique_name("zero"), ret_ir_);
      count_reg(zero_, false);
    }
    return zero_;
  }

  // --- blocks ----------------------------------------------------------------------------

  void at(BlockId bb) {
    b_.at(bb);
    open_ = true;
    if (visited_.size() <= bb) visited_.resize(bb + 1u, false);
    if (!visited_[bb]) {
      visited_[bb] = true;
      order_.push_back(bb);
    }
  }

  // Reorders blocks into the order code was emitted into them (blocks are
  // created ahead of use, e.g. a loop's exit before its body), so the IR
  // reads top to bottom. Never-visited blocks go last.
  void layout_blocks(Function& fn) const {
    std::vector<BlockId> order = order_;
    for (std::size_t i = 0; i < fn.blocks.size(); ++i)
      if (i >= visited_.size() || !visited_[i]) order.push_back(static_cast<BlockId>(i));
    std::vector<BlockId> index(fn.blocks.size());
    for (std::size_t k = 0; k < order.size(); ++k) index[order[k]] = static_cast<BlockId>(k);
    std::vector<Block> blocks;
    blocks.reserve(order.size());
    for (BlockId old : order) blocks.push_back(std::move(fn.blocks[old]));
    for (Block& blk : blocks) {
      for (Instr& in : blk.instrs) {
        Shape sh = op_info(in.op).shape;
        if (sh == Shape::Jmp || sh == Shape::Br) in.b = index[in.b];
        if (sh == Shape::Br) in.c = index[in.c];
      }
    }
    fn.blocks = std::move(blocks);
  }

  BlockId new_block(std::string_view prefix) {
    if (++num_blocks_ >= kBlockLimit) throw TooLarge{};
    return b_.block(std::format("{}.{}", prefix, label_counter_++));
  }

  // Makes the current block accept instructions: after a terminator, code is
  // unreachable and goes into a fresh block.
  void ensure_open() {
    if (open_) return;
    at(new_block("dead"));
  }

  // Continues in `bb`, falling through from the current block if it is open.
  void switch_to(BlockId bb) {
    if (open_) b_.jmp(bb);
    at(bb);
  }

  void emit_jmp(BlockId bb) {
    if (!open_) return;
    b_.jmp(bb);
    open_ = false;
  }

  void emit_br(Reg c, BlockId t, BlockId f) {
    if (!open_) return;
    b_.br(c, t, f);
    open_ = false;
  }

  void emit_ret(Reg r) {
    if (!open_) return;
    if (r == kNoReg) b_.ret();
    else b_.ret(r);
    open_ = false;
  }

  // Emission helpers that make sure there is an open block.
  void e_const(Reg dst, const Type* t, int64_t raw) {
    ensure_open();
    switch (t->kind()) {
      case TypeKind::Int: b_.const_i32(dst, static_cast<int32_t>(raw)); break;
      case TypeKind::Long: b_.const_i64(dst, raw); break;
      case TypeKind::Double: b_.const_f64(dst, std::bit_cast<double>(raw)); break;
      case TypeKind::Boolean: b_.const_bool(dst, raw != 0); break;
      default: break;
    }
  }
  void e_mov(Reg dst, Reg src) {
    if (dst == src || dst == kNoReg || src == kNoReg) return;
    ensure_open();
    b_.mov(dst, src);
  }
  void e_unary(Op op, Reg dst, Reg a) {
    ensure_open();
    b_.unary(op, dst, a);
  }
  void e_binary(Op op, Reg dst, Reg a, Reg b) {
    ensure_open();
    b_.binary(op, dst, a, b);
  }
  void e_binary_imm(Op op, Reg dst, Reg a, int64_t imm) {
    ensure_open();
    b_.binary_imm(op, dst, a, imm);
  }

  // --- expressions -----------------------------------------------------------------

  static bool has_value(const Expr& e) { return e.type->has_value(); }

  Reg need(Reg dst, const Type* t) { return dst != kNoReg ? dst : temp(t); }

  // Evaluates `e` and returns the register holding its value (kNoReg for
  // Unit/Nothing). Variables are returned directly, without a copy.
  Reg lower(Expr& e) {
    if (!has_value(e)) {
      gen(e, kNoReg);
      return kNoReg;
    }
    if (auto* n = e.as<NameExpr>()) return lookup(n->sym);
    Reg t = temp(e.type);
    gen(e, t);
    return t;
  }

  // Evaluates `es` left to right. If a later operand may assign a variable,
  // an earlier operand that is that variable's register is copied first.
  std::vector<Reg> lower_operands(std::span<Expr* const> es) {
    std::vector<bool> later_mutates(es.size(), false);
    for (std::size_t i = es.size(); i-- > 1;) later_mutates[i - 1] = later_mutates[i] || es[i]->mutates;
    std::vector<Reg> regs;
    for (std::size_t i = 0; i < es.size(); ++i) {
      Reg r = lower(*es[i]);
      if (later_mutates[i] && is_var(r)) {
        Reg t = temp(es[i]->type);
        e_mov(t, r);
        r = t;
      }
      regs.push_back(r);
    }
    return regs;
  }

  // Evaluates `e` for its effects, stopping after the first operand that
  // never completes (used for expressions of type Nothing).
  void gen_until_nothing(std::span<Expr* const> es) {
    for (Expr* e : es) {
      gen(*e, kNoReg);
      if (e->type->is_nothing()) return;
    }
  }

  // Evaluates `e`, writing its value to `dst` (kNoReg: value not needed).
  // Only the last instruction of an evaluation path writes `dst`, so `dst`
  // may be a variable that `e` reads.
  void gen(Expr& e, Reg dst) {
    if (!has_value(e)) dst = kNoReg;
    switch (e.kind) {
      case ExprKind::IntLit:
      case ExprKind::DoubleLit:
      case ExprKind::BoolLit: {
        int64_t raw = 0;
        if (dst != kNoReg && literal_imm(e, raw)) e_const(dst, e.type, raw);
        return;
      }
      case ExprKind::Name: {
        if (dst != kNoReg) e_mov(dst, lookup(e.as<NameExpr>()->sym));
        return;
      }
      case ExprKind::Unary: return gen_unary(static_cast<UnaryExpr&>(e), dst);
      case ExprKind::Binary: return gen_binary(static_cast<BinaryExpr&>(e), dst);
      case ExprKind::IncDec: return gen_incdec(static_cast<IncDecExpr&>(e), dst);
      case ExprKind::Call: return gen_call(static_cast<CallExpr&>(e), dst);
      case ExprKind::MemberCall: return gen_member_call(static_cast<MemberCallExpr&>(e), dst);
      case ExprKind::Range: return;  // rejected by the checker outside for/in
      case ExprKind::If: return gen_if(static_cast<IfExpr&>(e), dst);
      case ExprKind::When: return gen_when(static_cast<WhenExpr&>(e), dst);
      case ExprKind::Block: return gen_block(static_cast<BlockExpr&>(e), dst);
      case ExprKind::Return: {
        auto& r = static_cast<ReturnExpr&>(e);
        if (r.value && !ret_ir_.is_void()) {
          Reg v = lower(*r.value);
          emit_ret(v);
        } else {
          if (r.value) gen(*r.value, kNoReg);
          emit_ret(kNoReg);
        }
        return;
      }
      case ExprKind::Break: emit_jmp(loops_.back().brk); return;
      case ExprKind::Continue: emit_jmp(loops_.back().cont); return;
    }
  }

  void gen_unary(UnaryExpr& u, Reg dst) {
    if (u.type->is_nothing()) {
      Expr* ops[] = {u.operand.get()};
      return gen_until_nothing(ops);
    }
    if (u.op == UnaryOp::Plus) return gen(*u.operand, dst);
    Reg a = lower(*u.operand);
    Reg d = need(dst, u.type);
    if (u.op == UnaryOp::Not) {
      e_unary(Op::Not, d, a);
      return;
    }
    switch (u.type->kind()) {
      case TypeKind::Int: e_unary(Op::NegI32, d, a); break;
      case TypeKind::Long: e_unary(Op::NegI64, d, a); break;
      default: e_unary(Op::NegF64, d, a); break;
    }
  }

  // dst = a <op> rhs, where `a` is already evaluated. `t` is the operand type.
  void emit_binop(Op op, Reg dst, Reg a, Expr& rhs) {
    int64_t imm = 0;
    if (literal_imm(rhs, imm)) {
      e_binary_imm(op, dst, a, imm);
      return;
    }
    Reg b = lower(rhs);
    e_binary(op, dst, a, b);
  }

  // Evaluates the left operand; copies it if the right operand may assign it.
  Reg lower_lhs(Expr& lhs, const Expr& rhs) {
    Reg a = lower(lhs);
    if (rhs.mutates && is_var(a)) {
      Reg t = temp(lhs.type);
      e_mov(t, a);
      a = t;
    }
    return a;
  }

  void gen_binary(BinaryExpr& b, Reg dst) {
    if (b.type->is_nothing()) {
      if (auto* r = b.rhs->as<RangeExpr>()) {
        Expr* ops[] = {b.lhs.get(), r->start.get(), r->end.get()};
        return gen_until_nothing(ops);
      }
      Expr* ops[] = {b.lhs.get(), b.rhs.get()};
      return gen_until_nothing(ops);
    }
    switch (b.op) {
      case BinaryOp::AndAnd:
      case BinaryOp::OrOr:
      case BinaryOp::In:
      case BinaryOp::NotIn: return gen_bool_via_branches(b, dst);
      default: break;
    }
    Reg a = lower_lhs(*b.lhs, *b.rhs);
    emit_binop(arith_op(b.op, b.lhs->type->kind()), need(dst, b.type), a, *b.rhs);
  }

  // Materializes a Boolean computed by jumping code.
  void gen_bool_via_branches(Expr& e, Reg dst) {
    BlockId t = new_block("true"), f = new_block("false"), join = new_block("bool");
    lower_cond(e, t, f);
    switch_to(t);
    if (dst != kNoReg) e_const(dst, e.type, 1);
    emit_jmp(join);
    switch_to(f);
    if (dst != kNoReg) e_const(dst, e.type, 0);
    emit_jmp(join);
    switch_to(join);
  }

  void gen_incdec(IncDecExpr& e, Reg dst) {
    const VarSym* v = e.target->as<NameExpr>()->sym;
    Reg r = lookup(v);
    if (!e.prefix) e_mov(dst, r);
    Op op = arith_op(e.increment ? BinaryOp::Add : BinaryOp::Sub, v->type->kind());
    int64_t one = v->type->is(TypeKind::Double) ? std::bit_cast<int64_t>(1.0) : 1;
    e_binary_imm(op, r, r, one);
    if (e.prefix) e_mov(dst, r);
  }

  void gen_call(CallExpr& c, Reg dst) {
    std::vector<Expr*> args;
    for (auto& a : c.args) args.push_back(a.get());
    for (Expr* a : args)
      if (a->type->is_nothing()) return gen_until_nothing(args);
    std::vector<Reg> regs = lower_operands(args);
    Reg d = kNoReg;
    if (!ir_type(c.fn->ret).is_void()) d = dst;  // may stay kNoReg: result dropped
    ensure_open();
    b_.call(d, c.fn->name, std::move(regs));
    if (c.fn->ret->is_nothing()) {
      // A call to a function returning Nothing never returns.
      emit_ret(ret_ir_.is_void() ? kNoReg : zero_reg());
    }
  }

  void gen_member_call(MemberCallExpr& m, Reg dst) {
    std::vector<Expr*> ops{m.receiver.get()};
    for (auto& a : m.args) ops.push_back(a.get());
    if (m.type->is_nothing()) return gen_until_nothing(ops);
    TypeKind rk = m.receiver->type->kind();
    switch (m.builtin) {
      case Builtin::ToInt:
      case Builtin::ToLong:
      case Builtin::ToDouble: {
        TypeKind to = m.type->kind();
        if (rk == to) return gen(*m.receiver, dst);
        Reg a = lower(*m.receiver);
        Op op = Op::Jmp;
        if (rk == TypeKind::Int) op = to == TypeKind::Long ? Op::I32ToI64 : Op::I32ToF64;
        if (rk == TypeKind::Long) op = to == TypeKind::Int ? Op::I64ToI32 : Op::I64ToF64;
        if (rk == TypeKind::Double) op = to == TypeKind::Int ? Op::F64ToI32 : Op::F64ToI64;
        e_unary(op, need(dst, m.type), a);
        return;
      }
      case Builtin::Inv: {
        Reg a = lower(*m.receiver);
        e_binary_imm(rk == TypeKind::Long ? Op::XorI64 : Op::XorI32, need(dst, m.type), a, -1);
        return;
      }
      case Builtin::Not: {
        Reg a = lower(*m.receiver);
        e_unary(Op::Not, need(dst, m.type), a);
        return;
      }
      case Builtin::And:
      case Builtin::Or:
      case Builtin::Xor:
      case Builtin::Shl:
      case Builtin::Shr:
      case Builtin::Ushr: {
        Expr& arg = *m.args[0];
        Reg a = lower_lhs(*m.receiver, arg);
        Op op = bitwise_op(m.builtin, rk);
        bool widen = rk == TypeKind::Long && arg.type->is(TypeKind::Int);  // Long shl Int
        int64_t imm = 0;
        if (widen && !literal_imm(arg, imm)) {
          Reg n = lower(arg);
          Reg w = temp(m.type);
          e_unary(Op::I32ToI64, w, n);
          e_binary(op, need(dst, m.type), a, w);
          return;
        }
        emit_binop(op, need(dst, m.type), a, arg);
        return;
      }
      case Builtin::None: return;
    }
  }

  // Lowers a control-structure body into `dst` (if it has a value).
  void gen_body(Expr& body, Reg dst) { gen(body, has_value(body) ? dst : kNoReg); }

  void gen_if(IfExpr& e, Reg dst) {
    BlockId then_bb = new_block("then");
    BlockId else_bb = e.else_branch ? new_block("else") : 0;
    BlockId end_bb = new_block("endif");
    lower_cond(*e.cond, then_bb, e.else_branch ? else_bb : end_bb);
    switch_to(then_bb);
    gen_body(*e.then_branch, dst);
    emit_jmp(end_bb);
    if (e.else_branch) {
      switch_to(else_bb);
      gen_body(*e.else_branch, dst);
      emit_jmp(end_bb);
    }
    switch_to(end_bb);
  }

  void gen_when(WhenExpr& e, Reg dst) {
    Reg subject = kNoReg;
    const Type* subject_type = nullptr;
    if (e.subject_var) {
      const VarSym* v = e.subject_var->sym;
      subject = var_reg(v);
      gen(*e.subject_var->init, subject);
      subject_type = v->type;
    } else if (e.subject) {
      subject_type = e.subject->type;
      subject = lower(*e.subject);
      bool conds_mutate = false;
      for (auto& br : e.branches)
        for (auto& c : br.conds) conds_mutate = conds_mutate || c.expr->mutates;
      if (conds_mutate && is_var(subject)) {
        Reg t = temp(subject_type);
        e_mov(t, subject);
        subject = t;
      }
    }
    if (subject_type && subject_type->is_nothing()) return;  // subject never completes

    BlockId end_bb = new_block("endwhen");
    for (WhenBranch& br : e.branches) {
      if (br.is_else) {
        gen_body(*br.body, dst);
        emit_jmp(end_bb);
        break;
      }
      BlockId body_bb = new_block("case");
      BlockId next_bb = new_block("next");
      for (std::size_t j = 0; j < br.conds.size(); ++j) {
        WhenCond& c = br.conds[j];
        BlockId fail = j + 1 == br.conds.size() ? next_bb : new_block("or");
        if (c.expr->type->is_nothing()) {
          gen(*c.expr, kNoReg);
        } else if (c.kind == WhenCond::Value) {
          if (subject_type) {
            Reg cond = temp(kit::Type::bool_());
            emit_binop(arith_op(BinaryOp::Eq, subject_type->kind()), cond, subject, *c.expr);
            emit_br(cond, body_bb, fail);
          } else {
            lower_cond(*c.expr, body_bb, fail);
          }
        } else {
          auto& r = *c.expr->as<RangeExpr>();
          bool in = c.kind == WhenCond::In;
          gen_in(subject, r, in ? body_bb : fail, in ? fail : body_bb);
        }
        if (fail != next_bb) switch_to(fail);
      }
      switch_to(body_bb);
      gen_body(*br.body, dst);
      emit_jmp(end_bb);
      switch_to(next_bb);
    }
    switch_to(end_bb);
  }

  void gen_block(BlockExpr& b, Reg dst) {
    for (std::size_t i = 0; i < b.stmts.size(); ++i) {
      Stmt& s = *b.stmts[i];
      if (i + 1 == b.stmts.size() && dst != kNoReg) {
        if (auto* es = s.as<ExprStmt>()) {
          gen(*es->expr, dst);
          continue;
        }
      }
      lower_stmt(s);
    }
  }

  // --- conditions ------------------------------------------------------------------------

  // Branches to `t` if the Boolean `e` is true, else to `f`.
  void lower_cond(Expr& e, BlockId t, BlockId f) {
    if (e.type->is_nothing()) {
      gen(e, kNoReg);
      return;
    }
    if (auto* lit = e.as<BoolLit>()) {
      emit_jmp(lit->value ? t : f);
      return;
    }
    if (auto* u = e.as<UnaryExpr>(); u && u->op == UnaryOp::Not) {
      lower_cond(*u->operand, f, t);
      return;
    }
    if (auto* b = e.as<BinaryExpr>()) {
      switch (b->op) {
        case BinaryOp::AndAnd: {
          BlockId mid = new_block("and");
          lower_cond(*b->lhs, mid, f);
          switch_to(mid);
          lower_cond(*b->rhs, t, f);
          return;
        }
        case BinaryOp::OrOr: {
          BlockId mid = new_block("or");
          lower_cond(*b->lhs, t, mid);
          switch_to(mid);
          lower_cond(*b->rhs, t, f);
          return;
        }
        case BinaryOp::In:
        case BinaryOp::NotIn: {
          auto& r = *b->rhs->as<RangeExpr>();
          Reg x = lower(*b->lhs);
          if (r.mutates && is_var(x)) {
            Reg tmp = temp(b->lhs->type);
            e_mov(tmp, x);
            x = tmp;
          }
          if (b->op == BinaryOp::In) gen_in(x, r, t, f);
          else gen_in(x, r, f, t);
          return;
        }
        default: break;
      }
    }
    std::size_t mark = live_.size();
    Reg c = lower(e);
    release(mark);  // the branch below is the last use
    emit_br(c, t, f);
  }

  // Branches to `t` if `x` lies in the range `r` (no step), else to `f`.
  void gen_in(Reg x, RangeExpr& r, BlockId t, BlockId f) {
    Expr* bounds[] = {r.start.get(), r.end.get()};
    if (r.type->is_nothing()) return gen_until_nothing(bounds);
    // Bounds are evaluated first, in order; literals become immediates.
    std::array<Reg, 2> regs{kNoReg, kNoReg};
    std::array<int64_t, 2> imms{};
    std::array<bool, 2> is_imm{literal_imm(*bounds[0], imms[0]), literal_imm(*bounds[1], imms[1])};
    if (!is_imm[0] && !is_imm[1]) {
      std::vector<Reg> b = lower_operands(bounds);
      regs = {b[0], b[1]};
    } else {
      for (int i = 0; i < 2; ++i)
        if (!is_imm[i]) regs[i] = lower(*bounds[i]);
    }
    TypeKind k = r.start->type->kind();
    // a..b: a <= x <= b;  a until b: a <= x < b;  a downTo b: b <= x <= a.
    int lo = 0, hi = 1;
    BinaryOp hi_op = BinaryOp::Le;
    if (r.range_kind == RangeKind::Until) hi_op = BinaryOp::Lt;
    if (r.range_kind == RangeKind::DownTo) std::swap(lo, hi);
    auto compare = [&](BinaryOp op, int bound, Reg c) {
      if (is_imm[bound]) e_binary_imm(arith_op(op, k), c, x, imms[bound]);
      else e_binary(arith_op(op, k), c, x, regs[bound]);
    };
    BlockId mid = new_block("inrange");
    Reg c = temp(kit::Type::bool_());
    compare(BinaryOp::Ge, lo, c);
    emit_br(c, mid, f);
    switch_to(mid);
    compare(hi_op, hi, c);
    emit_br(c, t, f);
  }

  // --- statements ------------------------------------------------------------------------

  void lower_stmt(Stmt& s) {
    std::size_t mark = live_.size();
    switch (s.kind) {
      case StmtKind::Expr: gen(*static_cast<ExprStmt&>(s).expr, kNoReg); break;
      case StmtKind::VarDecl: {
        auto& v = static_cast<VarDeclStmt&>(s);
        Reg r = var_reg(v.sym);
        gen(*v.init, r);
        break;
      }
      case StmtKind::Assign: lower_assign(static_cast<AssignStmt&>(s)); break;
      case StmtKind::While: lower_while(static_cast<WhileStmt&>(s)); break;
      case StmtKind::DoWhile: lower_do_while(static_cast<DoWhileStmt&>(s)); break;
      case StmtKind::For: lower_for(static_cast<ForStmt&>(s)); break;
    }
    release(mark);
  }

  void lower_assign(AssignStmt& a) {
    const VarSym* v = a.target->as<NameExpr>()->sym;
    Reg r = lookup(v);
    if (!a.op) {
      gen(*a.value, r);
      return;
    }
    if (a.value->type->is_nothing()) {
      gen(*a.value, kNoReg);
      return;
    }
    Reg lhs = r;
    if (a.value->mutates) {
      lhs = temp(v->type);
      e_mov(lhs, r);
    }
    emit_binop(arith_op(*a.op, v->type->kind()), r, lhs, *a.value);
  }

  void lower_while(WhileStmt& w) {
    BlockId cond = new_block("while"), body = new_block("body"), exit = new_block("endwhile");
    switch_to(cond);
    lower_cond(*w.cond, body, exit);
    switch_to(body);
    loops_.push_back({exit, cond});
    gen(*w.body, kNoReg);
    loops_.pop_back();
    emit_jmp(cond);
    switch_to(exit);
  }

  void lower_do_while(DoWhileStmt& w) {
    BlockId body = new_block("do"), cond = new_block("dowhile"), exit = new_block("enddo");
    switch_to(body);
    loops_.push_back({exit, cond});
    gen(*w.body, kNoReg);
    loops_.pop_back();
    switch_to(cond);
    lower_cond(*w.cond, body, exit);
    switch_to(exit);
  }

  // r = x mod c (result in [0, c) for c > 0), in a fresh temp.
  Reg emit_mod(Reg x, Reg c, TypeKind k) {
    Reg r = temp(ir_type_of(k));
    Reg neg = temp(kit::Type::bool_());
    e_binary(arith_op(BinaryOp::Rem, k), r, x, c);
    e_binary_imm(arith_op(BinaryOp::Lt, k), neg, r, 0);
    BlockId fix = new_block("modfix"), done = new_block("moddone");
    emit_br(neg, fix, done);
    switch_to(fix);
    e_binary(arith_op(BinaryOp::Add, k), r, r, c);
    switch_to(done);
    return r;
  }

  static kit::Type ir_type_of(TypeKind k) {
    return k == TypeKind::Long ? kit::Type::i64() : kit::Type::i32();
  }

  // for (i in start..end step s) body
  //
  //   i = start; last = end; [s = step; trap unless s > 0]
  //   if !(i <= last) goto exit          (>= for downTo, < for until)
  //   [until: last = last - 1]
  //   [step: last = the last element actually reached, as in Kotlin's
  //          getProgressionLastElement]
  // body:
  //   ...
  // cont:
  //   if i == last goto exit
  //   i = i + s                           (- for downTo)
  //   goto body
  //
  // Testing `i == last` before stepping means the counter never overflows,
  // even for ranges ending at Int.MAX_VALUE.
  void lower_for(ForStmt& f) {
    auto& r = *f.iterable->as<RangeExpr>();
    TypeKind k = r.start->type->kind();
    kit::Type t = ir_type_of(k);
    bool down = r.range_kind == RangeKind::DownTo;
    if (!f.sym->type->has_value()) {  // a bound never completes
      Expr* ops[] = {r.start.get(), r.end.get(), r.step.get()};
      return gen_until_nothing(std::span<Expr* const>(ops, r.step ? 3 : 2));
    }

    Reg i = var_reg(f.sym);
    gen(*r.start, i);
    Reg last = temp(t);
    gen(*r.end, last);
    Reg step = kNoReg;
    if (r.step) {
      step = temp(t);
      gen(*r.step, step);
      // Kotlin throws IllegalArgumentException for a non-positive step; kit
      // has no exceptions yet, so trap with a division by zero.
      BlockId ok = new_block("stepok"), bad = new_block("badstep");
      Reg c = temp(kit::Type::bool_());
      e_binary_imm(arith_op(BinaryOp::Gt, k), c, step, 0);
      emit_br(c, ok, bad);
      switch_to(bad);
      Reg z = temp(t);
      e_binary_imm(arith_op(BinaryOp::Div, k), z, step, 0);
      switch_to(ok);
    }

    BlockId body = new_block("for"), cont = new_block("forcont"), exit = new_block("endfor");
    bool needs_pre = r.range_kind == RangeKind::Until || r.step;
    BlockId pre = needs_pre ? new_block("forinit") : body;
    Reg c = temp(kit::Type::bool_());
    BinaryOp test = down ? BinaryOp::Ge : r.range_kind == RangeKind::Until ? BinaryOp::Lt : BinaryOp::Le;
    e_binary(arith_op(test, k), c, i, last);
    emit_br(c, pre, exit);
    if (needs_pre) switch_to(pre);
    if (r.range_kind == RangeKind::Until) e_binary_imm(arith_op(BinaryOp::Sub, k), last, last, 1);
    if (r.step) {
      // asc: last = end - mod(mod(end, s) - mod(start, s), s)
      // desc: last = end + mod(mod(start, s) - mod(end, s), s)
      Reg a = emit_mod(down ? i : last, step, k);
      Reg b = emit_mod(down ? last : i, step, k);
      Reg d = temp(t);
      e_binary(arith_op(BinaryOp::Sub, k), d, a, b);
      Reg m = emit_mod(d, step, k);
      e_binary(arith_op(down ? BinaryOp::Add : BinaryOp::Sub, k), last, last, m);
    }
    switch_to(body);
    loops_.push_back({exit, cont});
    gen(*f.body, kNoReg);
    loops_.pop_back();
    switch_to(cont);
    e_binary(arith_op(BinaryOp::Eq, k), c, i, last);
    BlockId inc = new_block("forinc");
    emit_br(c, exit, inc);
    switch_to(inc);
    Op step_op = arith_op(down ? BinaryOp::Sub : BinaryOp::Add, k);
    if (step != kNoReg) e_binary(step_op, i, i, step);
    else e_binary_imm(step_op, i, i, 1);
    emit_jmp(body);
    switch_to(exit);
  }

  const FunSym& fn_;
  FunctionBuilder b_;
  kit::Type ret_ir_;
  bool open_ = false;
  std::unordered_map<const VarSym*, Reg> vars_;
  std::unordered_set<std::string> names_;
  std::vector<bool> is_var_;
  std::vector<kit::Type> temp_type_;
  std::array<std::vector<Reg>, 6> free_;
  std::vector<Reg> live_;
  std::vector<LoopTargets> loops_;
  Reg zero_ = kNoReg;
  int temp_counter_ = 0;
  int label_counter_ = 0;
  std::size_t num_blocks_ = 0;
  std::vector<bool> visited_;
  std::vector<BlockId> order_;
};

}  // namespace

std::optional<Module> lower_program(const Program& program, Diagnostics& diags) {
  Module m;
  for (const FunSym& fn : program.funs) {
    try {
      m.functions.push_back(FnLowerer(fn).run());
    } catch (const TooLarge&) {
      diags.error(fn.decl->loc, std::format("function '{}' is too large to compile", fn.name));
      return std::nullopt;
    }
  }
  if (auto linked = m.link(); !linked) {
    diags.error({}, std::format("internal error: {}", linked.error()));
    return std::nullopt;
  }
  return m;
}

}  // namespace kit::front
