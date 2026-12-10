// AST -> kit IR.
//
// Every local variable gets its own register. Expression temporaries come
// from a per-type pool and are recycled at statement boundaries (a stack
// discipline: temps allocated during a statement are released when it ends).
// Control flow is built from basic blocks; `&&`, `||`, `!` and `in` in
// conditions are lowered to branches ("jumping code"). Code after a
// terminator (e.g. after `return`) goes into a fresh unreachable block so
// every block stays well-formed.
//
// Classes: each class becomes an IR class whose fields are its properties
// (constructor properties first, then body properties, in source order).
// The constructor is the IR function `C.init(params): ref<C>`, which
// allocates with `new`, stores the constructor properties, runs the body's
// property initializers and init blocks in source order, and returns the
// object. A method `m` is the IR function `C.m(this: ref<C>, params)`;
// calls are direct (classes are final). `T` and `T?` have the same IR type;
// null checks are `eq.ref` against a register holding null.

#include "front/lower.h"

#include <array>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "ir/builder.h"

namespace kit::front {

kit::Type ir_type(const Type* t) {
  switch (t->kind()) {
    case TypeKind::Int:
    case TypeKind::Byte:
    case TypeKind::Char: return kit::Type::i32();
    case TypeKind::Long: return kit::Type::i64();
    case TypeKind::Double: return kit::Type::f64();
    case TypeKind::Boolean: return kit::Type::bool_();
    case TypeKind::String: return kit::Type::ref_string();
    case TypeKind::Class: return kit::Type::ref_class(t->cls()->name);
    case TypeKind::Array: {
      const Type* e = t->elem();
      return kit::Type::ref_array(e->is(TypeKind::Byte) ? kit::Type::u8() : ir_type(e));
    }
    case TypeKind::Null: return kit::Type::ref();
    default: return kit::Type::void_();
  }
}

namespace {

kit::Type storage_type(const Type* t) { return t->is(TypeKind::Byte) ? kit::Type::u8() : ir_type(t); }

struct TooLarge {};

// Leave a little headroom below the IR's 16-bit limits for fix-up registers.
constexpr std::size_t kRegLimit = kMaxRegs - 16;
constexpr std::size_t kBlockLimit = kMaxBlocks - 16;

Op arith_op(BinaryOp op, TypeKind k) {
  switch (k) {
    case TypeKind::Int:
    case TypeKind::Byte:
    case TypeKind::Char:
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

// Opcode families indexed by storage kind (I32, I64, F64, Bool, U8, Ref).
Op storage_op(kit::Type storage, std::array<Op, 6> ops) {
  switch (storage.kind) {
    case kit::TypeKind::I32: return ops[0];
    case kit::TypeKind::I64: return ops[1];
    case kit::TypeKind::F64: return ops[2];
    case kit::TypeKind::Bool: return ops[3];
    case kit::TypeKind::U8: return ops[4];
    default: return ops[5];
  }
}
Op field_load_op(kit::Type t) {
  return storage_op(t, {Op::FieldLoadI32, Op::FieldLoadI64, Op::FieldLoadF64, Op::FieldLoadBool, Op::FieldLoadU8,
                        Op::FieldLoadRef});
}
Op field_store_op(kit::Type t) {
  return storage_op(t, {Op::FieldStoreI32, Op::FieldStoreI64, Op::FieldStoreF64, Op::FieldStoreBool,
                        Op::FieldStoreU8, Op::FieldStoreRef});
}
Op array_new_op(kit::Type t) {
  return storage_op(t, {Op::ArrayNewI32, Op::ArrayNewI64, Op::ArrayNewF64, Op::ArrayNewBool, Op::ArrayNewU8,
                        Op::ArrayNewRef});
}
Op array_load_op(kit::Type t) {
  return storage_op(t, {Op::ArrayLoadI32, Op::ArrayLoadI64, Op::ArrayLoadF64, Op::ArrayLoadBool, Op::ArrayLoadU8,
                        Op::ArrayLoadRef});
}
Op array_store_op(kit::Type t) {
  return storage_op(t, {Op::ArrayStoreI32, Op::ArrayStoreI64, Op::ArrayStoreF64, Op::ArrayStoreBool,
                        Op::ArrayStoreU8, Op::ArrayStoreRef});
}
Op global_load_op(kit::Type t) {
  return storage_op(t, {Op::GlobalLoadI32, Op::GlobalLoadI64, Op::GlobalLoadF64, Op::GlobalLoadBool,
                        Op::GlobalLoadU8, Op::GlobalLoadRef});
}
Op global_store_op(kit::Type t) {
  return storage_op(t, {Op::GlobalStoreI32, Op::GlobalStoreI64, Op::GlobalStoreF64, Op::GlobalStoreBool,
                        Op::GlobalStoreU8, Op::GlobalStoreRef});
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
  if (const auto* c = e.as<CharLit>()) {
    imm = static_cast<int32_t>(c->value);
    return true;
  }
  return false;
}

// A safe call `r?.m` or `r?.m(...)`.
bool is_safe_access(const Expr& e) {
  if (const auto* m = e.as<MemberExpr>()) return m->safe;
  if (const auto* m = e.as<MemberCallExpr>()) return m->safe;
  return false;
}

Expr& receiver_of(Expr& e) {
  if (auto* m = e.as<MemberExpr>()) return *m->receiver;
  return *e.as<MemberCallExpr>()->receiver;
}

class FnLowerer {
 public:
  FnLowerer(const Program& prog, const FunSym& fn)
      : prog_(prog), fn_(&fn), b_(fn.ir_name, ir_type(fn.ret)), ret_ir_(ir_type(fn.ret)) {}
  FnLowerer(const Program& prog, std::string init_name)
      : prog_(prog), fn_(nullptr), b_(std::move(init_name), kit::Type::void_()), ret_ir_(kit::Type::void_()) {}

  Function run_init(const std::vector<const GlobalSym*>& globals) {
    BlockId entry = b_.block("entry");
    ++num_blocks_;
    at(entry);
    for (const GlobalSym* g : globals) {
      std::size_t mark = live_.size();
      if (g->enum_owner && !g->is_enum_entries_array) {
        const ClassSym& c = *g->enum_owner;
        auto& entry_decl = c.decl->enum_entries[g->enum_ordinal];
        std::vector<Expr*> arg_ptrs;
        for (auto& a : entry_decl.args) arg_ptrs.push_back(a.get());
        if (any_nothing(entry_decl.args)) {
          gen_until_nothing(arg_ptrs);
        } else {
          Reg name_r = temp(kit::Type::ref_string());
          ensure_open();
          b_.const_str(name_r, entry_decl.name);
          Reg ord_r = temp(kit::Type::i32());
          b_.const_i32(ord_r, static_cast<int32_t>(g->enum_ordinal));
          std::vector<Reg> regs = lower_args({}, {}, entry_decl.args, *c.ctor);
          regs.insert(regs.begin(), ord_r);
          regs.insert(regs.begin(), name_r);
          Reg obj = temp(c.type);
          emit_call(*c.ctor, obj, std::move(regs));
          emit_global_store(g, obj);
        }
      } else if (g->is_enum_entries_array) {
        const ClassSym& c = *g->enum_owner;
        Reg len = temp(kit::Type::i32());
        ensure_open();
        b_.const_i32(len, static_cast<int32_t>(c.enum_entries.size()));
        kit::Type at = ir_type(g->type);
        Reg arr = temp(at);
        e_unary(Op::ArrayNewRef, arr, len);
        Reg elem = temp(c.type);
        for (std::size_t i = 0; i < c.enum_entries.size(); ++i) {
          emit_global_load(elem, c.enum_entries[i]);
          b_.array_store_imm(Op::ArrayStoreRef, arr, static_cast<int32_t>(i), elem);
        }
        emit_global_store(g, arr);
      } else {
        Expr& init = *g->decl->init;
        if (init.type->is_nothing()) {
          gen(init, kNoReg);
        } else {
          Reg v = lower_typed(init, ir_type(g->type));
          emit_global_store(g, v);
        }
      }
      release(mark);
    }
    if (open_) emit_ret(kNoReg);
    return finalize();
  }

  Function run() {
    if (fn_->this_var && !fn_->is_ctor) {
      Reg r = b_.param(unique_name("this"), ir_type(fn_->this_var->type));
      count_reg(r, true);
      vars_[fn_->this_var] = r;
    }
    if (fn_->is_ctor && fn_->owner->is_enum) {
      enum_name_param_ = b_.param(unique_name("name"), kit::Type::ref_string());
      count_reg(enum_name_param_, true);
      enum_ordinal_param_ = b_.param(unique_name("ordinal"), kit::Type::i32());
      count_reg(enum_ordinal_param_, true);
    }
    for (const VarSym* p : fn_->params) {
      Reg r = b_.param(unique_name(p->name), ir_type(p->type));
      count_reg(r, true);
      vars_[p] = r;
    }
    BlockId entry = b_.block("entry");
    ++num_blocks_;
    at(entry);

    if (fn_->is_ctor) {
      lower_ctor();
    } else if (fn_->is_init_body) {
      lower_init_body(this_reg());
      emit_ret(kNoReg);
    } else if (fn_->decl->expr_body) {
      const FunDecl& decl = *fn_->decl;
      std::size_t mark = live_.size();
      if (!ret_ir_.is_void()) {
        Reg r = lower_typed(*decl.body, ret_ir_);
        emit_ret(r);
      } else {
        gen(*decl.body, kNoReg);
        emit_ret(kNoReg);
      }
      release(mark);
    } else {
      gen_block(*fn_->decl->body->as<BlockExpr>(), kNoReg);
      // The checker guarantees that non-Unit functions cannot fall off the end.
      if (open_) emit_ret(ret_ir_.is_void() ? kNoReg : zero_reg());
    }
    return finalize();
  }

 private:
  Function finalize() {
    Function fn = b_.finish();
    layout_blocks(fn);
    // Registers that hold null for the whole function (operands of eq.ref).
    for (const auto& [type, reg] : nulls_)
      fn.blocks[0].instrs.insert(fn.blocks[0].instrs.begin(), Instr{.op = Op::ConstNull, .dst = reg});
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

  std::vector<Reg>& pool(kit::Type t) {
    for (auto& [type, regs] : free_)
      if (type == t) return regs;
    free_.push_back({t, {}});
    return free_.back().second;
  }

  Reg temp(kit::Type t) {
    auto& p = pool(t);
    Reg r;
    if (!p.empty()) {
      r = p.back();
      p.pop_back();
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
      pool(temp_type_[r]).push_back(r);
    }
  }

  Reg zero_reg() {
    if (zero_ == kNoReg) {
      zero_ = b_.reg(unique_name("zero"), ret_ir_);
      count_reg(zero_, false);
    }
    return zero_;
  }

  // A register of type `t` that holds null for the whole function (set by a
  // const.null at the top of the entry block).
  Reg null_reg(kit::Type t = kit::Type::ref()) {
    for (const auto& [type, reg] : nulls_)
      if (type == t) return reg;
    if (is_var_.size() >= kRegLimit) throw TooLarge{};
    Reg r = b_.reg(unique_name("null"), t);
    count_reg(r, false);
    nulls_.push_back({t, r});
    return r;
  }

  Reg this_reg() const { return lookup(fn_->this_var); }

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
      case TypeKind::Int:
      case TypeKind::Byte:
      case TypeKind::Char: b_.const_i32(dst, static_cast<int32_t>(raw)); break;
      case TypeKind::Long: b_.const_i64(dst, raw); break;
      case TypeKind::Double: b_.const_f64(dst, std::bit_cast<double>(raw)); break;
      case TypeKind::Boolean: b_.const_bool(dst, raw != 0); break;
      default:
        if (t->is_ref()) b_.const_null(dst);
        break;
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
  void e_effect(Op op, Reg a) {
    ensure_open();
    b_.effect(op, a);
  }

  // Branches to `is_null` if the ref in `r` is null, else to `not_null`.
  void emit_null_test(Reg r, BlockId is_null, BlockId not_null) {
    Reg c = temp(kit::Type::bool_());
    e_binary(Op::EqRef, c, r, null_reg());
    emit_br(c, is_null, not_null);
  }

  // The failure path of `!!`: a null dereference, which the interpreter
  // reports as a runtime error ("null reference in 'string.len'") with the
  // block label `npe.N` in the stack trace. kit has no exceptions yet.
  void emit_npe() {
    Reg t = temp(kit::Type::i32());
    e_unary(Op::StringLen, t, null_reg(kit::Type::ref_string()));
    open_ = false;  // the block gets a dummy terminator; it is never reached
  }

  // dst = sign-extended low byte of the i32 in `src` (Kotlin's Byte).
  void emit_sign_extend_byte(Reg dst, Reg src) {
    Reg t = temp(kit::Type::i32());
    e_binary_imm(Op::ShlI32, t, src, 24);
    e_binary_imm(Op::ShrI32, dst, t, 24);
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
    if (auto* n = e.as<NameExpr>(); n && n->sym) {
      Reg r = lookup(n->sym);
      if (ir_type(n->type) == ir_type(n->sym->type)) return r;
      Reg t = temp(n->type);
      ensure_open();
      b_.cast(t, r, ir_type(n->type));
      return t;
    }
    if (auto* t = e.as<ThisExpr>()) return lookup(t->sym);
    if (e.as<NullLit>()) return null_reg();
    if (auto* nn = e.as<NotNullExpr>(); nn && is_plain_nullable_ref(*nn->operand)) {
      // `x!!`: the checked value itself, without a copy.
      Reg v = lower(*nn->operand);
      emit_not_null_check(v);
      return v;
    }
    Reg t = temp(e.type);
    gen(e, t);
    return t;
  }

  // A nullable reference that is not a `?.` chain.
  static bool is_plain_nullable_ref(const Expr& e) {
    return e.type->nullable() && e.type->is_ref() && !e.type->is(TypeKind::Null) && !is_safe_access(e);
  }

  // Fails (see emit_npe) if `v` is null.
  void emit_not_null_check(Reg v) {
    BlockId npe = new_block("npe"), ok = new_block("notnull");
    emit_null_test(v, npe, ok);
    at(npe);
    emit_npe();
    at(ok);
  }

  // Like lower(), but the value must have IR type `want`. Differs only for
  // `null` (whose own IR type is the untyped `ref`).
  Reg lower_typed(Expr& e, kit::Type want) {
    if (e.type->is(TypeKind::Null) && want.is_ref()) {
      if (e.as<NullLit>()) return null_reg(want);
      Reg t = temp(want);
      gen(e, t);
      return t;
    }
    return lower(e);
  }

  // Evaluates `es` left to right (as IR types `want`, if given). If a later
  // operand may assign a variable, an earlier operand that is that
  // variable's register is copied first.
  std::vector<Reg> lower_operands(std::span<Expr* const> es, std::span<const kit::Type> want = {}) {
    std::vector<bool> later_mutates(es.size(), false);
    for (std::size_t i = es.size(); i-- > 1;) later_mutates[i - 1] = later_mutates[i] || es[i]->mutates;
    std::vector<Reg> regs;
    for (std::size_t i = 0; i < es.size(); ++i) {
      Reg r = want.empty() ? lower(*es[i]) : lower_typed(*es[i], want[i]);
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
      case ExprKind::BoolLit:
      case ExprKind::CharLit: {
        int64_t raw = 0;
        if (dst != kNoReg && literal_imm(e, raw)) e_const(dst, e.type, raw);
        return;
      }
      case ExprKind::StringLit:
        if (dst != kNoReg) {
          ensure_open();
          b_.const_str(dst, e.as<StringLit>()->value);
        }
        return;
      case ExprKind::NullLit:
        if (dst != kNoReg) e_const(dst, e.type, 0);
        return;
      case ExprKind::This:
        if (dst != kNoReg) e_mov(dst, lookup(e.as<ThisExpr>()->sym));
        return;
      case ExprKind::Name: {
        auto& n = *e.as<NameExpr>();
        if (dst == kNoReg) return;
        if (n.sym) {
          Reg r = lookup(n.sym);
          if (ir_type(n.type) == ir_type(n.sym->type)) e_mov(dst, r);
          else {
            ensure_open();
            b_.cast(dst, r, ir_type(n.type));
          }
        } else if (n.prop) {
          emit_field_load(dst, this_reg(), n.prop);
        } else {
          emit_global_load(dst, n.global);
        }
        return;
      }
      case ExprKind::Super: return;
      case ExprKind::Unary: return gen_unary(static_cast<UnaryExpr&>(e), dst);
      case ExprKind::Binary: return gen_binary(static_cast<BinaryExpr&>(e), dst);
      case ExprKind::IncDec: return gen_incdec(static_cast<IncDecExpr&>(e), dst);
      case ExprKind::Call: return gen_call(static_cast<CallExpr&>(e), dst);
      case ExprKind::MemberCall: return gen_member_call(static_cast<MemberCallExpr&>(e), dst);
      case ExprKind::Member: return gen_member(static_cast<MemberExpr&>(e), dst);
      case ExprKind::Index: return gen_index(static_cast<IndexExpr&>(e), dst);
      case ExprKind::NotNull: return gen_not_null(static_cast<NotNullExpr&>(e), dst);
      case ExprKind::Elvis: return gen_elvis(static_cast<ElvisExpr&>(e), dst);
      case ExprKind::Is: return gen_is(static_cast<IsExpr&>(e), dst);
      case ExprKind::Cast: return gen_cast(static_cast<CastExpr&>(e), dst);
      case ExprKind::Range: return;  // rejected by the checker outside for/in
      case ExprKind::If: return gen_if(static_cast<IfExpr&>(e), dst);
      case ExprKind::When: return gen_when(static_cast<WhenExpr&>(e), dst);
      case ExprKind::Block: return gen_block(static_cast<BlockExpr&>(e), dst);
      case ExprKind::Return: {
        auto& r = static_cast<ReturnExpr&>(e);
        if (r.value && !ret_ir_.is_void()) {
          Reg v = lower_typed(*r.value, ret_ir_);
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
    if (b.op == BinaryOp::Add && b.lhs->type->is(TypeKind::String)) {
      Reg a = lower_lhs(*b.lhs, *b.rhs);
      Reg r = lower(*b.rhs);
      emit_call(*prog_.string_plus_fn, dst, {a, r});
      return;
    }
    if (b.lhs->type->is_ref()) {
      Reg a = lower_lhs(*b.lhs, *b.rhs);
      Reg r = lower(*b.rhs);
      bool eq = b.op == BinaryOp::Eq || b.op == BinaryOp::Identical;
      bool str_eq = (b.op == BinaryOp::Eq || b.op == BinaryOp::Ne) &&
                    b.lhs->type->is(TypeKind::String) && b.rhs->type->is(TypeKind::String) &&
                    prog_.string_equals_fn != nullptr;
      if (str_eq) {
        Reg d = need(dst, b.type);
        emit_call(*prog_.string_equals_fn, d, {a, r});
        if (b.op == BinaryOp::Ne) e_unary(Op::Not, d, d);
        return;
      }
      e_binary(eq ? Op::EqRef : Op::NeRef, need(dst, b.type), a, r);
      return;
    }
    int64_t imm = 0;
    if (literal_imm(*b.lhs, imm) && !literal_imm(*b.rhs, imm)) {
      // `1 + x`, `0 < x`: swap the operands so the literal becomes an
      // immediate (literals have no side effects, so order does not matter).
      std::optional<BinaryOp> swapped;
      switch (b.op) {
        case BinaryOp::Add:
        case BinaryOp::Mul:
        case BinaryOp::Eq:
        case BinaryOp::Ne: swapped = b.op; break;
        case BinaryOp::Lt: swapped = BinaryOp::Gt; break;
        case BinaryOp::Le: swapped = BinaryOp::Ge; break;
        case BinaryOp::Gt: swapped = BinaryOp::Lt; break;
        case BinaryOp::Ge: swapped = BinaryOp::Le; break;
        default: break;
      }
      if (swapped) {
        Reg r = lower(*b.rhs);
        emit_binop(arith_op(*swapped, b.lhs->type->kind()), need(dst, b.type), r, *b.lhs);
        return;
      }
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

  // --- assignable locations ----------------------------------------------------------

  // A local variable, a property of an object, or an array element, with
  // its object / array / index already evaluated.
  struct LValue {
    enum Kind : uint8_t { Local, Field, Global, Elem, Indexed } kind = Local;
    Reg reg = kNoReg;  // Local: the variable; Field: the object; Elem/Indexed: the target
    Reg idx = kNoReg;  // Elem/Indexed: the index, or kNoReg if it is the immediate `imm`
    int64_t imm = 0;
    const PropSym* prop = nullptr;            // Field
    const GlobalSym* global = nullptr;        // Global
    const Type* type = nullptr;               // type of the stored value
    const FunSym* get_fn = nullptr;           // Indexed
    const FunSym* set_fn = nullptr;           // Indexed
    const ClassSym* dispatch_owner = nullptr; // Indexed
  };

  // Evaluates the parts of an assignment target. `later` is evaluated after
  // them (the assigned value); if it may assign a variable used here, that
  // variable is copied first.
  LValue eval_lvalue(Expr& target, const Expr* later) {
    bool later_mutates = later && later->mutates;
    auto stable = [&](Reg r, const Type* t, bool mutated) {
      if (!mutated || !is_var(r)) return r;
      Reg c = temp(t);
      e_mov(c, r);
      return c;
    };
    if (auto* n = target.as<NameExpr>()) {
      if (n->sym) return {LValue::Local, lookup(n->sym), kNoReg, 0, nullptr, nullptr, n->sym->type};
      if (n->prop) return {LValue::Field, this_reg(), kNoReg, 0, n->prop, nullptr, n->type};
      return {LValue::Global, kNoReg, kNoReg, 0, nullptr, n->global, n->global->type};
    }
    if (auto* m = target.as<MemberExpr>()) {
      Reg obj = stable(lower(*m->receiver), m->receiver->type, later_mutates);
      return {LValue::Field, obj, kNoReg, 0, m->prop, nullptr, m->type};
    }
    auto& x = *target.as<IndexExpr>();
    if (x.set_fn) {
      Reg obj = stable(lower(*x.target), x.target->type, later_mutates || x.index->mutates);
      Reg idx = stable(lower_typed(*x.index, ir_type(x.set_fn->params[0]->type)), x.index->type, later_mutates);
      return {LValue::Indexed, obj, idx, 0, nullptr, nullptr, x.type, x.get_fn, x.set_fn, x.dispatch_owner};
    }
    Reg arr = stable(lower(*x.target), x.target->type, later_mutates || x.index->mutates);
    LValue lv{LValue::Elem, arr, kNoReg, 0, nullptr, nullptr, x.type};
    if (!literal_imm(*x.index, lv.imm)) lv.idx = stable(lower(*x.index), x.index->type, later_mutates);
    return lv;
  }

  void emit_field_load(Reg dst, Reg obj, const PropSym* p) {
    ensure_open();
    kit::Type st = storage_type(p->type);
    Reg d = p->type->is(TypeKind::Byte) ? temp(kit::Type::i32()) : dst;
    b_.field_load(field_load_op(st), d, obj, p->owner->name, p->name);
    if (p->type->is(TypeKind::Byte)) emit_sign_extend_byte(dst, d);
  }

  void emit_global_load(Reg dst, const GlobalSym* g) {
    ensure_open();
    kit::Type st = storage_type(g->type);
    Reg d = g->type->is(TypeKind::Byte) ? temp(kit::Type::i32()) : dst;
    b_.global_load(global_load_op(st), d, g->name);
    if (g->type->is(TypeKind::Byte)) emit_sign_extend_byte(dst, d);
  }

  void emit_global_store(const GlobalSym* g, Reg v) {
    ensure_open();
    b_.global_store(global_store_op(storage_type(g->type)), g->name, v);
  }

  void emit_array_load(Reg dst, Reg arr, Reg idx, int64_t imm, const Type* elem) {
    kit::Type storage = elem->is(TypeKind::Byte) ? kit::Type::u8() : ir_type(elem);
    Op op = array_load_op(storage);
    Reg d = elem->is(TypeKind::Byte) ? temp(kit::Type::i32()) : dst;
    if (idx == kNoReg) e_binary_imm(op, d, arr, imm);
    else e_binary(op, d, arr, idx);
    if (elem->is(TypeKind::Byte)) emit_sign_extend_byte(dst, d);
  }

  void load_lvalue(const LValue& lv, Reg dst) {
    switch (lv.kind) {
      case LValue::Local: e_mov(dst, lv.reg); break;
      case LValue::Field: emit_field_load(dst, lv.reg, lv.prop); break;
      case LValue::Global: emit_global_load(dst, lv.global); break;
      case LValue::Elem: emit_array_load(dst, lv.reg, lv.idx, lv.imm, lv.type); break;
      case LValue::Indexed:
        emit_method_call(lv.dispatch_owner, *lv.get_fn, /*is_super=*/false, dst, {lv.reg, lv.idx});
        break;
    }
  }

  void store_lvalue(const LValue& lv, Reg v) {
    ensure_open();
    switch (lv.kind) {
      case LValue::Local: e_mov(lv.reg, v); break;
      case LValue::Field:
        b_.field_store(field_store_op(storage_type(lv.prop->type)), lv.reg, lv.prop->owner->name, lv.prop->name, v);
        break;
      case LValue::Global: emit_global_store(lv.global, v); break;
      case LValue::Elem: {
        kit::Type storage = lv.type->is(TypeKind::Byte) ? kit::Type::u8() : ir_type(lv.type);
        Op op = array_store_op(storage);
        if (lv.idx == kNoReg) b_.array_store_imm(op, lv.reg, static_cast<int32_t>(lv.imm), v);
        else b_.array_store(op, lv.reg, lv.idx, v);
        break;
      }
      case LValue::Indexed:
        emit_method_call(lv.dispatch_owner, *lv.set_fn, /*is_super=*/false, kNoReg, {lv.reg, lv.idx, v});
        break;
    }
  }

  void gen_incdec(IncDecExpr& e, Reg dst) {
    if (e.type->is_nothing()) {
      gen(*e.target, kNoReg);
      return;
    }
    const Type* t = e.type;
    Op op = arith_op(e.increment ? BinaryOp::Add : BinaryOp::Sub, t->kind());
    int64_t one = t->is(TypeKind::Double) ? std::bit_cast<int64_t>(1.0) : 1;
    if (auto* n = e.target->as<NameExpr>(); n && n->sym) {
      Reg r = lookup(n->sym);
      if (!e.prefix) e_mov(dst, r);
      e_binary_imm(op, r, r, one);
      if (e.prefix) e_mov(dst, r);
      return;
    }
    LValue lv = eval_lvalue(*e.target, nullptr);
    Reg old = temp(t);
    load_lvalue(lv, old);
    Reg nw = temp(t);
    e_binary_imm(op, nw, old, one);
    store_lvalue(lv, nw);
    e_mov(dst, e.prefix ? nw : old);
  }

  // --- calls -------------------------------------------------------------------------

  // Evaluates call arguments as the parameters' IR types.
  std::vector<Reg> lower_args(std::vector<Expr*> prefix_exprs, std::vector<kit::Type> prefix_types,
                              std::vector<ExprPtr>& args, const FunSym& fn) {
    std::vector<Expr*> es = std::move(prefix_exprs);
    std::vector<kit::Type> want = std::move(prefix_types);
    for (std::size_t i = 0; i < args.size(); ++i) {
      es.push_back(args[i].get());
      want.push_back(ir_type(fn.params[i]->type));
    }
    return lower_operands(es, want);
  }

  void emit_call(const FunSym& fn, Reg dst, std::vector<Reg> regs) {
    Reg d = kNoReg;
    if (!ir_type(fn.ret).is_void()) d = dst;  // may stay kNoReg: result dropped
    ensure_open();
    b_.call(d, fn.ir_name, std::move(regs));
    if (fn.ret->is_nothing()) {
      // A call to a function returning Nothing never returns.
      emit_ret(ret_ir_.is_void() ? kNoReg : zero_reg());
    }
  }

  static const ClassSym* find_iface_slot_owner(const ClassSym* iface, const std::string& method_name) {
    if (iface->vtable_by_name.contains(method_name)) return iface;
    for (const ClassSym* si : iface->all_interfaces)
      if (si->vtable_by_name.contains(method_name)) return si;
    return iface;
  }

  void emit_method_call(const ClassSym* dispatch_cls, const FunSym& fn, bool is_super, Reg dst,
                        std::vector<Reg> regs) {
    if (is_super || !dispatch_cls) {
      emit_call(fn, dst, std::move(regs));
      return;
    }
    Reg d = !ir_type(fn.ret).is_void() ? dst : kNoReg;
    if (dispatch_cls->is_interface) {
      const ClassSym* slot_owner = find_iface_slot_owner(dispatch_cls, fn.name);
      ensure_open();
      b_.call_iface(d, slot_owner->name, fn.name, std::move(regs));
      if (fn.ret->is_nothing()) emit_ret(ret_ir_.is_void() ? kNoReg : zero_reg());
      return;
    }
    if (auto it = dispatch_cls->vtable_by_name.find(fn.name); it != dispatch_cls->vtable_by_name.end()) {
      if (dispatch_cls->is_inheritable()) {
        ensure_open();
        b_.call_virt(d, dispatch_cls->name, fn.name, std::move(regs));
        if (fn.ret->is_nothing()) emit_ret(ret_ir_.is_void() ? kNoReg : zero_reg());
        return;
      }
      // Final class: devirtualize directly to the concrete slot implementation.
      emit_call(*dispatch_cls->vtable[it->second].impl, dst, std::move(regs));
      return;
    }
    emit_call(fn, dst, std::move(regs));
  }

  static bool any_nothing(const std::vector<ExprPtr>& args) {
    for (const auto& a : args)
      if (a->type->is_nothing()) return true;
    return false;
  }

  void gen_call(CallExpr& c, Reg dst) {
    std::vector<Expr*> args;
    for (auto& a : c.args) args.push_back(a.get());
    if (any_nothing(c.args)) return gen_until_nothing(args);
    if (c.builtin != Builtin::None) return gen_builtin_call(c, dst);
    std::vector<Reg> regs;
    if (c.implicit_this) {
      regs = lower_args({}, {}, c.args, *c.fn);
      regs.insert(regs.begin(), this_reg());
      emit_method_call(fn_->owner, *c.fn, /*is_super=*/false, dst, std::move(regs));
    } else {
      regs = lower_args({}, {}, c.args, *c.fn);
      emit_call(*c.fn, dst, std::move(regs));
    }
  }

  void gen_builtin_call(CallExpr& c, Reg dst) {
    switch (c.builtin) {
      case Builtin::Println: {
        if (c.args.empty()) {
          Reg s = temp(kit::Type::ref_string());
          ensure_open();
          b_.const_str(s, "");
          e_effect(Op::PrintStr, s);
          return;
        }
        Expr& a = *c.args[0];
        const Type* t = a.type;
        if (t->is(TypeKind::Null)) {
          gen(a, kNoReg);
          e_effect(Op::PrintStr, null_reg(kit::Type::ref_string()));
          return;
        }
        Reg v = lower(a);
        Op op = Op::PrintStr;
        switch (t->kind()) {
          case TypeKind::Int:
          case TypeKind::Byte: op = Op::PrintI32; break;
          case TypeKind::Long: op = Op::PrintI64; break;
          case TypeKind::Double: op = Op::PrintF64; break;
          case TypeKind::Boolean: op = Op::PrintBool; break;
          default: break;
        }
        e_effect(op, v);
        return;
      }
      case Builtin::NewArray:
      case Builtin::AllocArray: {
        Reg n = lower(*c.args[0]);
        kit::Type at = ir_type(c.type);
        e_unary(array_new_op(at.element()), need(dst, c.type), n);
        return;
      }
      case Builtin::DefaultValue: {
        if (dst != kNoReg) e_const(dst, c.type, 0);
        return;
      }
      case Builtin::HashOf: {
        Expr& a = *c.args[0];
        const Type* t = a.type;
        if (t->is(TypeKind::Null)) {
          gen(a, kNoReg);
          if (dst != kNoReg) e_const(dst, c.type, 0);
          return;
        }
        Reg v = lower(a);
        Reg d = need(dst, c.type);
        if (t->is(TypeKind::Int) || t->is(TypeKind::Byte) || t->is(TypeKind::Char)) {
          Reg sh = temp(kit::Type::i32());
          e_binary_imm(Op::UshrI32, sh, v, 16);
          e_binary(Op::XorI32, d, v, sh);
        } else if (t->is(TypeKind::Long)) {
          Reg sh = temp(kit::Type::i64());
          e_binary_imm(Op::UshrI64, sh, v, 32);
          Reg x = temp(kit::Type::i64());
          e_binary(Op::XorI64, x, v, sh);
          e_unary(Op::I64ToI32, d, x);
        } else if (t->is(TypeKind::Boolean)) {
          BlockId bt = new_block("htrue"), bf = new_block("hfalse"), join = new_block("hdone");
          emit_br(v, bt, bf);
          switch_to(bt);
          e_const(d, c.type, 1231);
          emit_jmp(join);
          switch_to(bf);
          e_const(d, c.type, 1237);
          emit_jmp(join);
          switch_to(join);
        } else if (t->is(TypeKind::Double)) {
          Reg l = temp(kit::Type::i64());
          e_unary(Op::F64ToI64, l, v);
          Reg sh = temp(kit::Type::i64());
          e_binary_imm(Op::UshrI64, sh, l, 32);
          Reg x = temp(kit::Type::i64());
          e_binary(Op::XorI64, x, l, sh);
          e_unary(Op::I64ToI32, d, x);
        } else if (c.fn) {
          if (t->nullable()) {
            BlockId on_null = new_block("hnull"), non_null = new_block("hval"), join = new_block("hdone");
            emit_null_test(v, on_null, non_null);
            switch_to(on_null);
            e_const(d, c.type, 0);
            emit_jmp(join);
            switch_to(non_null);
            emit_method_call(c.hash_owner, *c.fn, /*is_super=*/false, d, {v});
            emit_jmp(join);
            switch_to(join);
          } else {
            emit_method_call(c.hash_owner, *c.fn, /*is_super=*/false, d, {v});
          }
        } else if (t->is(TypeKind::Class) && t->cls()->is_enum) {
          const PropSym* ord = t->cls()->props_by_name.at("ordinal");
          if (t->nullable()) {
            BlockId on_null = new_block("hnull"), non_null = new_block("hval"), join = new_block("hdone");
            emit_null_test(v, on_null, non_null);
            switch_to(on_null);
            e_const(d, c.type, 0);
            emit_jmp(join);
            switch_to(non_null);
            emit_field_load(d, v, ord);
            emit_jmp(join);
            switch_to(join);
          } else {
            emit_field_load(d, v, ord);
          }
        } else {
          e_const(d, c.type, 0);
        }
        return;
      }
      case Builtin::ArrayOf: {
        const Type* elem = c.type->elem();
        std::vector<Expr*> es;
        std::vector<kit::Type> want;
        for (auto& a : c.args) {
          es.push_back(a.get());
          want.push_back(ir_type(elem));
        }
        std::vector<Reg> vals = lower_operands(es, want);
        Reg len = temp(kit::Type::i32());
        ensure_open();
        b_.const_i32(len, static_cast<int32_t>(c.args.size()));
        kit::Type at = ir_type(c.type);
        Reg arr = temp(at);
        e_unary(array_new_op(at.element()), arr, len);
        Op store = array_store_op(at.element());
        for (std::size_t i = 0; i < vals.size(); ++i) b_.array_store_imm(store, arr, static_cast<int32_t>(i), vals[i]);
        e_mov(dst, arr);
        return;
      }
      default: return;
    }
  }

  // Emits the access `recv.member` / `recv.method(args)` of `e` (a
  // MemberExpr or MemberCallExpr) with the receiver already in `r`.
  void emit_access(Expr& e, Reg r, Reg dst) {
    if (auto* m = e.as<MemberExpr>()) {
      if (dst == kNoReg) return;  // reading a property or a size has no effect
      switch (m->builtin) {
        case Builtin::CharCode: e_mov(dst, r); return;
        case Builtin::StringLength: e_unary(Op::StringLen, dst, r); return;
        case Builtin::ArraySize: e_unary(Op::ArrayLen, dst, r); return;
        case Builtin::ArrayLastIndex: {
          Reg n = temp(kit::Type::i32());
          e_unary(Op::ArrayLen, n, r);
          e_binary_imm(Op::SubI32, dst, n, 1);
          return;
        }
        default: emit_field_load(dst, r, m->prop); return;
      }
    }
    auto& mc = *e.as<MemberCallExpr>();
    std::vector<Expr*> args;
    for (auto& a : mc.args) args.push_back(a.get());
    if (any_nothing(mc.args)) return gen_until_nothing(args);
    bool args_mutate = false;
    for (Expr* a : args) args_mutate = args_mutate || a->mutates;
    if (args_mutate && is_var(r)) {
      Reg t = temp(receiver_of(e).type);
      e_mov(t, r);
      r = t;
    }
    std::vector<Reg> regs = lower_args({}, {}, mc.args, *mc.fn);
    regs.insert(regs.begin(), r);
    emit_method_call(mc.dispatch_owner, *mc.fn, mc.is_super_call, dst, std::move(regs));
  }

  // Evaluates the safe call `e` into `dst`, jumping to `on_null` if its
  // receiver (or any receiver further down a `?.` chain) is null.
  void gen_safe_chain(Expr& e, Reg dst, BlockId on_null) {
    Expr& recv = receiver_of(e);
    Reg r;
    if (is_safe_access(recv)) {
      r = temp(recv.type);
      gen_safe_chain(recv, r, on_null);
    } else {
      r = lower(recv);
    }
    BlockId ok = new_block("nonnull");
    emit_null_test(r, on_null, ok);
    switch_to(ok);
    emit_access(e, r, dst);
  }

  // A safe call used on its own: null if the receiver is null.
  void gen_safe(Expr& e, Reg dst) {
    BlockId on_null = new_block("isnull"), end = new_block("endsafe");
    gen_safe_chain(e, dst, on_null);
    emit_jmp(end);
    switch_to(on_null);
    if (dst != kNoReg) e_const(dst, e.type, 0);
    emit_jmp(end);
    switch_to(end);
  }

  void gen_member(MemberExpr& m, Reg dst) {
    if (m.enum_global) {
      if (dst != kNoReg) emit_global_load(dst, m.enum_global);
      return;
    }
    if (m.type->is_nothing()) {
      Expr* ops[] = {m.receiver.get()};
      return gen_until_nothing(ops);
    }
    if (m.safe) return gen_safe(m, dst);
    Reg r = lower(*m.receiver);
    emit_access(m, r, dst);
  }

  void gen_index(IndexExpr& x, Reg dst) {
    if (x.type->is_nothing()) {
      Expr* ops[] = {x.target.get(), x.index.get()};
      return gen_until_nothing(ops);
    }
    if (x.get_fn) {
      Reg obj = lower_lhs(*x.target, *x.index);
      Reg idx = lower_typed(*x.index, ir_type(x.get_fn->params[0]->type));
      emit_method_call(x.dispatch_owner, *x.get_fn, /*is_super=*/false, dst, {obj, idx});
      return;
    }
    Reg arr = lower_lhs(*x.target, *x.index);
    int64_t imm = 0;
    Reg idx = literal_imm(*x.index, imm) ? kNoReg : lower(*x.index);
    // Load even if the value is unused: an index out of bounds is an error.
    emit_array_load(need(dst, x.type), arr, idx, imm, x.type);
  }

  void gen_not_null(NotNullExpr& e, Reg dst) {
    Expr& op = *e.operand;
    if (e.type->is_nothing()) {  // `null!!` or an operand that never completes
      gen(op, kNoReg);
      if (op.type->is(TypeKind::Null)) emit_npe();
      return;
    }
    if (!op.type->nullable()) return gen(op, dst);
    if (is_plain_nullable_ref(op)) {
      Reg v = lower(op);
      emit_not_null_check(v);
      e_mov(dst, v);
      return;
    }
    // A `?.` chain: a null receiver anywhere in it fails too.
    BlockId npe = new_block("npe"), ok = new_block("notnull");
    Reg v = temp(ir_type(op.type));
    gen_safe_chain(op, v, npe);
    if (op.type->is_nullable_primitive()) emit_jmp(ok);  // `a?.x!!`: only the chain can be null
    else emit_null_test(v, npe, ok);
    at(npe);
    emit_npe();
    at(ok);
    e_mov(dst, v);
  }

  void gen_elvis(ElvisExpr& e, Reg dst) {
    Expr& lhs = *e.lhs;
    if (lhs.type->is_nothing()) return gen(lhs, kNoReg);
    if (lhs.type->is(TypeKind::Null)) {
      gen(lhs, kNoReg);
      return gen(*e.rhs, dst);
    }
    if (lhs.type->is_unit() && is_safe_access(lhs)) {
      BlockId on_null = new_block("elvis"), end = new_block("endelvis");
      gen_safe_chain(lhs, kNoReg, on_null);
      emit_jmp(end);
      switch_to(on_null);
      gen(*e.rhs, dst);
      emit_jmp(end);
      switch_to(end);
      return;
    }
    if (!lhs.type->nullable()) return gen(lhs, dst);  // never null
    BlockId on_null = new_block("elvis"), end = new_block("endelvis");
    Reg v;
    if (lhs.type->is_nullable_primitive()) {  // `a?.x ?: 0`: only the chain can be null
      // The chain writes `dst` only with its last instruction, so it may
      // target `dst` directly.
      v = dst != kNoReg ? dst : temp(ir_type(lhs.type));
      gen_safe_chain(lhs, v, on_null);
    } else {
      if (is_safe_access(lhs)) {
        v = temp(lhs.type);
        gen_safe_chain(lhs, v, on_null);
      } else {
        v = lower(lhs);
      }
      BlockId nn = new_block("nonnull");
      emit_null_test(v, on_null, nn);
      switch_to(nn);
    }
    e_mov(dst, v);
    emit_jmp(end);
    switch_to(on_null);
    gen(*e.rhs, dst);
    emit_jmp(end);
    switch_to(end);
  }

  void emit_is_type(Reg dst, Reg val, const Type* target_type, bool negated) {
    kit::Type target_ir = ir_type(target_type);
    if (target_type->nullable()) {
      Reg is_null = temp(kit::Type::bool_());
      e_binary(Op::EqRef, is_null, val, null_reg());
      Reg is_t = temp(kit::Type::bool_());
      ensure_open();
      b_.is_type(is_t, val, target_ir);
      e_binary(Op::OrBool, dst, is_null, is_t);
    } else {
      ensure_open();
      b_.is_type(dst, val, target_ir);
    }
    if (negated) e_unary(Op::Not, dst, dst);
  }

  void gen_is(IsExpr& e, Reg dst) {
    if (e.type->is_nothing()) {
      gen(*e.operand, kNoReg);
      return;
    }
    Reg v = lower(*e.operand);
    if (dst != kNoReg) emit_is_type(dst, v, e.target_type, e.negated);
  }

  void gen_cast(CastExpr& e, Reg dst) {
    if (e.type->is_nothing()) {
      gen(*e.operand, kNoReg);
      return;
    }
    Reg v = lower(*e.operand);
    kit::Type target_ir = ir_type(e.target_type);
    if (e.safe) {
      BlockId ok_bb = new_block("castok"), fail_bb = new_block("castnull"), end_bb = new_block("endcast");
      Reg ok = temp(kit::Type::bool_());
      ensure_open();
      b_.is_type(ok, v, target_ir);
      emit_br(ok, ok_bb, fail_bb);
      switch_to(ok_bb);
      if (dst != kNoReg) {
        ensure_open();
        b_.cast(dst, v, target_ir);
      }
      emit_jmp(end_bb);
      switch_to(fail_bb);
      if (dst != kNoReg) e_const(dst, e.type, 0);
      emit_jmp(end_bb);
      switch_to(end_bb);
      return;
    }
    if (!e.target_type->nullable() && e.operand->type->nullable()) emit_not_null_check(v);
    Reg d = dst != kNoReg ? dst : temp(target_ir);
    ensure_open();
    b_.cast(d, v, target_ir);
  }

  void gen_member_call(MemberCallExpr& m, Reg dst) {
    if (m.is_super_call) {
      std::vector<Expr*> ops;
      for (auto& a : m.args) ops.push_back(a.get());
      if (m.type->is_nothing()) return gen_until_nothing(ops);
      return emit_access(m, this_reg(), dst);
    }
    std::vector<Expr*> ops{m.receiver.get()};
    for (auto& a : m.args) ops.push_back(a.get());
    if (m.type->is_nothing()) return gen_until_nothing(ops);
    if (m.fn) {
      if (m.safe) return gen_safe(m, dst);
      Reg r = lower(*m.receiver);
      return emit_access(m, r, dst);
    }
    TypeKind rk = m.receiver->type->kind();
    switch (m.builtin) {
      case Builtin::ToInt:
      case Builtin::ToLong:
      case Builtin::ToDouble: {
        TypeKind from = (rk == TypeKind::Byte || rk == TypeKind::Char) ? TypeKind::Int : rk;
        TypeKind to = m.type->kind();
        if (from == to) return gen(*m.receiver, dst);
        Reg a = lower(*m.receiver);
        Op op = Op::Jmp;
        if (from == TypeKind::Int) op = to == TypeKind::Long ? Op::I32ToI64 : Op::I32ToF64;
        if (from == TypeKind::Long) op = to == TypeKind::Int ? Op::I64ToI32 : Op::I64ToF64;
        if (from == TypeKind::Double) op = to == TypeKind::Int ? Op::F64ToI32 : Op::F64ToI64;
        e_unary(op, need(dst, m.type), a);
        return;
      }
      case Builtin::ToChar: return gen(*m.receiver, dst);
      case Builtin::ToByte: {
        if (rk == TypeKind::Byte) return gen(*m.receiver, dst);
        Reg a = lower(*m.receiver);
        if (rk == TypeKind::Long) {
          Reg t = temp(kit::Type::i32());
          e_unary(Op::I64ToI32, t, a);
          a = t;
        }
        emit_sign_extend_byte(need(dst, m.type), a);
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
      default: return;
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
        for (auto& c : br.conds)
          if (c.expr) conds_mutate = conds_mutate || c.expr->mutates;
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
        if (c.kind == WhenCond::Is || c.kind == WhenCond::NotIs) {
          Reg cond = temp(kit::Type::bool_());
          emit_is_type(cond, subject, c.resolved_type, c.kind == WhenCond::NotIs);
          emit_br(cond, body_bb, fail);
        } else if (c.expr->type->is_nothing()) {
          gen(*c.expr, kNoReg);
        } else if (c.kind == WhenCond::Value) {
          if (subject_type) {
            Reg cond = temp(kit::Type::bool_());
            if (subject_type->is(TypeKind::String)) {
              if (c.expr->as<NullLit>()) {
                e_binary(Op::EqRef, cond, subject, null_reg());
              } else {
                Reg rhs = lower(*c.expr);
                emit_call(*prog_.string_equals_fn, cond, {subject, rhs});
              }
            } else if (subject_type->is_ref()) {
              Reg rhs = c.expr->as<NullLit>() ? null_reg() : lower(*c.expr);
              e_binary(Op::EqRef, cond, subject, rhs);
            } else {
              emit_binop(arith_op(BinaryOp::Eq, subject_type->kind()), cond, subject, *c.expr);
            }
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
    if (a.target->type->is_nothing()) {
      gen(*a.target, kNoReg);
      return;
    }
    if (auto* n = a.target->as<NameExpr>(); n && n->sym) {
      const VarSym* v = n->sym;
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
      return;
    }
    // A property or an array element: evaluate the object / array and
    // index, then the value, then store.
    LValue lv = eval_lvalue(*a.target, a.value.get());
    if (!a.op) {
      if (a.value->type->is_nothing()) return gen(*a.value, kNoReg);
      Reg v = lower_typed(*a.value, ir_type(lv.type));
      store_lvalue(lv, v);
      return;
    }
    Reg t = temp(lv.type);
    load_lvalue(lv, t);
    if (a.value->type->is_nothing()) return gen(*a.value, kNoReg);
    emit_binop(arith_op(*a.op, lv.type->kind()), t, t, *a.value);
    store_lvalue(lv, t);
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

  void lower_for(ForStmt& f) {
    if (!f.sym->type->has_value()) {  // the iterable never completes
      if (auto* r = f.iterable->as<RangeExpr>()) {
        Expr* ops[] = {r->start.get(), r->end.get(), r->step.get()};
        return gen_until_nothing(std::span<Expr* const>(ops, r->step ? 3 : 2));
      }
      if (auto* m = f.iterable->as<MemberExpr>(); m && m->builtin == Builtin::ArrayIndices)
        return gen(*m->receiver, kNoReg);
      return gen(*f.iterable, kNoReg);
    }
    if (f.iterable->as<RangeExpr>()) return lower_for_range(f);
    if (f.iter_size_fn) return lower_for_list(f);
    lower_for_array(f);
  }

  // for (x in list):
  //   col = list; len = col.size(); i = 0
  //   while (i < len) { x = col.get(i); body; i++ }
  void lower_for_list(ForStmt& f) {
    Reg col = temp(f.iterable->type);
    gen(*f.iterable, col);
    Reg len = temp(kit::Type::i32());
    emit_method_call(f.iter_owner, *f.iter_size_fn, /*is_super=*/false, len, {col});
    Reg i = temp(kit::Type::i32());
    Reg x = var_reg(f.sym);
    ensure_open();
    b_.const_i32(i, 0);
    BlockId test = new_block("for"), body = new_block("forbody"), cont = new_block("forcont"),
            exit = new_block("endfor");
    switch_to(test);
    Reg c = temp(kit::Type::bool_());
    e_binary(Op::LtI32, c, i, len);
    emit_br(c, body, exit);
    switch_to(body);
    emit_method_call(f.iter_owner, *f.iter_get_fn, /*is_super=*/false, x, {col, i});
    loops_.push_back({exit, cont});
    gen(*f.body, kNoReg);
    loops_.pop_back();
    switch_to(cont);
    e_binary_imm(Op::AddI32, i, i, 1);
    emit_jmp(test);
    switch_to(exit);
  }

  // for (x in array) / for (i in array.indices)
  //
  //   arr = array; len = array.len arr; i = 0
  // test:
  //   if !(i < len) goto exit
  //   x = arr[i]
  //   body
  // cont:
  //   i = i + 1; goto test
  void lower_for_array(ForStmt& f) {
    auto* m = f.iterable->as<MemberExpr>();
    bool indices = m && m->builtin == Builtin::ArrayIndices;
    Expr& array = indices ? *m->receiver : *f.iterable;
    Reg arr = temp(array.type);  // evaluated once, even if the body reassigns the variable
    gen(array, arr);
    Reg len = temp(kit::Type::i32());
    e_unary(Op::ArrayLen, len, arr);
    Reg i = indices ? var_reg(f.sym) : temp(kit::Type::i32());
    Reg x = indices ? kNoReg : var_reg(f.sym);
    ensure_open();
    b_.const_i32(i, 0);
    BlockId test = new_block("for"), body = new_block("forbody"), cont = new_block("forcont"),
            exit = new_block("endfor");
    switch_to(test);
    Reg c = temp(kit::Type::bool_());
    e_binary(Op::LtI32, c, i, len);
    emit_br(c, body, exit);
    switch_to(body);
    if (!indices) emit_array_load(x, arr, i, 0, f.sym->type);
    loops_.push_back({exit, cont});
    gen(*f.body, kNoReg);
    loops_.pop_back();
    switch_to(cont);
    e_binary_imm(Op::AddI32, i, i, 1);
    emit_jmp(test);
    switch_to(exit);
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
  void lower_for_range(ForStmt& f) {
    auto& r = *f.iterable->as<RangeExpr>();
    TypeKind k = r.start->type->kind();
    kit::Type t = ir_type_of(k);
    bool down = r.range_kind == RangeKind::DownTo;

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

  // --- constructors --------------------------------------------------------------------

  //   this = new C
  //   this.p = p                  for each `val`/`var` constructor parameter
  //   this.q = <initializer>      body properties and init blocks, in source order
  //   ret this
  void lower_init_body(Reg self) {
    const ClassSym& c = *fn_->owner;
    if (c.parent && c.super_args) {
      std::vector<Expr*> arg_ptrs;
      for (auto& a : *c.super_args) arg_ptrs.push_back(a.get());
      if (any_nothing(*c.super_args)) {
        gen_until_nothing(arg_ptrs);
        return;
      }
      std::vector<Reg> regs = lower_args({}, {}, *c.super_args, *c.parent->ctor);
      regs.insert(regs.begin(), self);
      emit_call(*c.parent->init_body, kNoReg, std::move(regs));
    }
    const auto& params = c.decl->params;
    for (std::size_t i = 0; i < params.size(); ++i) {
      if (params[i].kind == CtorParam::Plain) continue;
      const PropSym* p = c.props_by_name.at(params[i].name);
      LValue lv{LValue::Field, self, kNoReg, 0, p, nullptr, p->type};
      store_lvalue(lv, lookup(fn_->params[i]));
    }
    for (const ClassMember& m : c.decl->members) {
      if (m.kind == ClassMember::Property) {
        const PropSym* p = c.props_by_name.at(m.prop->name);
        std::size_t mark = live_.size();
        Expr& init = *m.prop->init;
        if (init.type->is_nothing()) {
          gen(init, kNoReg);
        } else {
          Reg v = lower_typed(init, ir_type(p->type));
          store_lvalue({LValue::Field, self, kNoReg, 0, p, nullptr, p->type}, v);
        }
        release(mark);
      } else if (m.kind == ClassMember::Init) {
        gen_block(*m.init, kNoReg);
      }
    }
  }

  void lower_ctor() {
    const ClassSym& c = *fn_->owner;
    Reg self = b_.reg(unique_name("this"), ir_type(c.type));
    count_reg(self, true);
    vars_[fn_->this_var] = self;
    b_.new_object(self, c.name);
    if (c.init_body) {
      std::vector<Reg> regs;
      regs.reserve(1 + fn_->params.size());
      regs.push_back(self);
      for (const VarSym* p : fn_->params) regs.push_back(lookup(p));
      emit_call(*c.init_body, kNoReg, std::move(regs));
      emit_ret(self);
      return;
    }
    if (c.is_enum) {
      const PropSym* np = c.props_by_name.at("name");
      const PropSym* op = c.props_by_name.at("ordinal");
      store_lvalue({LValue::Field, self, kNoReg, 0, np, nullptr, np->type}, enum_name_param_);
      store_lvalue({LValue::Field, self, kNoReg, 0, op, nullptr, op->type}, enum_ordinal_param_);
    }
    lower_init_body(self);
    emit_ret(self);
  }

  const Program& prog_;
  const FunSym* fn_;
  FunctionBuilder b_;
  kit::Type ret_ir_;
  bool open_ = false;
  std::unordered_map<const VarSym*, Reg> vars_;
  std::unordered_set<std::string> names_;
  std::vector<bool> is_var_;
  std::vector<kit::Type> temp_type_;
  std::vector<std::pair<kit::Type, std::vector<Reg>>> free_;
  std::vector<std::pair<kit::Type, Reg>> nulls_;
  std::vector<Reg> live_;
  std::vector<LoopTargets> loops_;
  Reg zero_ = kNoReg;
  Reg enum_name_param_ = kNoReg;
  Reg enum_ordinal_param_ = kNoReg;
  int temp_counter_ = 0;
  int label_counter_ = 0;
  std::size_t num_blocks_ = 0;
  std::vector<bool> visited_;
  std::vector<BlockId> order_;
};

// Reachability analysis for dead-code shaking of stdlib declarations.
// All user (non-stdlib) declarations are roots; stdlib classes, globals and
// functions are emitted only when reachable from user code.
class Reachability {
 public:
  explicit Reachability(const Program& p) : p_(p) {}

  void run() {
    for (const GlobalSym& g : p_.globals)
      if (!p_.is_stdlib(g.loc.file)) mark_global(&g);
    for (const ClassSym& c : p_.classes) {
      if (!p_.is_stdlib(c.file_id)) {
        mark_class(&c);
        if (c.ctor) mark_fun(c.ctor);
        for (const auto& [name, m] : c.methods) mark_fun(m);
      }
    }
    for (const FunSym& fn : p_.funs)
      if (!fn.owner && !p_.is_stdlib(fn.file_id)) mark_fun(&fn);

    while (!fun_queue_.empty() || !global_queue_.empty()) {
      while (!global_queue_.empty()) {
        const GlobalSym* g = global_queue_.back();
        global_queue_.pop_back();
        mark_type(g->type);
        if (g->decl && g->decl->init) {
          walk_expr(*g->decl->init);
        } else if (g->enum_owner) {
          mark_class(g->enum_owner);
          mark_fun(g->enum_owner->ctor);
          if (g->is_enum_entries_array) {
            for (const GlobalSym* e : g->enum_owner->enum_entries) mark_global(e);
          } else {
            for (const auto& a : g->enum_owner->decl->enum_entries[g->enum_ordinal].args) walk_expr(*a);
          }
        }
      }
      while (!fun_queue_.empty()) {
        const FunSym* fn = fun_queue_.back();
        fun_queue_.pop_back();
        mark_type(fn->ret);
        for (const VarSym* p : fn->params) mark_type(p->type);
        if (fn->owner) mark_class(fn->owner);
        if (fn->is_ctor || fn->is_init_body) {
          if (fn->owner->parent && fn->owner->super_args) {
            mark_fun(fn->owner->parent->init_body);
            for (const auto& a : *fn->owner->super_args) walk_expr(*a);
          }
          for (const ClassMember& m : fn->owner->decl->members) {
            if (m.kind == ClassMember::Property && m.prop->init) walk_expr(*m.prop->init);
            else if (m.kind == ClassMember::Init && m.init) walk_expr(*m.init);
          }
        } else if (!fn->is_external && !fn->is_abstract && fn->decl && fn->decl->body) {
          walk_expr(*fn->decl->body);
        }
      }
    }
  }

  bool has_class(const ClassSym* c) const { return classes_.contains(c); }
  bool has_fun(const FunSym* f) const { return funs_.contains(f); }
  bool has_global(const GlobalSym* g) const { return globals_.contains(g); }

  static const FunSym* find_iface_impl(const ClassSym* c, const ClassSym* iface, const VSlotSym& ivs) {
    for (const ClassSym* cur = c; cur; cur = cur->parent) {
      if (auto it = cur->methods.find(ivs.name); it != cur->methods.end()) return it->second;
    }
    if (ivs.impl && !ivs.impl->is_abstract) return ivs.impl;
    for (const ClassSym* si : c->all_interfaces) {
      if (si == iface) continue;
      if (auto it = si->methods.find(ivs.name); it != si->methods.end() && !it->second->is_abstract)
        return it->second;
    }
    return nullptr;
  }

 private:

  void mark_class(const ClassSym* c) {
    if (!c || !classes_.insert(c).second) return;
    if (c->parent) mark_class(c->parent);
    if (c->init_body) mark_fun(c->init_body);
    for (const ClassSym* iface : c->interfaces) mark_class(iface);
    for (const ClassSym* iface : c->all_interfaces) mark_class(iface);
    for (const PropSym* p : c->props) mark_type(p->type);
    for (const VSlotSym& vs : c->vtable) {
      if (vs.decl) {
        mark_type(vs.decl->ret);
        for (const VarSym* p : vs.decl->params) mark_type(p->type);
      }
      if (!c->is_interface && vs.impl && !vs.impl->is_abstract) mark_fun(vs.impl);
    }
    if (!c->is_interface) {
      for (const ClassSym* iface : c->all_interfaces) {
        for (const VSlotSym& ivs : iface->vtable) {
          if (const FunSym* imp = find_iface_impl(c, iface, ivs); imp && !imp->is_abstract) mark_fun(imp);
        }
      }
    }
  }
  void mark_fun(const FunSym* f) {
    if (!f || !funs_.insert(f).second) return;
    fun_queue_.push_back(f);
  }
  void mark_global(const GlobalSym* g) {
    if (!g || !globals_.insert(g).second) return;
    global_queue_.push_back(g);
  }
  void mark_type(const Type* t) {
    if (!t) return;
    while (t->is(TypeKind::Array)) t = t->elem();
    if (t->is(TypeKind::Class)) mark_class(t->cls());
    else if (t->is(TypeKind::String) && p_.string_class) mark_class(p_.string_class);
  }

  void walk_stmt(const Stmt& s) {
    switch (s.kind) {
      case StmtKind::Expr: walk_expr(*static_cast<const ExprStmt&>(s).expr); break;
      case StmtKind::VarDecl: {
        const auto& v = static_cast<const VarDeclStmt&>(s);
        if (v.sym) mark_type(v.sym->type);
        walk_expr(*v.init);
        break;
      }
      case StmtKind::Assign: {
        const auto& a = static_cast<const AssignStmt&>(s);
        walk_expr(*a.target);
        walk_expr(*a.value);
        break;
      }
      case StmtKind::While: {
        const auto& w = static_cast<const WhileStmt&>(s);
        walk_expr(*w.cond);
        walk_expr(*w.body);
        break;
      }
      case StmtKind::DoWhile: {
        const auto& w = static_cast<const DoWhileStmt&>(s);
        walk_expr(*w.body);
        walk_expr(*w.cond);
        break;
      }
      case StmtKind::For: {
        const auto& f = static_cast<const ForStmt&>(s);
        if (f.sym) mark_type(f.sym->type);
        if (f.iter_size_fn && !f.iter_size_fn->is_abstract) mark_fun(f.iter_size_fn);
        if (f.iter_get_fn && !f.iter_get_fn->is_abstract) mark_fun(f.iter_get_fn);
        if (f.iter_owner) mark_class(f.iter_owner);
        walk_expr(*f.iterable);
        walk_expr(*f.body);
        break;
      }
    }
  }

  void walk_expr(const Expr& e) {
    mark_type(e.type);
    switch (e.kind) {
      case ExprKind::Name: {
        const auto& n = static_cast<const NameExpr&>(e);
        if (n.global) mark_global(n.global);
        if (n.prop) mark_class(n.prop->owner);
        break;
      }
      case ExprKind::Unary: walk_expr(*static_cast<const UnaryExpr&>(e).operand); break;
      case ExprKind::Binary: {
        const auto& b = static_cast<const BinaryExpr&>(e);
        walk_expr(*b.lhs);
        walk_expr(*b.rhs);
        if (b.op == BinaryOp::Add && b.lhs->type->is(TypeKind::String)) mark_fun(p_.string_plus_fn);
        if ((b.op == BinaryOp::Eq || b.op == BinaryOp::Ne) && b.lhs->type->is(TypeKind::String) &&
            b.rhs->type->is(TypeKind::String))
          mark_fun(p_.string_equals_fn);
        break;
      }
      case ExprKind::IncDec: walk_expr(*static_cast<const IncDecExpr&>(e).target); break;
      case ExprKind::Call: {
        const auto& c = static_cast<const CallExpr&>(e);
        if (c.fn && !c.fn->is_abstract) mark_fun(c.fn);
        if (c.hash_owner) mark_class(c.hash_owner);
        for (const auto& a : c.args) walk_expr(*a);
        break;
      }
      case ExprKind::MemberCall: {
        const auto& m = static_cast<const MemberCallExpr&>(e);
        if (!m.is_super_call) walk_expr(*m.receiver);
        if (m.fn && !m.fn->is_abstract) mark_fun(m.fn);
        if (m.dispatch_owner) mark_class(m.dispatch_owner);
        for (const auto& a : m.args) walk_expr(*a);
        break;
      }
      case ExprKind::Member: {
        const auto& m = static_cast<const MemberExpr&>(e);
        if (m.enum_global) {
          mark_global(m.enum_global);
        } else {
          walk_expr(*m.receiver);
          if (m.prop) mark_class(m.prop->owner);
        }
        break;
      }
      case ExprKind::Index: {
        const auto& x = static_cast<const IndexExpr&>(e);
        walk_expr(*x.target);
        walk_expr(*x.index);
        if (x.get_fn && !x.get_fn->is_abstract) mark_fun(x.get_fn);
        if (x.set_fn && !x.set_fn->is_abstract) mark_fun(x.set_fn);
        if (x.dispatch_owner) mark_class(x.dispatch_owner);
        break;
      }
      case ExprKind::NotNull: walk_expr(*static_cast<const NotNullExpr&>(e).operand); break;
      case ExprKind::Elvis: {
        const auto& x = static_cast<const ElvisExpr&>(e);
        walk_expr(*x.lhs);
        walk_expr(*x.rhs);
        break;
      }
      case ExprKind::Is: {
        const auto& ie = static_cast<const IsExpr&>(e);
        walk_expr(*ie.operand);
        mark_type(ie.target_type);
        break;
      }
      case ExprKind::Cast: {
        const auto& ce = static_cast<const CastExpr&>(e);
        walk_expr(*ce.operand);
        mark_type(ce.target_type);
        break;
      }
      case ExprKind::Range: {
        const auto& r = static_cast<const RangeExpr&>(e);
        walk_expr(*r.start);
        walk_expr(*r.end);
        if (r.step) walk_expr(*r.step);
        break;
      }
      case ExprKind::If: {
        const auto& i = static_cast<const IfExpr&>(e);
        walk_expr(*i.cond);
        walk_expr(*i.then_branch);
        if (i.else_branch) walk_expr(*i.else_branch);
        break;
      }
      case ExprKind::When: {
        const auto& w = static_cast<const WhenExpr&>(e);
        const Type* st = nullptr;
        if (w.subject) {
          walk_expr(*w.subject);
          st = w.subject->type;
        }
        if (w.subject_var) {
          walk_stmt(*w.subject_var);
          if (w.subject_var->sym) st = w.subject_var->sym->type;
        }
        if (st && st->is(TypeKind::String)) mark_fun(p_.string_equals_fn);
        for (const auto& br : w.branches) {
          for (const auto& c : br.conds) {
            if (c.kind == WhenCond::Is || c.kind == WhenCond::NotIs) mark_type(c.resolved_type);
            else if (c.expr) walk_expr(*c.expr);
          }
          walk_expr(*br.body);
        }
        break;
      }
      case ExprKind::Block:
        for (const auto& s : static_cast<const BlockExpr&>(e).stmts) walk_stmt(*s);
        break;
      case ExprKind::Return:
        if (const auto& v = static_cast<const ReturnExpr&>(e).value) walk_expr(*v);
        break;
      default: break;
    }
  }

  const Program& p_;
  std::unordered_set<const ClassSym*> classes_;
  std::unordered_set<const FunSym*> funs_;
  std::unordered_set<const GlobalSym*> globals_;
  std::vector<const FunSym*> fun_queue_;
  std::vector<const GlobalSym*> global_queue_;
};

}  // namespace

std::optional<Module> lower_program(const Program& program, Diagnostics& diags) {
  Reachability reach(program);
  reach.run();

  Module m;
  std::vector<const GlobalSym*> emitted_globals;
  auto emit_global = [&](const GlobalSym& g) {
    if (!reach.has_global(&g)) return;
    m.globals.push_back({g.name, storage_type(g.type)});
    emitted_globals.push_back(&g);
  };
  // Initialize enum singletons first, then enum `entries` arrays, then user top-level properties.
  for (const GlobalSym& g : program.globals)
    if (g.enum_owner && !g.is_enum_entries_array) emit_global(g);
  for (const GlobalSym& g : program.globals)
    if (g.is_enum_entries_array) emit_global(g);
  for (const GlobalSym& g : program.globals)
    if (!g.enum_owner) emit_global(g);
  for (const ClassSym& c : program.classes) {
    if (!reach.has_class(&c)) continue;
    ClassInfo info;
    info.name = c.name;
    info.is_interface = c.is_interface;
    info.is_abstract = c.is_abstract || c.is_sealed;
    if (c.parent) info.parent = c.parent->name;
    if (c.is_interface) {
      for (const ClassSym* si : c.interfaces) info.super_interfaces.push_back(si->name);
    }
    for (const PropSym* p : c.props) info.fields.push_back({p->name, storage_type(p->type)});
    for (const VSlotSym& vs : c.vtable) {
      VMethodInfo vm;
      vm.name = vs.name;
      for (const VarSym* p : vs.decl->params) vm.params.push_back(ir_type(p->type));
      vm.ret = ir_type(vs.decl->ret);
      if (!c.is_interface && vs.impl && !vs.impl->is_abstract) vm.impl = vs.impl->ir_name;
      info.vtable.push_back(std::move(vm));
    }
    if (!c.is_interface) {
      for (const ClassSym* iface : c.all_interfaces) {
        IfaceImplInfo ii;
        ii.iface = iface->name;
        for (const VSlotSym& ivs : iface->vtable) {
          const FunSym* imp = Reachability::find_iface_impl(&c, iface, ivs);
          ii.impls.push_back(imp && !imp->is_abstract ? imp->ir_name : "");
        }
        info.iface_impls.push_back(std::move(ii));
      }
    }
    m.classes.push_back(std::move(info));
  }
  if (!emitted_globals.empty()) {
    try {
      m.functions.push_back(FnLowerer(program, "__kit_init").run_init(emitted_globals));
    } catch (const TooLarge&) {
      diags.error({}, "module initializer '__kit_init' is too large to compile");
      return std::nullopt;
    }
  }
  for (const FunSym& fn : program.funs) {
    if (!reach.has_fun(&fn)) continue;
    if (fn.is_abstract) continue;
    if (fn.is_ctor && (fn.owner->is_abstract || fn.owner->is_sealed || fn.owner->is_interface)) continue;
    if (fn.is_external) {
      std::vector<RegInfo> params;
      for (const VarSym* p : fn.params) params.push_back({p->name, ir_type(p->type)});
      m.functions.push_back(FunctionBuilder::make_extern(fn.ir_name, std::move(params), ir_type(fn.ret)));
      continue;
    }
    try {
      m.functions.push_back(FnLowerer(program, fn).run());
    } catch (const TooLarge&) {
      SourceLoc loc = fn.decl ? fn.decl->loc : fn.owner->decl->loc;
      diags.error(loc, std::format("function '{}' is too large to compile", fn.ir_name));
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
