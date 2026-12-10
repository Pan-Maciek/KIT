#include "front/ast.h"

namespace kit::front {

namespace {

TypeNode clone_type(const TypeNode& t) {
  TypeNode out;
  out.name = t.name;
  out.loc = t.loc;
  out.nullable = t.nullable;
  out.args.reserve(t.args.size());
  for (const TypeNode& a : t.args) out.args.push_back(clone_type(a));
  return out;
}

TypeParam clone_type_param(const TypeParam& tp) {
  TypeParam out;
  out.name = tp.name;
  out.loc = tp.loc;
  if (tp.bound) out.bound = clone_type(*tp.bound);
  return out;
}

ExprPtr clone_expr(const ExprPtr& e);
StmtPtr clone_stmt(const StmtPtr& s);

std::unique_ptr<BlockExpr> clone_block(const BlockExpr& b) {
  auto out = std::make_unique<BlockExpr>(b.loc);
  out->rbrace = b.rbrace;
  out->stmts.reserve(b.stmts.size());
  for (const StmtPtr& s : b.stmts) out->stmts.push_back(clone_stmt(s));
  return out;
}

std::unique_ptr<VarDeclStmt> clone_var_decl(const VarDeclStmt& v) {
  auto out = std::make_unique<VarDeclStmt>(v.loc);
  out->is_val = v.is_val;
  out->name = v.name;
  if (v.type) out->type = clone_type(*v.type);
  out->init = clone_expr(v.init);
  return out;
}

ExprPtr clone_expr(const ExprPtr& ep) {
  if (!ep) return nullptr;
  const Expr& e = *ep;
  switch (e.kind) {
    case ExprKind::IntLit: {
      const auto& x = static_cast<const IntLit&>(e);
      auto out = std::make_unique<IntLit>(x.loc);
      out->magnitude = x.magnitude;
      out->negative = x.negative;
      out->long_suffix = x.long_suffix;
      return out;
    }
    case ExprKind::DoubleLit: {
      const auto& x = static_cast<const DoubleLit&>(e);
      auto out = std::make_unique<DoubleLit>(x.loc);
      out->value = x.value;
      return out;
    }
    case ExprKind::BoolLit: {
      const auto& x = static_cast<const BoolLit&>(e);
      auto out = std::make_unique<BoolLit>(x.loc);
      out->value = x.value;
      return out;
    }
    case ExprKind::StringLit: {
      const auto& x = static_cast<const StringLit&>(e);
      auto out = std::make_unique<StringLit>(x.loc);
      out->value = x.value;
      return out;
    }
    case ExprKind::CharLit: {
      const auto& x = static_cast<const CharLit&>(e);
      auto out = std::make_unique<CharLit>(x.loc);
      out->value = x.value;
      return out;
    }
    case ExprKind::NullLit: return std::make_unique<NullLit>(e.loc);
    case ExprKind::This: return std::make_unique<ThisExpr>(e.loc);
    case ExprKind::Super: return std::make_unique<SuperExpr>(e.loc);
    case ExprKind::Name: {
      const auto& x = static_cast<const NameExpr&>(e);
      auto out = std::make_unique<NameExpr>(x.loc);
      out->name = x.name;
      return out;
    }
    case ExprKind::Unary: {
      const auto& x = static_cast<const UnaryExpr&>(e);
      auto out = std::make_unique<UnaryExpr>(x.loc, x.op);
      out->operand = clone_expr(x.operand);
      return out;
    }
    case ExprKind::Binary: {
      const auto& x = static_cast<const BinaryExpr&>(e);
      auto out = std::make_unique<BinaryExpr>(x.loc, x.op);
      out->lhs = clone_expr(x.lhs);
      out->rhs = clone_expr(x.rhs);
      return out;
    }
    case ExprKind::IncDec: {
      const auto& x = static_cast<const IncDecExpr&>(e);
      auto out = std::make_unique<IncDecExpr>(x.loc);
      out->increment = x.increment;
      out->prefix = x.prefix;
      out->target = clone_expr(x.target);
      return out;
    }
    case ExprKind::Call: {
      const auto& x = static_cast<const CallExpr&>(e);
      auto out = std::make_unique<CallExpr>(x.loc);
      out->callee = x.callee;
      out->type_args.reserve(x.type_args.size());
      for (const TypeNode& ta : x.type_args) out->type_args.push_back(clone_type(ta));
      out->args.reserve(x.args.size());
      for (const ExprPtr& a : x.args) out->args.push_back(clone_expr(a));
      return out;
    }
    case ExprKind::MemberCall: {
      const auto& x = static_cast<const MemberCallExpr&>(e);
      auto out = std::make_unique<MemberCallExpr>(x.loc);
      out->receiver = clone_expr(x.receiver);
      out->name = x.name;
      out->name_loc = x.name_loc;
      out->type_args.reserve(x.type_args.size());
      for (const TypeNode& ta : x.type_args) out->type_args.push_back(clone_type(ta));
      out->args.reserve(x.args.size());
      for (const ExprPtr& a : x.args) out->args.push_back(clone_expr(a));
      out->infix = x.infix;
      out->safe = x.safe;
      return out;
    }
    case ExprKind::Member: {
      const auto& x = static_cast<const MemberExpr&>(e);
      auto out = std::make_unique<MemberExpr>(x.loc);
      out->receiver = clone_expr(x.receiver);
      out->name = x.name;
      out->name_loc = x.name_loc;
      out->safe = x.safe;
      return out;
    }
    case ExprKind::Index: {
      const auto& x = static_cast<const IndexExpr&>(e);
      auto out = std::make_unique<IndexExpr>(x.loc);
      out->target = clone_expr(x.target);
      out->index = clone_expr(x.index);
      return out;
    }
    case ExprKind::NotNull: {
      const auto& x = static_cast<const NotNullExpr&>(e);
      auto out = std::make_unique<NotNullExpr>(x.loc);
      out->operand = clone_expr(x.operand);
      return out;
    }
    case ExprKind::Elvis: {
      const auto& x = static_cast<const ElvisExpr&>(e);
      auto out = std::make_unique<ElvisExpr>(x.loc);
      out->lhs = clone_expr(x.lhs);
      out->rhs = clone_expr(x.rhs);
      return out;
    }
    case ExprKind::Range: {
      const auto& x = static_cast<const RangeExpr&>(e);
      auto out = std::make_unique<RangeExpr>(x.loc);
      out->range_kind = x.range_kind;
      out->start = clone_expr(x.start);
      out->end = clone_expr(x.end);
      out->step = clone_expr(x.step);
      return out;
    }
    case ExprKind::Is: {
      const auto& x = static_cast<const IsExpr&>(e);
      auto out = std::make_unique<IsExpr>(x.loc);
      out->operand = clone_expr(x.operand);
      out->target = clone_type(x.target);
      out->negated = x.negated;
      return out;
    }
    case ExprKind::Cast: {
      const auto& x = static_cast<const CastExpr&>(e);
      auto out = std::make_unique<CastExpr>(x.loc);
      out->operand = clone_expr(x.operand);
      out->target = clone_type(x.target);
      out->safe = x.safe;
      return out;
    }
    case ExprKind::If: {
      const auto& x = static_cast<const IfExpr&>(e);
      auto out = std::make_unique<IfExpr>(x.loc);
      out->cond = clone_expr(x.cond);
      out->then_branch = clone_expr(x.then_branch);
      out->else_branch = clone_expr(x.else_branch);
      return out;
    }
    case ExprKind::When: {
      const auto& x = static_cast<const WhenExpr&>(e);
      auto out = std::make_unique<WhenExpr>(x.loc);
      out->subject = clone_expr(x.subject);
      if (x.subject_var) out->subject_var = clone_var_decl(*x.subject_var);
      out->branches.reserve(x.branches.size());
      for (const WhenBranch& br : x.branches) {
        WhenBranch nbr;
        nbr.loc = br.loc;
        nbr.is_else = br.is_else;
        nbr.conds.reserve(br.conds.size());
        for (const WhenCond& c : br.conds) {
          WhenCond nc;
          nc.kind = c.kind;
          nc.expr = clone_expr(c.expr);
          if (c.type_target) nc.type_target = clone_type(*c.type_target);
          nbr.conds.push_back(std::move(nc));
        }
        nbr.body = clone_expr(br.body);
        out->branches.push_back(std::move(nbr));
      }
      return out;
    }
    case ExprKind::Block: return clone_block(static_cast<const BlockExpr&>(e));
    case ExprKind::Return: {
      const auto& x = static_cast<const ReturnExpr&>(e);
      auto out = std::make_unique<ReturnExpr>(x.loc);
      out->value = clone_expr(x.value);
      return out;
    }
    case ExprKind::Break: return std::make_unique<BreakExpr>(e.loc);
    case ExprKind::Continue: return std::make_unique<ContinueExpr>(e.loc);
  }
  return nullptr;
}

StmtPtr clone_stmt(const StmtPtr& sp) {
  if (!sp) return nullptr;
  const Stmt& s = *sp;
  switch (s.kind) {
    case StmtKind::Expr: {
      const auto& x = static_cast<const ExprStmt&>(s);
      auto out = std::make_unique<ExprStmt>(x.loc);
      out->expr = clone_expr(x.expr);
      return out;
    }
    case StmtKind::VarDecl: return clone_var_decl(static_cast<const VarDeclStmt&>(s));
    case StmtKind::Assign: {
      const auto& x = static_cast<const AssignStmt&>(s);
      auto out = std::make_unique<AssignStmt>(x.loc);
      out->op = x.op;
      out->target = clone_expr(x.target);
      out->value = clone_expr(x.value);
      return out;
    }
    case StmtKind::While: {
      const auto& x = static_cast<const WhileStmt&>(s);
      auto out = std::make_unique<WhileStmt>(x.loc);
      out->cond = clone_expr(x.cond);
      out->body = clone_expr(x.body);
      return out;
    }
    case StmtKind::DoWhile: {
      const auto& x = static_cast<const DoWhileStmt&>(s);
      auto out = std::make_unique<DoWhileStmt>(x.loc);
      out->body = clone_expr(x.body);
      out->cond = clone_expr(x.cond);
      return out;
    }
    case StmtKind::For: {
      const auto& x = static_cast<const ForStmt&>(s);
      auto out = std::make_unique<ForStmt>(x.loc);
      out->var_name = x.var_name;
      out->var_loc = x.var_loc;
      if (x.var_type) out->var_type = clone_type(*x.var_type);
      out->iterable = clone_expr(x.iterable);
      out->body = clone_expr(x.body);
      return out;
    }
  }
  return nullptr;
}

}  // namespace

std::unique_ptr<FunDecl> clone_fun_decl(const FunDecl& src) {
  auto out = std::make_unique<FunDecl>();
  out->name = src.name;
  out->loc = src.loc;
  out->type_params.reserve(src.type_params.size());
  for (const TypeParam& tp : src.type_params) out->type_params.push_back(clone_type_param(tp));
  out->params.reserve(src.params.size());
  for (const Param& p : src.params) out->params.push_back({p.name, p.loc, clone_type(p.type)});
  if (src.ret_type) out->ret_type = clone_type(*src.ret_type);
  out->body = clone_expr(src.body);
  out->expr_body = src.expr_body;
  out->is_private = src.is_private;
  out->is_external = src.is_external;
  out->is_open = src.is_open;
  out->is_abstract = src.is_abstract;
  out->is_override = src.is_override;
  out->is_final = src.is_final;
  out->native_name = src.native_name;
  return out;
}

std::unique_ptr<ClassDecl> clone_class_decl(const ClassDecl& src) {
  auto out = std::make_unique<ClassDecl>();
  out->name = src.name;
  out->loc = src.loc;
  out->type_params.reserve(src.type_params.size());
  for (const TypeParam& tp : src.type_params) out->type_params.push_back(clone_type_param(tp));
  out->is_private = src.is_private;
  out->is_interface = src.is_interface;
  out->is_open = src.is_open;
  out->is_abstract = src.is_abstract;
  out->is_sealed = src.is_sealed;
  out->is_enum = src.is_enum;
  out->params.reserve(src.params.size());
  for (const CtorParam& cp : src.params)
    out->params.push_back({cp.kind, cp.is_private, cp.name, cp.loc, clone_type(cp.type)});
  out->supertypes.reserve(src.supertypes.size());
  for (const SuperTypeEntry& st : src.supertypes) {
    SuperTypeEntry nst;
    nst.name = st.name;
    nst.loc = st.loc;
    nst.type_args.reserve(st.type_args.size());
    for (const TypeNode& ta : st.type_args) nst.type_args.push_back(clone_type(ta));
    nst.has_ctor_call = st.has_ctor_call;
    nst.ctor_args.reserve(st.ctor_args.size());
    for (const ExprPtr& a : st.ctor_args) nst.ctor_args.push_back(clone_expr(a));
    out->supertypes.push_back(std::move(nst));
  }
  out->enum_entries.reserve(src.enum_entries.size());
  for (const EnumEntryDecl& ee : src.enum_entries) {
    EnumEntryDecl nee;
    nee.name = ee.name;
    nee.loc = ee.loc;
    nee.args.reserve(ee.args.size());
    for (const ExprPtr& a : ee.args) nee.args.push_back(clone_expr(a));
    out->enum_entries.push_back(std::move(nee));
  }
  out->members.reserve(src.members.size());
  for (const ClassMember& m : src.members) {
    ClassMember nm;
    nm.kind = m.kind;
    if (m.kind == ClassMember::Property && m.prop) {
      auto p = std::make_unique<PropertyDecl>();
      p->is_val = m.prop->is_val;
      p->is_private = m.prop->is_private;
      p->name = m.prop->name;
      p->loc = m.prop->loc;
      if (m.prop->type) p->type = clone_type(*m.prop->type);
      p->init = clone_expr(m.prop->init);
      nm.prop = std::move(p);
    } else if (m.kind == ClassMember::Init && m.init) {
      nm.init = clone_block(*m.init);
    } else if (m.kind == ClassMember::Method && m.method) {
      nm.method = clone_fun_decl(*m.method);
    }
    out->members.push_back(std::move(nm));
  }
  return out;
}

}  // namespace kit::front
