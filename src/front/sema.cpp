#include "front/sema.h"

#include <cstdint>
#include <format>
#include <unordered_map>
#include <utility>

namespace kit::front {

SourceLoc start_of(const Expr& e) {
  switch (e.kind) {
    case ExprKind::Binary: return start_of(*static_cast<const BinaryExpr&>(e).lhs);
    case ExprKind::Range: return start_of(*static_cast<const RangeExpr&>(e).start);
    case ExprKind::MemberCall: return start_of(*static_cast<const MemberCallExpr&>(e).receiver);
    case ExprKind::IncDec: {
      const auto& i = static_cast<const IncDecExpr&>(e);
      return i.prefix ? e.loc : start_of(*i.target);
    }
    default: return e.loc;
  }
}

namespace {

std::string_view binary_op_text(BinaryOp op) {
  switch (op) {
    case BinaryOp::Add: return "+";
    case BinaryOp::Sub: return "-";
    case BinaryOp::Mul: return "*";
    case BinaryOp::Div: return "/";
    case BinaryOp::Rem: return "%";
    case BinaryOp::Eq: return "==";
    case BinaryOp::Ne: return "!=";
    case BinaryOp::Lt: return "<";
    case BinaryOp::Le: return "<=";
    case BinaryOp::Gt: return ">";
    case BinaryOp::Ge: return ">=";
    case BinaryOp::AndAnd: return "&&";
    case BinaryOp::OrOr: return "||";
    case BinaryOp::In: return "in";
    case BinaryOp::NotIn: return "!in";
  }
  return "?";
}

bool is_arith(BinaryOp op) { return op <= BinaryOp::Rem; }
bool is_compare(BinaryOp op) { return op >= BinaryOp::Lt && op <= BinaryOp::Ge; }

// An integer literal without `L` (whose type is decided by context).
bool is_plain_int_lit(const Expr& e) {
  const auto* lit = e.as<IntLit>();
  return lit && !lit->long_suffix;
}

// Limit on nested on-demand return type inference (f = g(), g = h(), ...).
constexpr int kMaxInferenceDepth = 64;

class Checker {
 public:
  Checker(Program& p, Diagnostics& d) : p_(p), d_(d), tc_(p.types) {}

  bool run() {
    std::size_t errors_before = d_.count();
    declare_functions();
    for (FunSym& fn : p_.funs)
      if (fn.state == FunSym::State::Pending) check_function(fn);
    return d_.count() == errors_before;
  }

 private:
  struct Loop {
    bool has_break = false;
    bool has_continue = false;
  };
  struct FnState {
    FunSym* fn = nullptr;
    std::vector<std::unordered_map<std::string, VarSym*>> scopes;
    std::vector<Loop> loops;
  };

  void error(SourceLoc loc, std::string msg) { d_.error(loc, std::move(msg)); }

  // --- declarations ----------------------------------------------------------------

  const Type* resolve_type(const TypeNode& tn) {
    const Type* t = nullptr;
    if (tn.name == "Int") t = tc_.int_();
    else if (tn.name == "Long") t = tc_.long_();
    else if (tn.name == "Double") t = tc_.double_();
    else if (tn.name == "Boolean") t = tc_.boolean();
    else if (tn.name == "Unit") t = tc_.unit();
    else if (tn.name == "Nothing") t = tc_.nothing();
    if (!t) {
      error(tn.loc, std::format("unresolved type '{}'", tn.name));
      return tc_.error();
    }
    if (tn.nullable) {
      error(tn.loc, "nullable types are not supported yet");
      return tc_.error();
    }
    return t;
  }

  VarSym* new_var(std::string name, const Type* type, bool is_val, SourceLoc loc) {
    p_.vars.push_back({std::move(name), type, is_val, loc});
    return &p_.vars.back();
  }

  void declare_functions() {
    for (auto& decl : p_.file->funs) {
      p_.funs.push_back({});
      FunSym& fn = p_.funs.back();
      fn.name = decl->name;
      fn.decl = decl.get();
      decl->sym = &fn;
      for (const Param& param : decl->params) {
        const Type* t = resolve_type(param.type);
        if (t->is_unit() || t->is_nothing()) {
          error(param.type.loc, std::format("parameters of type {} are not supported", t->name()));
          t = tc_.error();
        }
        fn.params.push_back(new_var(param.name, t, true, param.loc));
      }
      if (decl->ret_type) fn.ret = resolve_type(*decl->ret_type);
      else if (!decl->expr_body) fn.ret = tc_.unit();
      auto [it, inserted] = funs_by_name_.emplace(fn.name, &fn);
      if (!inserted)
        error(decl->loc, std::format("conflicting overloads: function '{}' is already declared "
                                     "(overloading is not supported yet)", fn.name));
    }
  }

  void check_function(FunSym& fn) {
    fn.state = FunSym::State::InProgress;
    FnState st;
    st.fn = &fn;
    FnState* saved = cur_;
    cur_ = &st;

    push_scope();
    for (VarSym* param : fn.params) declare(param);
    FunDecl& decl = *fn.decl;
    if (decl.expr_body) {
      const Type* t = check(*decl.body, fn.ret, true);
      if (!fn.ret) fn.ret = t->is(TypeKind::Range) ? tc_.error() : t;
      else require(*decl.body, fn.ret);
    } else {
      auto& body = *decl.body->as<BlockExpr>();
      const Type* t = check_block(body, nullptr, false, /*new_scope=*/true);
      if (!fn.ret->is_unit() && !fn.ret->is_error() && !t->is_nothing())
        error(body.rbrace, std::format("missing 'return' in function '{}' with return type {}",
                                       fn.name, fn.ret->name()));
    }
    pop_scope();

    cur_ = saved;
    fn.state = FunSym::State::Done;
  }

  // --- scopes --------------------------------------------------------------------------

  void push_scope() { cur_->scopes.emplace_back(); }
  void pop_scope() { cur_->scopes.pop_back(); }

  void declare(VarSym* v) {
    auto [it, inserted] = cur_->scopes.back().emplace(v->name, v);
    if (!inserted) error(v->loc, std::format("conflicting declarations: '{}' is already declared in this scope", v->name));
  }

  VarSym* lookup(const std::string& name) const {
    for (auto it = cur_->scopes.rbegin(); it != cur_->scopes.rend(); ++it) {
      auto f = it->find(name);
      if (f != it->end()) return f->second;
    }
    return nullptr;
  }

  // --- helpers -------------------------------------------------------------------------

  // Checks that `e` (already checked) has type `want`. Error and Nothing are
  // compatible with everything.
  bool require(const Expr& e, const Type* want) {
    const Type* t = e.type;
    if (t == want || t->is_error() || t->is_nothing() || want->is_error()) return true;
    error(start_of(e), std::format("type mismatch: expected {}, found {}", want->name(), t->name()));
    return false;
  }

  // Checks a condition: must be Boolean.
  void check_cond(Expr& e) {
    check(e, tc_.boolean(), true);
    require(e, tc_.boolean());
  }

  // Checks two operands of a binary operator. An integer literal adapts to
  // the other side's type (Kotlin's mixed-type operator overloads, but only
  // for literals): `l + 1` with `l: Long`, `d * 2` with `d: Double`.
  std::pair<const Type*, const Type*> check_operands(Expr& lhs, Expr& rhs) {
    if (is_plain_int_lit(lhs) && !is_plain_int_lit(rhs)) {
      const Type* rt = check(rhs, nullptr, true);
      const Type* lt = check_literal_operand(lhs, rt);
      return {lt, rt};
    }
    const Type* lt = check(lhs, nullptr, true);
    const Type* rt = check_literal_operand(rhs, lt);
    return {lt, rt};
  }

  const Type* check_literal_operand(Expr& e, const Type* other) {
    if (is_plain_int_lit(e) && other && other->is(TypeKind::Double)) {
      allow_int_to_double_ = true;
      const Type* t = check(e, other, true);
      allow_int_to_double_ = false;
      return t;
    }
    return check(e, other && other->is_numeric() ? other : nullptr, true);
  }

  // Result type when an operand is Error (silently Error) or Nothing (the
  // expression never completes). nullptr if neither.
  const Type* poisoned(std::initializer_list<const Type*> ts) const {
    for (const Type* t : ts)
      if (t->is_error()) return tc_.error();
    for (const Type* t : ts)
      if (t->is_nothing()) return tc_.nothing();
    return nullptr;
  }

  const Type* unify(const Type* a, const Type* b, SourceLoc loc, std::string_view what) {
    if (a->is_error() || b->is_error()) return tc_.error();
    if (a->is_nothing()) return b;
    if (b->is_nothing()) return a;
    if (a == b) return a;
    error(loc, std::format("incompatible types in {} branches: {} and {}", what, a->name(), b->name()));
    return tc_.error();
  }

  // --- expressions ---------------------------------------------------------------------

  // Checks `e` and returns its type (also stored in e.type). `expected` is a
  // hint used to type integer literals; callers check compatibility with
  // require(). `used` says whether the value is needed (affects if/when/blocks).
  const Type* check(Expr& e, const Type* expected, bool used) {
    const Type* t = check_inner(e, expected, used);
    e.type = t;
    return t;
  }

  const Type* check_inner(Expr& e, const Type* expected, bool used) {
    switch (e.kind) {
      case ExprKind::IntLit: return check_int_lit(static_cast<IntLit&>(e), expected);
      case ExprKind::DoubleLit: return tc_.double_();
      case ExprKind::BoolLit: return tc_.boolean();
      case ExprKind::Name: return check_name(static_cast<NameExpr&>(e));
      case ExprKind::Unary: return check_unary(static_cast<UnaryExpr&>(e), expected);
      case ExprKind::Binary: return check_binary(static_cast<BinaryExpr&>(e));
      case ExprKind::IncDec: return check_incdec(static_cast<IncDecExpr&>(e));
      case ExprKind::Call: return check_call(static_cast<CallExpr&>(e));
      case ExprKind::MemberCall: return check_member_call(static_cast<MemberCallExpr&>(e));
      case ExprKind::Range: {
        auto& r = static_cast<RangeExpr&>(e);
        check_range(r, true);
        error(r.loc, "ranges can only be used in 'for' loops and 'in' checks (for now)");
        return tc_.error();
      }
      case ExprKind::If: return check_if(static_cast<IfExpr&>(e), expected, used);
      case ExprKind::When: return check_when(static_cast<WhenExpr&>(e), expected, used);
      case ExprKind::Block: {
        // Only control-structure bodies are blocks; a bare `{}` is a lambda (rejected by the parser).
        return check_block(static_cast<BlockExpr&>(e), expected, used, true);
      }
      case ExprKind::Return: return check_return(static_cast<ReturnExpr&>(e));
      case ExprKind::Break:
      case ExprKind::Continue: {
        bool is_break = e.kind == ExprKind::Break;
        if (cur_->loops.empty()) {
          error(e.loc, std::format("'{}' is not allowed outside a loop", is_break ? "break" : "continue"));
        } else if (is_break) {
          cur_->loops.back().has_break = true;
        } else {
          cur_->loops.back().has_continue = true;
        }
        return tc_.nothing();
      }
    }
    return tc_.error();
  }

  const Type* check_int_lit(IntLit& lit, const Type* expected) {
    constexpr uint64_t kI32Max = INT32_MAX, kI64Max = INT64_MAX;
    uint64_t limit32 = lit.negative ? kI32Max + 1 : kI32Max;
    uint64_t limit64 = lit.negative ? kI64Max + 1 : kI64Max;
    std::string text = std::format("{}{}", lit.negative ? "-" : "", lit.magnitude);
    if (lit.long_suffix) {
      if (lit.magnitude > limit64) {
        error(lit.loc, std::format("integer literal {} is out of range for Long", text));
        return tc_.error();
      }
      return tc_.long_();
    }
    if (expected && expected->is(TypeKind::Double) && allow_int_to_double_) return tc_.double_();
    bool want_long = expected && expected->is(TypeKind::Long);
    bool want_int = expected && expected->is(TypeKind::Int);
    if (!want_long && lit.magnitude <= limit32) return tc_.int_();
    if (want_int) {
      error(lit.loc, std::format("integer literal {} is out of range for Int", text));
      return tc_.error();
    }
    if (lit.magnitude > limit64) {
      error(lit.loc, std::format("integer literal {} is out of range for Long", text));
      return tc_.error();
    }
    return tc_.long_();
  }

  const Type* check_name(NameExpr& n) {
    if (VarSym* v = lookup(n.name)) {
      n.sym = v;
      return v->type;
    }
    if (funs_by_name_.contains(n.name))
      error(n.loc, std::format("function '{}' cannot be used as a value (call it with '()')", n.name));
    else
      error(n.loc, std::format("unresolved reference '{}'", n.name));
    return tc_.error();
  }

  const Type* check_unary(UnaryExpr& u, const Type* expected) {
    if (u.op == UnaryOp::Not) {
      const Type* t = check(*u.operand, tc_.boolean(), true);
      u.mutates = u.operand->mutates;
      if (const Type* p = poisoned({t})) return p;
      if (!t->is(TypeKind::Boolean)) {
        error(u.loc, std::format("operator '!' cannot be applied to {}", t->name()));
        return tc_.error();
      }
      return t;
    }
    const Type* t = check(*u.operand, expected, true);
    u.mutates = u.operand->mutates;
    if (const Type* p = poisoned({t})) return p;
    if (!t->is_numeric()) {
      error(u.loc, std::format("operator '{}' cannot be applied to {}", u.op == UnaryOp::Neg ? "-" : "+", t->name()));
      return tc_.error();
    }
    return t;
  }

  const Type* check_binary(BinaryExpr& b) {
    if (b.op == BinaryOp::AndAnd || b.op == BinaryOp::OrOr) {
      check_cond(*b.lhs);
      check_cond(*b.rhs);
      b.mutates = b.lhs->mutates || b.rhs->mutates;
      if (const Type* p = poisoned({b.lhs->type})) return p;
      if (b.lhs->type->is_error() || b.rhs->type->is_error()) return tc_.error();
      return tc_.boolean();
    }
    if (b.op == BinaryOp::In || b.op == BinaryOp::NotIn) {
      auto* r = b.rhs->as<RangeExpr>();
      if (!r) {
        check(*b.lhs, nullptr, true);
        check(*b.rhs, nullptr, true);
        error(start_of(*b.rhs), std::format("the right side of '{}' must be a range (for now)", binary_op_text(b.op)));
        return tc_.error();
      }
      // Kotlin evaluates the subject first, then the range bounds.
      const Type* lt = check(*b.lhs, nullptr, true);
      const Type* elem = check_range(*r, false);
      b.mutates = b.lhs->mutates || b.rhs->mutates;
      if (const Type* p = poisoned({lt, elem})) return p;
      if (lt != elem) {
        error(b.loc, std::format("operator '{}' cannot be applied to {} and {}", binary_op_text(b.op),
                                 lt->name(), r->type->name()));
        return tc_.error();
      }
      return tc_.boolean();
    }

    auto [lt, rt] = check_operands(*b.lhs, *b.rhs);
    b.mutates = b.lhs->mutates || b.rhs->mutates;
    if (const Type* p = poisoned({lt, rt})) return p;
    bool ok = lt == rt && (is_arith(b.op) || is_compare(b.op) ? lt->is_numeric() : lt->has_value());
    if (!ok) {
      error(b.loc, std::format("operator '{}' cannot be applied to {} and {}", binary_op_text(b.op),
                               lt->name(), rt->name()));
      return tc_.error();
    }
    return is_arith(b.op) ? lt : tc_.boolean();
  }

  // Resolves the target of an assignment or ++/--: a `var` local.
  VarSym* check_assign_target(Expr& target, std::string_view what) {
    auto* n = target.as<NameExpr>();
    if (!n) {
      check(target, nullptr, true);
      error(start_of(target), std::format("invalid target for {}", what));
      return nullptr;
    }
    const Type* t = check(target, nullptr, true);
    if (!n->sym || t->is_error()) return nullptr;
    if (n->sym->is_val) {
      error(n->loc, std::format("'{}' is a val and cannot be reassigned", n->name));
      return nullptr;
    }
    return n->sym;
  }

  const Type* check_incdec(IncDecExpr& e) {
    e.mutates = true;
    VarSym* v = check_assign_target(*e.target, e.increment ? "'++'" : "'--'");
    if (!v) return tc_.error();
    if (!v->type->is_numeric()) {
      error(e.loc, std::format("operator '{}' cannot be applied to {}", e.increment ? "++" : "--", v->type->name()));
      return tc_.error();
    }
    return v->type;
  }

  const Type* ensure_return_type(FunSym& fn, SourceLoc loc) {
    if (fn.ret) return fn.ret;
    if (fn.state == FunSym::State::InProgress) {
      error(loc, std::format("cannot infer the return type of '{}' because it is used recursively; "
                             "declare it explicitly", fn.name));
      return tc_.error();
    }
    if (inference_depth_ >= kMaxInferenceDepth) {
      error(loc, std::format("return type inference for '{}' nests too deeply; declare it explicitly", fn.name));
      return tc_.error();
    }
    ++inference_depth_;
    bool saved = allow_int_to_double_;
    allow_int_to_double_ = false;
    check_function(fn);
    allow_int_to_double_ = saved;
    --inference_depth_;
    return fn.ret ? fn.ret : tc_.error();
  }

  const Type* check_call(CallExpr& c) {
    auto it = funs_by_name_.find(c.callee);
    if (it == funs_by_name_.end()) {
      for (auto& a : c.args) check(*a, nullptr, true);
      if (lookup(c.callee))
        error(c.loc, std::format("'{}' is not a function", c.callee));
      else
        error(c.loc, std::format("unresolved reference '{}'", c.callee));
      return tc_.error();
    }
    FunSym& fn = *it->second;
    c.fn = &fn;
    bool bad = false;
    std::vector<const Type*> arg_types;
    for (std::size_t i = 0; i < c.args.size(); ++i) {
      Expr& a = *c.args[i];
      const Type* want = i < fn.params.size() ? fn.params[i]->type : nullptr;
      arg_types.push_back(check(a, want, true));
      c.mutates = c.mutates || a.mutates;
      if (want && !require(a, want)) bad = true;
      if (a.type->is(TypeKind::Unit)) {
        error(start_of(a), "a Unit value cannot be passed as an argument");
        bad = true;
      }
    }
    if (c.args.size() > fn.params.size()) {
      error(start_of(*c.args[fn.params.size()]),
            std::format("too many arguments for '{}': expected {}, got {}", fn.name, fn.params.size(), c.args.size()));
      bad = true;
    } else if (c.args.size() < fn.params.size()) {
      error(c.loc, std::format("no value passed for parameter '{}' of '{}' (expected {} argument{}, got {})",
                               fn.params[c.args.size()]->name, fn.name, fn.params.size(),
                               fn.params.size() == 1 ? "" : "s", c.args.size()));
      bad = true;
    }
    const Type* ret = ensure_return_type(fn, c.loc);
    if (bad) return tc_.error();
    for (const Type* t : arg_types)
      if (t->is_error()) return tc_.error();
    for (const Type* t : arg_types)
      if (t->is_nothing()) return tc_.nothing();
    return ret;
  }

  const Type* check_member_call(MemberCallExpr& m) {
    const Type* rt = check(*m.receiver, nullptr, true);
    m.mutates = m.receiver->mutates;
    // Arguments: an integer literal adapts to the receiver's type (`x and 0xFF`).
    std::vector<const Type*> arg_types;
    bool is_shift = m.name == "shl" || m.name == "shr" || m.name == "ushr";
    for (auto& a : m.args) {
      const Type* hint = is_shift ? tc_.int_() : (rt->is_integral() ? rt : nullptr);
      arg_types.push_back(check(*a, hint, true));
      m.mutates = m.mutates || a->mutates;
    }
    if (rt->is_error()) return tc_.error();
    for (const Type* t : arg_types)
      if (t->is_error()) return tc_.error();
    if (rt->is_nothing()) return tc_.nothing();
    for (const Type* t : arg_types)
      if (t->is_nothing()) return tc_.nothing();

    auto arity = [&](std::size_t n) {
      if (m.args.size() == n) return true;
      error(m.name_loc, std::format("'{}' on {} expects {} argument{}, got {}", m.name, rt->name(), n,
                                    n == 1 ? "" : "s", m.args.size()));
      return false;
    };
    auto arg_is = [&](const Type* want) {
      if (m.args.empty()) return true;
      return require(*m.args[0], want);
    };

    const std::string& n = m.name;
    if ((n == "toInt" || n == "toLong" || n == "toDouble") && rt->is_numeric()) {
      if (!arity(0)) return tc_.error();
      if (n == "toInt") m.builtin = Builtin::ToInt;
      if (n == "toLong") m.builtin = Builtin::ToLong;
      if (n == "toDouble") m.builtin = Builtin::ToDouble;
      return n == "toInt" ? tc_.int_() : n == "toLong" ? tc_.long_() : tc_.double_();
    }
    if (n == "inv" && rt->is_integral()) {
      if (!arity(0)) return tc_.error();
      m.builtin = Builtin::Inv;
      return rt;
    }
    if (n == "not" && rt->is(TypeKind::Boolean)) {
      if (!arity(0)) return tc_.error();
      m.builtin = Builtin::Not;
      return rt;
    }
    if ((n == "and" || n == "or" || n == "xor") && (rt->is_integral() || rt->is(TypeKind::Boolean))) {
      if (!arity(1) || !arg_is(rt)) return tc_.error();
      m.builtin = n == "and" ? Builtin::And : n == "or" ? Builtin::Or : Builtin::Xor;
      return rt;
    }
    if (is_shift && rt->is_integral()) {
      if (!arity(1) || !arg_is(tc_.int_())) return tc_.error();
      m.builtin = n == "shl" ? Builtin::Shl : n == "shr" ? Builtin::Shr : Builtin::Ushr;
      return rt;
    }
    if (m.infix)
      error(m.name_loc, std::format("unresolved infix function '{}' for {}", n, rt->name()));
    else
      error(m.name_loc, std::format("unresolved reference '{}' on {}", n, rt->name()));
    return tc_.error();
  }

  // Checks a range; returns its element type (Int or Long), Error, or Nothing.
  const Type* check_range(RangeExpr& r, bool allow_step) {
    auto [st, et] = check_operands(*r.start, *r.end);
    r.mutates = r.start->mutates || r.end->mutates;
    const Type* elem = nullptr;
    if (const Type* p = poisoned({st, et})) {
      elem = p;
    } else if (st != et || !st->is_integral()) {
      error(r.loc, std::format("range bounds must both be Int or both be Long, found {} and {}", st->name(), et->name()));
      elem = tc_.error();
    } else {
      elem = st;
    }
    if (r.step) {
      const Type* stt = check(*r.step, elem->is_integral() ? elem : nullptr, true);
      r.mutates = r.mutates || r.step->mutates;
      if (!allow_step) {
        error(start_of(*r.step), "'in' checks on stepped progressions are not supported yet");
        elem = tc_.error();
      } else if (elem->is_integral() && !require(*r.step, elem)) {
        elem = tc_.error();
      } else if (auto* lit = r.step->as<IntLit>(); lit && !stt->is_error() && (lit->negative || lit->magnitude == 0)) {
        error(lit->loc, std::format("step must be positive, was {}", lit->value()));
        elem = tc_.error();
      } else if (stt->is_nothing() && !elem->is_error()) {
        elem = tc_.nothing();
      }
    }
    r.type = elem->is_integral() ? tc_.range_of(elem) : elem;
    return elem;
  }

  // Checks the body of a control structure in its own scope.
  const Type* check_body(Expr& body, const Type* expected, bool used) {
    if (auto* b = body.as<BlockExpr>()) return check(*b, expected, used);
    push_scope();
    const Type* t = check(body, expected, used);
    pop_scope();
    return t;
  }

  const Type* check_if(IfExpr& e, const Type* expected, bool used) {
    e.used_as_value = used;
    check_cond(*e.cond);
    const Type* tt = check_body(*e.then_branch, expected, used);
    const Type* et = e.else_branch ? check_body(*e.else_branch, expected, used) : nullptr;
    e.mutates = e.cond->mutates || e.then_branch->mutates || (e.else_branch && e.else_branch->mutates);
    if (e.cond->type->is_nothing()) return tc_.nothing();
    if (!used) return et && tt->is_nothing() && et->is_nothing() ? tc_.nothing() : tc_.unit();
    if (!et) {
      error(e.loc, "'if' must have both main and 'else' branches if used as an expression");
      return tc_.error();
    }
    return unify(tt, et, e.loc, "'if'");
  }

  const Type* check_when(WhenExpr& e, const Type* expected, bool used) {
    e.used_as_value = used;
    push_scope();
    const Type* subject = nullptr;
    if (e.subject_var) {
      check_var_decl(*e.subject_var);
      subject = e.subject_var->sym ? e.subject_var->sym->type : tc_.error();
      e.mutates = e.subject_var->init->mutates;
    } else if (e.subject) {
      subject = check(*e.subject, nullptr, true);
      e.mutates = e.subject->mutates;
    }
    if (subject && !subject->has_value() && !subject->is_error() && !subject->is_nothing()) {
      error(start_of(e.subject ? *e.subject : *e.subject_var->init),
            std::format("'when' subject of type {} is not supported", subject->name()));
      subject = tc_.error();
    }

    bool has_else = false, has_true = false, has_false = false;
    const Type* result = nullptr;
    bool all_nothing = true;
    for (std::size_t i = 0; i < e.branches.size(); ++i) {
      WhenBranch& br = e.branches[i];
      if (br.is_else) {
        if (has_else) error(br.loc, "'when' can have only one 'else' branch");
        else if (i + 1 != e.branches.size()) error(br.loc, "'else' must be the last branch of 'when'");
        has_else = true;
      }
      for (WhenCond& c : br.conds) {
        if (c.kind != WhenCond::Value) {
          auto* r = c.expr->as<RangeExpr>();
          if (!subject) {
            check(*c.expr, nullptr, true);
            error(br.loc, "'in' conditions require a 'when' subject");
          } else if (!r) {
            check(*c.expr, nullptr, true);
            error(start_of(*c.expr), "expected a range after 'in' (for now)");
          } else {
            const Type* elem = check_range(*r, false);
            if (!poisoned({elem, subject}) && elem != subject)
              error(start_of(*c.expr), std::format("incompatible types: {} subject and {} condition",
                                                   subject->name(), r->type->name()));
          }
        } else if (subject) {
          const Type* t = check_literal_operand(*c.expr, subject);
          if (!poisoned({t, subject}) && t != subject)
            error(start_of(*c.expr),
                  std::format("incompatible types: {} subject and {} condition", subject->name(), t->name()));
          if (auto* b = c.expr->as<BoolLit>(); b && subject->is(TypeKind::Boolean))
            (b->value ? has_true : has_false) = true;
        } else {
          check_cond(*c.expr);
        }
        e.mutates = e.mutates || c.expr->mutates;
      }
      const Type* bt = check_body(*br.body, expected, used);
      e.mutates = e.mutates || br.body->mutates;
      if (!bt->is_nothing()) all_nothing = false;
      if (used) result = result ? unify(result, bt, br.loc, "'when'") : bt;
    }
    pop_scope();

    bool exhaustive = has_else || (has_true && has_false);
    if (!used) return exhaustive && all_nothing && !e.branches.empty() ? tc_.nothing() : tc_.unit();
    if (!exhaustive) {
      error(e.loc, "'when' expression must be exhaustive; add an 'else' branch");
      return tc_.error();
    }
    return result ? result : tc_.unit();
  }

  const Type* check_block(BlockExpr& b, const Type* expected, bool used, bool new_scope) {
    if (new_scope) push_scope();
    bool terminates = false;
    const Type* value = tc_.unit();
    for (std::size_t i = 0; i < b.stmts.size(); ++i) {
      Stmt& s = *b.stmts[i];
      bool last = i + 1 == b.stmts.size();
      if (last && used) {
        if (auto* es = s.as<ExprStmt>()) {
          value = check(*es->expr, expected, true);
          b.mutates = b.mutates || es->expr->mutates;
          if (value->is_nothing()) terminates = true;
          if (value->is(TypeKind::Range)) value = tc_.error();
          continue;
        }
      }
      if (check_stmt(s)) terminates = true;
      b.mutates = b.mutates || stmt_mutates(s);
    }
    if (new_scope) pop_scope();
    if (terminates) return tc_.nothing();
    return value;
  }

  static bool stmt_mutates(const Stmt& s) {
    switch (s.kind) {
      case StmtKind::Expr: return static_cast<const ExprStmt&>(s).expr->mutates;
      case StmtKind::VarDecl: return static_cast<const VarDeclStmt&>(s).init->mutates;
      default: return true;  // assignments and loops: be conservative
    }
  }

  const Type* check_return(ReturnExpr& r) {
    FunSym& fn = *cur_->fn;
    if (!fn.ret) {
      if (r.value) check(*r.value, nullptr, true);
      error(r.loc, std::format("'return' is not allowed in '{}' because its return type is inferred from "
                               "the expression body; declare the return type", fn.name));
      return tc_.nothing();
    }
    if (r.value) {
      check(*r.value, fn.ret, true);
      r.mutates = r.value->mutates;
      require(*r.value, fn.ret);
    } else if (!fn.ret->is_unit() && !fn.ret->is_error()) {
      error(r.loc, std::format("this function must return a value of type {}", fn.ret->name()));
    }
    return tc_.nothing();
  }

  // --- statements ------------------------------------------------------------------------

  // Returns true if the statement never completes normally.
  bool check_stmt(Stmt& s) {
    switch (s.kind) {
      case StmtKind::Expr: {
        auto& es = static_cast<ExprStmt&>(s);
        const Type* t = check(*es.expr, nullptr, false);
        return t->is_nothing();
      }
      case StmtKind::VarDecl: {
        auto& v = static_cast<VarDeclStmt&>(s);
        check_var_decl(v);
        return v.init->type->is_nothing();
      }
      case StmtKind::Assign: return check_assign(static_cast<AssignStmt&>(s));
      case StmtKind::While: {
        auto& w = static_cast<WhileStmt&>(s);
        check_cond(*w.cond);
        cur_->loops.emplace_back();
        check_body(*w.body, nullptr, false);
        Loop loop = cur_->loops.back();
        cur_->loops.pop_back();
        auto* lit = w.cond->as<BoolLit>();
        return w.cond->type->is_nothing() || (lit && lit->value && !loop.has_break);
      }
      case StmtKind::DoWhile: {
        auto& w = static_cast<DoWhileStmt&>(s);
        cur_->loops.emplace_back();
        // The condition sees the body's locals.
        push_scope();
        const Type* bt = nullptr;
        if (auto* b = w.body->as<BlockExpr>()) {
          bt = check_block(*b, nullptr, false, false);
          b->type = bt;
        } else {
          bt = check(*w.body, nullptr, false);
        }
        check_cond(*w.cond);
        pop_scope();
        Loop loop = cur_->loops.back();
        cur_->loops.pop_back();
        auto* lit = w.cond->as<BoolLit>();
        bool body_exits = bt->is_nothing() && !loop.has_continue;
        return !loop.has_break && (body_exits || w.cond->type->is_nothing() || (lit && lit->value));
      }
      case StmtKind::For: return check_for(static_cast<ForStmt&>(s));
    }
    return false;
  }

  void check_var_decl(VarDeclStmt& v) {
    const Type* declared = v.type ? resolve_type(*v.type) : nullptr;
    const Type* t = check(*v.init, declared, true);
    const Type* var_type = declared;
    if (declared) {
      require(*v.init, declared);
    } else {
      var_type = t->is(TypeKind::Range) ? tc_.error() : t;
    }
    v.sym = new_var(v.name, var_type, v.is_val, v.loc);
    declare(v.sym);
  }

  bool check_assign(AssignStmt& a) {
    VarSym* v = check_assign_target(*a.target, "assignment");
    const Type* vt = v ? v->type : nullptr;
    const Type* t = nullptr;
    if (a.op) {
      t = check_literal_operand(*a.value, vt);
      if (vt && !poisoned({vt, t}) && (vt != t || !vt->is_numeric()))
        error(a.loc, std::format("operator '{}=' cannot be applied to {} and {}", binary_op_text(*a.op),
                                 vt->name(), t->name()));
    } else {
      t = check(*a.value, vt, true);
      if (vt) require(*a.value, vt);
    }
    return t->is_nothing();
  }

  bool check_for(ForStmt& f) {
    const Type* elem = nullptr;
    if (auto* r = f.iterable->as<RangeExpr>()) {
      elem = check_range(*r, true);
    } else {
      check(*f.iterable, nullptr, true);
      if (!f.iterable->type->is_error())
        error(start_of(*f.iterable), "for loops can only iterate over ranges (for now)");
      elem = tc_.error();
    }
    if (f.var_type) {
      const Type* declared = resolve_type(*f.var_type);
      if (!poisoned({declared, elem}) && declared != elem)
        error(f.var_type->loc, std::format("loop variable type {} does not match the range element type {}",
                                           declared->name(), elem->name()));
    }
    push_scope();
    f.sym = new_var(f.var_name, elem, true, f.var_loc);
    declare(f.sym);
    cur_->loops.emplace_back();
    check_body(*f.body, nullptr, false);
    cur_->loops.pop_back();
    pop_scope();
    return elem->is_nothing();
  }

  Program& p_;
  Diagnostics& d_;
  TypeContext& tc_;
  std::unordered_map<std::string, FunSym*> funs_by_name_;
  FnState* cur_ = nullptr;
  int inference_depth_ = 0;
  bool allow_int_to_double_ = false;
};

}  // namespace

bool check_program(Program& program, Diagnostics& diags) { return Checker(program, diags).run(); }

}  // namespace kit::front
