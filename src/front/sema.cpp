#include "front/sema.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "ir/type.h"

namespace kit::front {

SourceLoc start_of(const Expr& e) {
  switch (e.kind) {
    case ExprKind::Binary: return start_of(*static_cast<const BinaryExpr&>(e).lhs);
    case ExprKind::Range: return start_of(*static_cast<const RangeExpr&>(e).start);
    case ExprKind::MemberCall: return start_of(*static_cast<const MemberCallExpr&>(e).receiver);
    case ExprKind::Member: return start_of(*static_cast<const MemberExpr&>(e).receiver);
    case ExprKind::Index: return start_of(*static_cast<const IndexExpr&>(e).target);
    case ExprKind::NotNull: return start_of(*static_cast<const NotNullExpr&>(e).operand);
    case ExprKind::Elvis: return start_of(*static_cast<const ElvisExpr&>(e).lhs);
    case ExprKind::Is: return start_of(*static_cast<const IsExpr&>(e).operand);
    case ExprKind::Cast: return start_of(*static_cast<const CastExpr&>(e).operand);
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
    case BinaryOp::Identical: return "===";
    case BinaryOp::NotIdentical: return "!==";
  }
  return "?";
}

bool is_arith(BinaryOp op) { return op <= BinaryOp::Rem; }
bool is_compare(BinaryOp op) { return op >= BinaryOp::Lt && op <= BinaryOp::Ge; }
bool is_equality(BinaryOp op) {
  return op == BinaryOp::Eq || op == BinaryOp::Ne || op == BinaryOp::Identical || op == BinaryOp::NotIdentical;
}

// An integer literal without `L` (whose type is decided by context).
bool is_plain_int_lit(const Expr& e) {
  const auto* lit = e.as<IntLit>();
  return lit && !lit->long_suffix;
}

// Limit on nested on-demand return type inference (f = g(), g = h(), ...).
constexpr int kMaxInferenceDepth = 64;
constexpr int kMaxInstDepth = 64;

// Locals smart-cast to a narrower type (non-null and/or subtype) at a program point.
using Facts = std::map<const VarSym*, const Type*>;

// --- names assigned in a loop (to invalidate smart casts at its head) ----------

void collect_assigned(const Expr& e, std::unordered_set<std::string>& out);

void collect_assigned(const Stmt& s, std::unordered_set<std::string>& out) {
  switch (s.kind) {
    case StmtKind::Expr: collect_assigned(*static_cast<const ExprStmt&>(s).expr, out); break;
    case StmtKind::VarDecl: collect_assigned(*static_cast<const VarDeclStmt&>(s).init, out); break;
    case StmtKind::Assign: {
      const auto& a = static_cast<const AssignStmt&>(s);
      if (const auto* n = a.target->as<NameExpr>()) out.insert(n->name);
      else collect_assigned(*a.target, out);
      collect_assigned(*a.value, out);
      break;
    }
    case StmtKind::While: {
      const auto& w = static_cast<const WhileStmt&>(s);
      collect_assigned(*w.cond, out);
      collect_assigned(*w.body, out);
      break;
    }
    case StmtKind::DoWhile: {
      const auto& w = static_cast<const DoWhileStmt&>(s);
      collect_assigned(*w.body, out);
      collect_assigned(*w.cond, out);
      break;
    }
    case StmtKind::For: {
      const auto& f = static_cast<const ForStmt&>(s);
      collect_assigned(*f.iterable, out);
      collect_assigned(*f.body, out);
      break;
    }
  }
}

void collect_assigned(const Expr& e, std::unordered_set<std::string>& out) {
  auto sub = [&](const ExprPtr& p) {
    if (p) collect_assigned(*p, out);
  };
  switch (e.kind) {
    case ExprKind::Unary: sub(static_cast<const UnaryExpr&>(e).operand); break;
    case ExprKind::Binary: {
      const auto& b = static_cast<const BinaryExpr&>(e);
      sub(b.lhs);
      sub(b.rhs);
      break;
    }
    case ExprKind::IncDec: {
      const auto& i = static_cast<const IncDecExpr&>(e);
      if (const auto* n = i.target->as<NameExpr>()) out.insert(n->name);
      else sub(i.target);
      break;
    }
    case ExprKind::Call:
      for (const auto& a : static_cast<const CallExpr&>(e).args) sub(a);
      break;
    case ExprKind::MemberCall: {
      const auto& m = static_cast<const MemberCallExpr&>(e);
      sub(m.receiver);
      for (const auto& a : m.args) sub(a);
      break;
    }
    case ExprKind::Member: sub(static_cast<const MemberExpr&>(e).receiver); break;
    case ExprKind::Index: {
      const auto& x = static_cast<const IndexExpr&>(e);
      sub(x.target);
      sub(x.index);
      break;
    }
    case ExprKind::NotNull: sub(static_cast<const NotNullExpr&>(e).operand); break;
    case ExprKind::Elvis: {
      const auto& x = static_cast<const ElvisExpr&>(e);
      sub(x.lhs);
      sub(x.rhs);
      break;
    }
    case ExprKind::Is: sub(static_cast<const IsExpr&>(e).operand); break;
    case ExprKind::Cast: sub(static_cast<const CastExpr&>(e).operand); break;
    case ExprKind::Range: {
      const auto& r = static_cast<const RangeExpr&>(e);
      sub(r.start);
      sub(r.end);
      sub(r.step);
      break;
    }
    case ExprKind::If: {
      const auto& i = static_cast<const IfExpr&>(e);
      sub(i.cond);
      sub(i.then_branch);
      sub(i.else_branch);
      break;
    }
    case ExprKind::When: {
      const auto& w = static_cast<const WhenExpr&>(e);
      sub(w.subject);
      if (w.subject_var) collect_assigned(*w.subject_var, out);
      for (const auto& br : w.branches) {
        for (const auto& c : br.conds) sub(c.expr);
        sub(br.body);
      }
      break;
    }
    case ExprKind::Block:
      for (const auto& s : static_cast<const BlockExpr&>(e).stmts) collect_assigned(*s, out);
      break;
    case ExprKind::Return: sub(static_cast<const ReturnExpr&>(e).value); break;
    default: break;
  }
}

class Checker {
 public:
  Checker(Program& p, Diagnostics& d) : p_(p), d_(d), tc_(p.types) {}

  bool run() {
    std::size_t errors_before = d_.count();
    declare();
    hierarchy_phase_started_ = true;
    resolve_hierarchy();
    check_enum_entries();
    for (std::size_t i = 0; i < p_.globals.size(); ++i)
      if (p_.globals[i].state == GlobalSym::State::Pending) check_global(p_.globals[i]);
    // Index-based loop: generic instantiations may append new functions to p_.funs.
    for (std::size_t i = 0; i < p_.funs.size(); ++i)
      if (p_.funs[i].state == FunSym::State::Pending) check_function(p_.funs[i]);
    verify_inferred_override_returns();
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
    Facts facts;  // locals smart-cast to non-null here
    // In a constructor: properties with index < this are initialized.
    uint32_t ctor_initialized = UINT32_MAX;
    // In a top-level initializer: globals with index < this are initialized.
    uint32_t global_initialized = UINT32_MAX;
  };

  void error(SourceLoc loc, std::string msg) { d_.error(loc, std::move(msg)); }

  ClassSym* cur_class() const { return cur_ && cur_->fn ? cur_->fn->owner : nullptr; }

  ClassSym* class_of(const Type* base) const {
    if (base->is(TypeKind::Class)) return const_cast<ClassSym*>(base->cls());
    if (base->is(TypeKind::String)) return p_.string_class;
    return nullptr;
  }

  void check_member_access(const ClassSym* owner, bool is_private, std::string_view name, SourceLoc loc) {
    if (!is_private) return;
    const ClassSym* cc = cur_class();
    if (cc == owner) return;
    if (cc && owner && cc->generic_template && cc->generic_template == owner->generic_template) return;
    error(loc, std::format("cannot access '{}': it is private in '{}'", name, owner->pretty_name()));
  }

  void check_top_access(uint32_t decl_file, bool is_private, std::string_view name, SourceLoc loc) {
    if (is_private && decl_file != loc.file)
      error(loc, std::format("cannot access '{}': it is private in another file", name));
  }

  // --- generics & mangling -------------------------------------------------------------

  std::string mangle_type(const Type* t) const {
    if (t->nullable()) return "N." + mangle_type(tc_.non_null(t));
    switch (t->kind()) {
      case TypeKind::Int: return "Int";
      case TypeKind::Long: return "Long";
      case TypeKind::Double: return "Double";
      case TypeKind::Boolean: return "Boolean";
      case TypeKind::Byte: return "Byte";
      case TypeKind::Char: return "Char";
      case TypeKind::String: return "String";
      case TypeKind::Array: return "Arr." + mangle_type(t->elem()) + ".End";
      case TypeKind::Class: {
        const ClassSym* c = t->cls();
        if (c->generic_template) return c->name;
        return "C." + c->name;
      }
      default: return "Err";
    }
  }

  std::string mangle_inst(const std::string& base, const std::vector<const Type*>& args) const {
    std::string s = base + ".G";
    for (const Type* a : args) s += "." + mangle_type(a);
    s += ".End";
    return s;
  }

  static std::string format_display(const std::string& base, const std::vector<const Type*>& args) {
    std::string s = base + "<";
    for (std::size_t i = 0; i < args.size(); ++i) {
      if (i) s += ", ";
      s += args[i]->name();
    }
    s += ">";
    return s;
  }

  void validate_type_params(const std::vector<TypeParam>& tps) {
    std::unordered_set<std::string> seen;
    for (const TypeParam& tp : tps) {
      if (!seen.insert(tp.name).second) error(tp.loc, std::format("duplicate type parameter '{}'", tp.name));
      if (is_builtin_type_name(tp.name))
        error(tp.loc, std::format("'{}' cannot be used as a type parameter name", tp.name));
    }
  }

  bool check_type_arg_valid(const Type* t, SourceLoc loc) {
    if (t->is_error()) return false;
    if (t->is_unit() || t->is_nothing()) {
      error(loc, std::format("type '{}' cannot be used as a type argument", t->name()));
      return false;
    }
    return true;
  }

  ClassSym* instantiate_class(const ClassDecl* tpl, const std::vector<const Type*>& args, SourceLoc use_loc) {
    for (const Type* a : args)
      if (a->is_error()) return nullptr;
    std::string mangled = mangle_inst(tpl->name, args);
    if (auto it = class_inst_cache_.find(mangled); it != class_inst_cache_.end()) return it->second;
    if (inst_depth_ >= kMaxInstDepth) {
      error(use_loc, std::format("generic instantiation of '{}' nests too deeply", tpl->name));
      return nullptr;
    }
    p_.classes.push_back({});
    ClassSym& c = p_.classes.back();
    c.name = mangled;
    c.display_name = format_display(tpl->name, args);
    c.generic_template = tpl;
    c.type_args = args;
    c.is_private = tpl->is_private;
    c.is_interface = tpl->is_interface;
    c.is_open = tpl->is_open;
    c.is_abstract = tpl->is_abstract;
    c.is_sealed = tpl->is_sealed;
    c.is_enum = tpl->is_enum;
    c.file_id = tpl->loc.file;
    c.type = tc_.class_type(&c);
    for (std::size_t i = 0; i < tpl->type_params.size(); ++i) c.type_env[tpl->type_params[i].name] = args[i];
    class_inst_cache_.emplace(mangled, &c);

    auto cloned = clone_class_decl(*tpl);
    cloned->type_params.clear();
    cloned->sym = &c;
    c.decl = cloned.get();
    p_.instantiated_classes.push_back(std::move(cloned));

    auto saved_env = std::move(type_env_);
    type_env_ = c.type_env;
    ++inst_depth_;

    // Check type parameter bounds.
    for (std::size_t i = 0; i < tpl->type_params.size(); ++i) {
      if (tpl->type_params[i].bound) {
        const Type* bound = resolve_type(*tpl->type_params[i].bound);
        if (!bound->is_error() && !assignable(args[i], bound)) {
          error(use_loc, std::format("type argument {} does not satisfy upper bound {} for type parameter '{}' of '{}'",
                                     args[i]->name(), bound->name(), tpl->type_params[i].name, tpl->name));
        }
      }
    }

    declare_class(c);
    if (hierarchy_phase_started_) {
      resolve_supertypes_for(c);
      resolve_hierarchy_one(c);
    }

    --inst_depth_;
    type_env_ = std::move(saved_env);
    return &c;
  }

  FunSym* instantiate_fun(const FunDecl* tpl, ClassSym* owner, const std::vector<const Type*>& args,
                          SourceLoc use_loc) {
    for (const Type* a : args)
      if (a->is_error()) return nullptr;
    std::string base_ir = owner ? owner->name + "." + tpl->name : tpl->name;
    std::string mangled = mangle_inst(base_ir, args);
    if (auto it = fun_inst_cache_.find(mangled); it != fun_inst_cache_.end()) return it->second;
    if (inst_depth_ >= kMaxInstDepth) {
      error(use_loc, std::format("generic instantiation of '{}' nests too deeply", tpl->name));
      return nullptr;
    }

    auto cloned = clone_fun_decl(*tpl);
    cloned->type_params.clear();
    FunDecl* decl_ptr = cloned.get();
    p_.instantiated_funs.push_back(std::move(cloned));

    std::unordered_map<std::string, const Type*> env;
    if (owner) env = owner->type_env;
    for (std::size_t i = 0; i < tpl->type_params.size(); ++i) env[tpl->type_params[i].name] = args[i];

    auto saved_env = std::move(type_env_);
    type_env_ = env;
    ++inst_depth_;

    for (std::size_t i = 0; i < tpl->type_params.size(); ++i) {
      if (tpl->type_params[i].bound) {
        const Type* bound = resolve_type(*tpl->type_params[i].bound);
        if (!bound->is_error() && !assignable(args[i], bound)) {
          error(use_loc, std::format("type argument {} does not satisfy upper bound {} for type parameter '{}' of '{}'",
                                     args[i]->name(), bound->name(), tpl->type_params[i].name, tpl->name));
        }
      }
    }

    FunSym& fn = declare_fun(*decl_ptr, owner, mangled);
    fn.type_env = env;
    fun_inst_cache_.emplace(mangled, &fn);

    --inst_depth_;
    type_env_ = std::move(saved_env);
    return &fn;
  }

  // --- types ---------------------------------------------------------------------------

  bool is_type_param_ref(const TypeNode& tn) const {
    return tn.args.empty() && type_env_.contains(tn.name);
  }

  const Type* resolve_type(const TypeNode& tn, bool allow_prim_array = false) {
    const Type* t = resolve_base_type(tn, allow_prim_array);
    if (t->is_error()) return t;
    if (!tn.nullable) return t;
    if (t->is_primitive_kind()) {
      error(tn.loc, std::format("nullable type '{}?' is not supported yet (it would need boxing)", t->name()));
      return tc_.error();
    }
    if (t->is_unit() || t->is_nothing()) {
      error(tn.loc, std::format("type '{}?' is not supported", t->name()));
      return tc_.error();
    }
    return tc_.nullable(t);
  }

  const Type* resolve_base_type(const TypeNode& tn, bool allow_prim_array = false) {
    const std::string& n = tn.name;
    if (auto it = type_env_.find(n); it != type_env_.end()) {
      if (!tn.args.empty()) {
        error(tn.loc, std::format("type parameter '{}' does not take type arguments", n));
        return tc_.error();
      }
      return it->second;
    }
    if (n == "Array") {
      if (tn.args.size() != 1) {
        error(tn.loc, "'Array' needs one type argument, as in 'Array<String>'");
        return tc_.error();
      }
      bool from_tparam = is_type_param_ref(tn.args[0]) && !tn.args[0].nullable;
      const Type* elem = resolve_type(tn.args[0]);
      if (elem->is_error()) return elem;
      if (elem->is_nullable_primitive()) {
        error(tn.args[0].loc, std::format("'Array<{}>' is not supported (it would box its elements)", elem->name()));
        return tc_.error();
      }
      if (elem->is_primitive_kind() && !from_tparam && !allow_prim_array) {
        error(tn.args[0].loc, std::format("'Array<{}>' is not supported (it would box its elements); use {}Array",
                                          elem->name(), elem->name()));
        return tc_.error();
      }
      if (elem->is_unit() || elem->is_nothing()) {
        error(tn.args[0].loc, std::format("arrays of {} are not supported", elem->name()));
        return tc_.error();
      }
      return tc_.array_of(elem);
    }
    if (auto git = generic_classes_by_name_.find(n); git != generic_classes_by_name_.end()) {
      const ClassDecl* tpl = git->second;
      check_top_access(tpl->loc.file, tpl->is_private, tpl->name, tn.loc);
      if (tn.args.size() != tpl->type_params.size()) {
        error(tn.loc, std::format("generic {} '{}' expects {} type argument{}, got {}",
                                  tpl->is_interface ? "interface" : "class", tpl->name, tpl->type_params.size(),
                                  tpl->type_params.size() == 1 ? "" : "s", tn.args.size()));
        return tc_.error();
      }
      std::vector<const Type*> args;
      args.reserve(tn.args.size());
      for (const TypeNode& a : tn.args) {
        const Type* at = resolve_type(a);
        if (!check_type_arg_valid(at, a.loc)) return tc_.error();
        args.push_back(at);
      }
      ClassSym* inst = instantiate_class(tpl, args, tn.loc);
      return inst ? inst->type : tc_.error();
    }
    if (!tn.args.empty()) {
      error(tn.loc, std::format("type '{}' does not take type arguments", n));
      return tc_.error();
    }
    if (n == "Int") return tc_.int_();
    if (n == "Long") return tc_.long_();
    if (n == "Double") return tc_.double_();
    if (n == "Boolean") return tc_.boolean();
    if (n == "Byte") return tc_.byte();
    if (n == "Char") return tc_.char_();
    if (n == "Unit") return tc_.unit();
    if (n == "Nothing") return tc_.nothing();
    if (n == "String") return tc_.string();
    if (n == "IntArray") return tc_.array_of(tc_.int_());
    if (n == "LongArray") return tc_.array_of(tc_.long_());
    if (n == "DoubleArray") return tc_.array_of(tc_.double_());
    if (n == "BooleanArray") return tc_.array_of(tc_.boolean());
    if (n == "ByteArray") return tc_.array_of(tc_.byte());
    if (n == "CharArray") return tc_.array_of(tc_.char_());
    if (auto it = classes_by_name_.find(n); it != classes_by_name_.end()) {
      check_top_access(it->second->file_id, it->second->is_private, it->second->name, tn.loc);
      return it->second->type;
    }
    if (n == "Any" || n == "Short" || n == "Float" || n == "UInt" || n == "ULong" ||
        n == "UByte" || n == "Set" || n == "ShortArray" || n == "FloatArray") {
      error(tn.loc, std::format("type '{}' is not supported yet", n));
      return tc_.error();
    }
    error(tn.loc, std::format("unresolved type '{}'", n));
    return tc_.error();
  }

  bool is_subtype_class(const ClassSym* sub, const ClassSym* sup) const {
    if (!sub || !sup) return false;
    if (sub == sup) return true;
    for (const ClassSym* p = sub->parent; p; p = p->parent)
      if (p == sup) return true;
    if (sup->is_interface) {
      for (const ClassSym* iface : sub->all_interfaces)
        if (iface == sup) return true;
    }
    return false;
  }

  PropSym* find_prop(const ClassSym* c, const std::string& name) const {
    for (const ClassSym* cur = c; cur; cur = cur->parent) {
      if (auto it = cur->props_by_name.find(name); it != cur->props_by_name.end()) return it->second;
    }
    return nullptr;
  }

  FunSym* find_method(const ClassSym* c, const std::string& name) const {
    for (const ClassSym* cur = c; cur; cur = cur->parent) {
      if (auto it = cur->methods.find(name); it != cur->methods.end()) return it->second;
    }
    for (const ClassSym* iface : c->all_interfaces) {
      if (auto it = iface->methods.find(name); it != iface->methods.end()) return it->second;
    }
    return nullptr;
  }

  std::pair<ClassSym*, const FunDecl*> find_generic_method(ClassSym* c, const std::string& name) const {
    for (ClassSym* cur = c; cur; cur = cur->parent) {
      if (auto it = cur->generic_methods.find(name); it != cur->generic_methods.end()) return {cur, it->second};
    }
    return {nullptr, nullptr};
  }

  // `from` can be used where `to` is expected: equal types, subtype to supertype,
  // `T` for `T?`, `null` for any nullable type. Error and Nothing fit everywhere.
  bool assignable(const Type* from, const Type* to) const {
    if (from == to || from->is_error() || from->is_nothing() || to->is_error()) return true;
    if (from->is(TypeKind::Null)) return to->nullable();
    if (from->nullable() && !to->nullable()) return false;
    const Type* fb = tc_.non_null(from);
    const Type* tb = tc_.non_null(to);
    if (fb == tb) return true;
    if (fb->is(TypeKind::Class) && tb->is(TypeKind::Class)) return is_subtype_class(fb->cls(), tb->cls());
    return false;
  }

  // The type of `if`/`when` branches and `?:` operands taken together.
  // Returns nullptr if there is none.
  const Type* join(const Type* a, const Type* b) {
    if (a->is_error() || b->is_error()) return tc_.error();
    if (a->is_nothing()) return b;
    if (b->is_nothing()) return a;
    if (a == b) return a;
    if (a->is(TypeKind::Null)) std::swap(a, b);
    if (b->is(TypeKind::Null)) return a->is_ref() ? tc_.nullable(a) : nullptr;
    if (a->is_ref() && b->is_ref()) {
      bool nul = a->nullable() || b->nullable();
      const Type* ab = tc_.non_null(a);
      const Type* bb = tc_.non_null(b);
      if (ab == bb) return nul ? tc_.nullable(ab) : ab;
      if (ab->is(TypeKind::Class) && bb->is(TypeKind::Class)) {
        const ClassSym* ca = ab->cls();
        const ClassSym* cb = bb->cls();
        if (is_subtype_class(ca, cb)) return nul ? tc_.nullable(bb) : bb;
        if (is_subtype_class(cb, ca)) return nul ? tc_.nullable(ab) : ab;
        // Lowest common superclass in the parent chain.
        std::unordered_set<const ClassSym*> ancestors;
        for (const ClassSym* p = ca; p; p = p->parent) ancestors.insert(p);
        for (const ClassSym* p = cb; p; p = p->parent) {
          if (ancestors.contains(p)) return nul ? tc_.nullable(p->type) : p->type;
        }
        // Single common interface (if any).
        const ClassSym* common_iface = nullptr;
        for (const ClassSym* ia : ca->all_interfaces) {
          if (is_subtype_class(cb, ia)) {
            if (!common_iface) common_iface = ia;
            else if (is_subtype_class(ia, common_iface)) common_iface = ia;
          }
        }
        if (common_iface) return nul ? tc_.nullable(common_iface->type) : common_iface->type;
      }
    }
    return nullptr;
  }

  void narrow_fact(Facts& f, const VarSym* v, const Type* narrowed) {
    if (!v || !narrowed || narrowed->is_error() || narrowed->is_nothing()) return;
    auto it = f.find(v);
    const Type* cur_t = it != f.end() ? it->second : v->type;
    if (narrowed != cur_t && assignable(narrowed, cur_t)) f[v] = narrowed;
  }

  void narrow_non_null(Facts& f, const VarSym* v) {
    if (!v) return;
    auto it = f.find(v);
    const Type* cur_t = it != f.end() ? it->second : v->type;
    if (cur_t->nullable() && !cur_t->is(TypeKind::Null)) f[v] = tc_.non_null(cur_t);
  }

  Facts intersect_facts(const Facts& a, const Facts& b) {
    Facts out;
    for (const auto& [v, ta] : a) {
      auto it = b.find(v);
      if (it == b.end()) continue;
      if (const Type* j = join(ta, it->second); j && j != v->type) out[v] = j;
    }
    return out;
  }

  VarSym* new_var(std::string name, const Type* type, bool is_val, SourceLoc loc) {
    p_.vars.push_back({std::move(name), type, is_val, loc});
    return &p_.vars.back();
  }

  // --- declarations ----------------------------------------------------------------

  static bool is_builtin_type_name(const std::string& n) {
    static const char* const kNames[] = {
        "Int",       "Long",         "Double",    "Boolean", "Byte",  "Char",  "Unit",  "Nothing", "String",
        "Array",     "IntArray",     "LongArray", "DoubleArray", "BooleanArray", "ByteArray", "CharArray", "Any",
        "Short",     "Float",
    };
    for (const char* k : kNames)
      if (n == k) return true;
    return false;
  }

  static bool valid_ir_ident(std::string_view s) {
    if (s.empty()) return false;
    auto start = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    if (!start(s[0])) return false;
    for (char c : s)
      if (!start(c) && !(c >= '0' && c <= '9') && c != '.') return false;
    return true;
  }

  void declare() {
    auto loc_less = [](SourceLoc a, SourceLoc b) {
      if (a.file != b.file) return a.file < b.file;
      if (a.line != b.line) return a.line < b.line;
      return a.col < b.col;
    };
    // Class names first, so every signature can refer to every class.
    for (auto& decl : p_.file->classes) {
      bool std_string = decl->name == "String" && p_.is_stdlib(decl->loc.file);
      if (!std_string && (is_builtin_type_name(decl->name) || kit::is_reserved_type_name(decl->name))) {
        error(decl->loc, std::format("'{}' cannot be used as a class name", decl->name));
        continue;
      }
      if (!decl->type_params.empty()) {
        validate_type_params(decl->type_params);
        if (classes_by_name_.contains(decl->name) || generic_classes_by_name_.contains(decl->name)) {
          error(decl->loc, std::format("class '{}' is already declared", decl->name));
          continue;
        }
        generic_classes_by_name_.emplace(decl->name, decl.get());
        continue;
      }
      p_.classes.push_back({});
      ClassSym& c = p_.classes.back();
      c.name = decl->name;
      c.decl = decl.get();
      c.is_private = decl->is_private;
      c.is_interface = decl->is_interface;
      c.is_open = decl->is_open;
      c.is_abstract = decl->is_abstract;
      c.is_sealed = decl->is_sealed;
      c.is_enum = decl->is_enum;
      c.file_id = decl->loc.file;
      decl->sym = &c;
      c.type = std_string ? tc_.string() : tc_.class_type(&c);
      if (std_string) p_.string_class = &c;
      if (generic_classes_by_name_.contains(c.name)) {
        error(decl->loc, std::format("class '{}' is already declared", c.name));
        continue;
      }
      auto [it, inserted] = classes_by_name_.emplace(c.name, &c);
      if (!inserted) error(decl->loc, std::format("class '{}' is already declared", c.name));
    }
    // Top-level properties (module globals) in file + source order.
    std::vector<GlobalDecl*> g_decls;
    for (auto& g : p_.file->globals) g_decls.push_back(g.get());
    std::ranges::stable_sort(g_decls, [&](const GlobalDecl* a, const GlobalDecl* b) {
      return loc_less(a->loc, b->loc);
    });
    for (GlobalDecl* gd : g_decls) {
      p_.globals.push_back({});
      GlobalSym& g = p_.globals.back();
      g.name = gd->name;
      g.is_val = gd->is_val;
      g.is_private = gd->is_private;
      g.loc = gd->loc;
      g.index = static_cast<uint32_t>(p_.globals.size() - 1);
      g.decl = gd;
      gd->sym = &g;
      if (gd->type) {
        g.type = resolve_type(*gd->type);
        if (g.type->is_unit() || g.type->is_nothing()) {
          error(gd->type->loc, std::format("properties of type {} are not supported", g.type->name()));
          g.type = tc_.error();
        }
      }
      auto [it, inserted] = globals_by_name_.emplace(g.name, &g);
      if (!inserted) error(gd->loc, std::format("top-level property '{}' is already declared", g.name));
    }
    // Then functions, classes' constructors and methods, in source order.
    struct Item {
      SourceLoc loc;
      ClassDecl* cls;
      FunDecl* fun;
    };
    std::vector<Item> items;
    for (auto& c : p_.file->classes) items.push_back({c->loc, c.get(), nullptr});
    for (auto& f : p_.file->funs) items.push_back({f->loc, nullptr, f.get()});
    std::ranges::stable_sort(items, [&](const Item& a, const Item& b) { return loc_less(a.loc, b.loc); });
    for (const Item& item : items) {
      if (item.cls) {
        if (item.cls->sym) declare_class(*item.cls->sym);
      } else if (!item.fun->type_params.empty()) {
        FunDecl& f = *item.fun;
        validate_type_params(f.type_params);
        if (f.is_external) error(f.loc, "'external' functions cannot have type parameters");
        if (f.name == "__kit_init")
          error(f.loc, "function name '__kit_init' is reserved for module initialization");
        if (classes_by_name_.contains(f.name) || generic_classes_by_name_.contains(f.name))
          error(f.loc, std::format("function '{}' conflicts with the constructor of class '{}'", f.name, f.name));
        if (funs_by_name_.contains(f.name) || !generic_funs_by_name_.emplace(f.name, &f).second)
          error(f.loc, std::format("conflicting overloads: function '{}' is already declared "
                                   "(overloading is not supported yet)", f.name));
      } else {
        FunSym& fn = declare_fun(*item.fun, nullptr);
        if (fn.name == "__kit_init")
          error(item.fun->loc, "function name '__kit_init' is reserved for module initialization");
        if (classes_by_name_.contains(fn.name) || generic_classes_by_name_.contains(fn.name))
          error(item.fun->loc, std::format("function '{}' conflicts with the constructor of class '{}'", fn.name, fn.name));
        if (generic_funs_by_name_.contains(fn.name)) {
          error(item.fun->loc, std::format("conflicting overloads: function '{}' is already declared "
                                           "(overloading is not supported yet)", fn.name));
          continue;
        }
        auto [it, inserted] = funs_by_name_.emplace(fn.name, &fn);
        if (!inserted)
          error(item.fun->loc, std::format("conflicting overloads: function '{}' is already declared "
                                           "(overloading is not supported yet)", fn.name));
      }
    }
    if (auto it = funs_by_name_.find("stringEquals"); it != funs_by_name_.end() && p_.is_stdlib(it->second->file_id))
      p_.string_equals_fn = it->second;
    if (p_.string_class) {
      if (auto it = p_.string_class->methods.find("plus"); it != p_.string_class->methods.end())
        p_.string_plus_fn = it->second;
    }
  }

  FunSym& declare_fun(FunDecl& decl, ClassSym* owner, std::string explicit_ir_name = {}) {
    p_.funs.push_back({});
    FunSym& fn = p_.funs.back();
    fn.name = decl.name;
    fn.is_external = decl.is_external;
    fn.is_private = decl.is_private;
    fn.is_open = decl.is_open || (owner && owner->is_interface);
    fn.is_abstract = decl.is_abstract;
    fn.is_override = decl.is_override;
    fn.is_final = decl.is_final;
    fn.file_id = decl.loc.file;
    if (!explicit_ir_name.empty()) {
      fn.ir_name = std::move(explicit_ir_name);
    } else {
      fn.ir_name = !decl.native_name.empty() ? decl.native_name : (owner ? owner->name + "." + decl.name : decl.name);
    }
    if (decl.is_external && !valid_ir_ident(fn.ir_name))
      error(decl.loc, std::format("invalid @Native symbol name '{}'", fn.ir_name));
    fn.decl = &decl;
    fn.owner = owner;
    decl.sym = &fn;
    if (owner) {
      fn.this_var = new_var("this", owner->type, true, decl.loc);
      fn.type_env = owner->type_env;
    }
    for (const Param& param : decl.params) {
      const Type* t = resolve_type(param.type);
      if (t->is_unit() || t->is_nothing()) {
        error(param.type.loc, std::format("parameters of type {} are not supported", t->name()));
        t = tc_.error();
      }
      fn.params.push_back(new_var(param.name, t, true, param.loc));
    }
    if (decl.ret_type) fn.ret = resolve_type(*decl.ret_type);
    else if (!decl.expr_body || decl.is_external || decl.is_abstract) fn.ret = tc_.unit();
    if (decl.is_external || decl.is_abstract) fn.state = FunSym::State::Done;
    return fn;
  }

  PropSym* add_prop(ClassSym& c, std::string name, const Type* type, bool is_val, bool is_private, SourceLoc loc,
                    PropertyDecl* decl) {
    p_.props.push_back({});
    PropSym& p = p_.props.back();
    p.name = std::move(name);
    p.type = type;
    p.is_val = is_val;
    p.is_private = is_private;
    p.loc = loc;
    p.owner = &c;
    p.index = static_cast<uint32_t>(c.props.size());
    p.decl = decl;
    c.props.push_back(&p);
    auto [it, inserted] = c.props_by_name.emplace(p.name, &p);
    if (!inserted) error(loc, std::format("property '{}' is already declared in class '{}'", p.name, c.name));
    return &p;
  }

  void declare_class(ClassSym& c) {
    ClassDecl& decl = *c.decl;
    if (!c.is_interface) {
      // The constructor: `C.init(params): C`.
      p_.funs.push_back({});
      FunSym& ctor = p_.funs.back();
      ctor.name = c.name;
      ctor.ir_name = c.name + ".init";
      ctor.owner = &c;
      ctor.is_ctor = true;
      ctor.is_private = c.is_private;
      ctor.file_id = c.file_id;
      ctor.ret = c.type;
      ctor.this_var = new_var("this", c.type, true, decl.loc);
      ctor.type_env = c.type_env;
      c.ctor = &ctor;
      if (c.is_enum) {
        add_prop(c, "name", tc_.string(), /*is_val=*/true, /*is_private=*/false, decl.loc, nullptr);
        add_prop(c, "ordinal", tc_.int_(), /*is_val=*/true, /*is_private=*/false, decl.loc, nullptr);
      }
      std::unordered_set<std::string> param_names;
      for (const CtorParam& param : decl.params) {
        const Type* t = resolve_type(param.type);
        if (t->is_unit() || t->is_nothing()) {
          error(param.type.loc, std::format("parameters of type {} are not supported", t->name()));
          t = tc_.error();
        }
        if (!param_names.insert(param.name).second)
          error(param.loc, std::format("conflicting declarations: parameter '{}' is already declared", param.name));
        ctor.params.push_back(new_var(param.name, t, true, param.loc));
        if (param.kind != CtorParam::Plain)
          add_prop(c, param.name, t, param.kind == CtorParam::Val, param.is_private, param.loc, nullptr);
      }
      if (c.is_inheritable()) {
        // Synthetic body initializer `C.__init_body(this, params): Unit` called by subclasses (and C.init).
        p_.funs.push_back({});
        FunSym& ib = p_.funs.back();
        ib.name = c.name + ".__init_body";
        ib.ir_name = c.name + ".__init_body";
        ib.owner = &c;
        ib.is_init_body = true;
        ib.file_id = c.file_id;
        ib.ret = tc_.unit();
        ib.this_var = ctor.this_var;
        ib.params = ctor.params;
        ib.state = FunSym::State::Done;
        c.init_body = &ib;
      }
    }
    for (ClassMember& m : decl.members) {
      if (m.kind == ClassMember::Property) {
        PropertyDecl& pd = *m.prop;
        const Type* t = pd.type ? resolve_type(*pd.type) : nullptr;
        if (t && (t->is_unit() || t->is_nothing())) {
          error(pd.type->loc, std::format("properties of type {} are not supported", t->name()));
          t = tc_.error();
        }
        add_prop(c, pd.name, t, pd.is_val, pd.is_private, pd.loc, &pd);
      } else if (m.kind == ClassMember::Method) {
        if (!m.method->type_params.empty()) {
          validate_type_params(m.method->type_params);
          if (c.is_interface || m.method->is_open || m.method->is_abstract || m.method->is_override) {
            error(m.method->loc, "virtual or interface methods cannot declare their own type parameters");
            continue;
          }
          if (m.method->name == "init")
            error(m.method->loc, "a method cannot be named 'init' in kit (the name is used by the constructor)");
          if (c.methods.contains(m.method->name) || !c.generic_methods.emplace(m.method->name, m.method.get()).second)
            error(m.method->loc, std::format("conflicting overloads: method '{}' is already declared in class '{}' "
                                             "(overloading is not supported yet)", m.method->name, c.pretty_name()));
          continue;
        }
        FunSym& fn = declare_fun(*m.method, &c);
        if (fn.name == "init")
          error(m.method->loc, "a method cannot be named 'init' in kit (the name is used by the constructor)");
        if (c.generic_methods.contains(fn.name)) {
          error(m.method->loc, std::format("conflicting overloads: method '{}' is already declared in class '{}' "
                                           "(overloading is not supported yet)", fn.name, c.pretty_name()));
          continue;
        }
        auto [it, inserted] = c.methods.emplace(fn.name, &fn);
        if (!inserted)
          error(m.method->loc, std::format("conflicting overloads: method '{}' is already declared in class '{}' "
                                           "(overloading is not supported yet)", fn.name, c.pretty_name()));
      }
    }
    if (c.is_enum) {
      for (uint32_t i = 0; i < decl.enum_entries.size(); ++i) {
        const EnumEntryDecl& entry = decl.enum_entries[i];
        if (entry.name == "entries") {
          error(entry.loc, "enum entry cannot be named 'entries' (reserved for the entries array)");
          continue;
        }
        p_.globals.push_back({});
        GlobalSym& g = p_.globals.back();
        g.name = c.name + "." + entry.name;
        g.type = c.type;
        g.is_val = true;
        g.is_private = c.is_private;
        g.loc = entry.loc;
        g.enum_owner = &c;
        g.enum_ordinal = i;
        g.state = GlobalSym::State::Done;
        c.enum_entries.push_back(&g);
        auto [it, inserted] = c.enum_entries_by_name.emplace(entry.name, &g);
        if (!inserted)
          error(entry.loc, std::format("enum entry '{}' is already declared in enum class '{}'", entry.name, c.name));
      }
      p_.globals.push_back({});
      GlobalSym& eg = p_.globals.back();
      eg.name = c.name + ".entries";
      eg.type = tc_.array_of(c.type);
      eg.is_val = true;
      eg.is_private = c.is_private;
      eg.loc = decl.loc;
      eg.enum_owner = &c;
      eg.is_enum_entries_array = true;
      eg.state = GlobalSym::State::Done;
      c.entries_global = &eg;
    }
  }

  void resolve_supertypes_for(ClassSym& c) {
    if (c.supertypes_resolved) return;
    c.supertypes_resolved = true;
    auto saved_env = std::move(type_env_);
    type_env_ = c.type_env;
    std::unordered_set<const ClassSym*> seen_ifaces;
    for (SuperTypeEntry& st : c.decl->supertypes) {
      ClassSym* sup = nullptr;
      if (auto git = generic_classes_by_name_.find(st.name); git != generic_classes_by_name_.end()) {
        const ClassDecl* tpl = git->second;
        check_top_access(tpl->loc.file, tpl->is_private, tpl->name, st.loc);
        if (st.type_args.size() != tpl->type_params.size()) {
          error(st.loc, std::format("generic {} '{}' expects {} type argument{}, got {}",
                                    tpl->is_interface ? "interface" : "class", tpl->name, tpl->type_params.size(),
                                    tpl->type_params.size() == 1 ? "" : "s", st.type_args.size()));
          continue;
        }
        std::vector<const Type*> targs;
        bool ok = true;
        for (const TypeNode& ta : st.type_args) {
          const Type* at = resolve_type(ta);
          if (!check_type_arg_valid(at, ta.loc)) {
            ok = false;
            break;
          }
          targs.push_back(at);
        }
        if (!ok) continue;
        sup = instantiate_class(tpl, targs, st.loc);
        if (!sup) continue;
      } else if (auto it = classes_by_name_.find(st.name); it != classes_by_name_.end()) {
        if (!st.type_args.empty()) {
          error(st.loc, std::format("type '{}' does not take type arguments", st.name));
          continue;
        }
        sup = it->second;
        check_top_access(sup->file_id, sup->is_private, sup->name, st.loc);
      } else {
        error(st.loc, std::format("unresolved supertype '{}'", st.name));
        continue;
      }
      if (sup == &c) {
        error(st.loc, std::format("type '{}' cannot inherit from itself", c.pretty_name()));
        continue;
      }
      if (sup->is_interface) {
        if (st.has_ctor_call)
          error(st.loc, std::format("interface '{}' does not have a constructor", sup->pretty_name()));
        if (!seen_ifaces.insert(sup).second) {
          error(st.loc, std::format("type '{}' lists interface '{}' more than once", c.pretty_name(), sup->pretty_name()));
          continue;
        }
        c.interfaces.push_back(sup);
        if (sup->is_sealed) sup->sealed_subclasses.push_back(&c);
      } else {
        if (c.is_interface) {
          error(st.loc, std::format("interface '{}' cannot extend class '{}'", c.pretty_name(), sup->pretty_name()));
          continue;
        }
        if (c.is_enum) {
          error(st.loc, std::format("enum class '{}' cannot extend class '{}'", c.pretty_name(), sup->pretty_name()));
          continue;
        }
        if (c.parent) {
          error(st.loc, std::format("class '{}' cannot inherit from multiple classes ('{}' and '{}')", c.pretty_name(),
                                    c.parent->pretty_name(), sup->pretty_name()));
          continue;
        }
        if (!sup->is_inheritable()) {
          error(st.loc, std::format("cannot inherit from final class '{}' (mark it 'open', 'abstract' or 'sealed')",
                                    sup->pretty_name()));
          continue;
        }
        if (!st.has_ctor_call) {
          error(st.loc, std::format("superclass '{}' must be initialized with constructor arguments '()'",
                                    sup->pretty_name()));
        }
        c.parent = sup;
        c.super_args = &st.ctor_args;
        if (sup->is_sealed) sup->sealed_subclasses.push_back(&c);
      }
    }
    type_env_ = std::move(saved_env);
  }

  void check_sig_match(FunSym& sub_fn, FunSym& base_fn, const std::string& base_name) {
    if (sub_fn.params.size() != base_fn.params.size()) {
      error(sub_fn.decl->loc, std::format("'{}' overrides '{}.{}' with a different number of parameters",
                                          sub_fn.name, base_name, base_fn.name));
      return;
    }
    for (std::size_t i = 0; i < sub_fn.params.size(); ++i) {
      if (sub_fn.params[i]->type != base_fn.params[i]->type) {
        error(sub_fn.params[i]->loc,
              std::format("parameter '{}' of '{}' has type {}, expected {} to match '{}.{}'",
                          sub_fn.params[i]->name, sub_fn.name, sub_fn.params[i]->type->name(),
                          base_fn.params[i]->type->name(), base_name, base_fn.name));
      }
    }
    if (!sub_fn.ret && base_fn.ret) {
      sub_fn.ret = base_fn.ret;  // expression-body override inherits expected return type
    } else if (sub_fn.ret && base_fn.ret && sub_fn.ret != base_fn.ret) {
      error(sub_fn.decl->loc, std::format("return type of '{}' is {}, expected {} to match '{}.{}'", sub_fn.name,
                                          sub_fn.ret->name(), base_fn.ret->name(), base_name, base_fn.name));
    }
  }

  bool has_iface_cycle(const ClassSym* cur, const ClassSym* target, std::unordered_set<const ClassSym*>& seen) const {
    if (cur == target) return true;
    if (!seen.insert(cur).second) return false;
    for (const ClassSym* si : cur->interfaces)
      if (has_iface_cycle(si, target, seen)) return true;
    return false;
  }

  void resolve_hierarchy_one(ClassSym& c) {
    if (c.hierarchy_resolved) return;
    c.hierarchy_resolved = true;
    resolve_supertypes_for(c);

    // Cycle check for this class/interface.
    if (c.parent) {
      std::unordered_set<const ClassSym*> seen{&c};
      ClassSym* cur = c.parent;
      while (cur) {
        if (!seen.insert(cur).second) {
          error(c.decl->loc, std::format("inheritance cycle involving class '{}'", c.pretty_name()));
          c.parent = nullptr;
          c.super_args = nullptr;
          break;
        }
        cur = cur->parent;
      }
    }
    if (c.is_interface) {
      for (auto it = c.interfaces.begin(); it != c.interfaces.end();) {
        std::unordered_set<const ClassSym*> seen;
        if (has_iface_cycle(*it, &c, seen)) {
          error(c.decl->loc, std::format("inheritance cycle involving interface '{}'", c.pretty_name()));
          it = c.interfaces.erase(it);
        } else {
          ++it;
        }
      }
    }

    if (c.parent) resolve_hierarchy_one(*c.parent);
    for (ClassSym* iface : c.interfaces) resolve_hierarchy_one(*iface);

    // Collect all transitively implemented/extended interfaces.
    std::unordered_set<const ClassSym*> seen_all;
    auto add_iface = [&](ClassSym* iface) {
      if (seen_all.insert(iface).second) c.all_interfaces.push_back(iface);
    };
    if (c.parent) {
      for (ClassSym* iface : c.parent->all_interfaces) add_iface(iface);
    }
    for (ClassSym* iface : c.interfaces) {
      add_iface(iface);
      for (ClassSym* si : iface->all_interfaces) add_iface(si);
    }

    // Check properties don't hide ancestor properties.
    if (c.parent) {
      for (PropSym* p : c.props) {
        if (PropSym* inherited = find_prop(c.parent, p->name)) {
          error(p->loc, std::format("property '{}' hides property of superclass '{}'", p->name,
                                    inherited->owner->pretty_name()));
        }
      }
    }

    // Build vtable: parent prefix first.
    if (c.parent) {
      c.vtable = c.parent->vtable;
      c.vtable_by_name = c.parent->vtable_by_name;
    }

    // Inspect own methods in declaration order.
    for (ClassMember& m : c.decl->members) {
      if (m.kind != ClassMember::Method || !m.method->sym) continue;
      FunSym& fn = *m.method->sym;
      if (c.is_interface) {
        if (fn.is_private) error(fn.decl->loc, "private methods in interfaces are not supported yet");
        if (fn.is_final) error(fn.decl->loc, "'final' is not allowed on interface methods");
        // Check if overriding a super-interface method.
        FunSym* super_im = nullptr;
        for (ClassSym* si : c.all_interfaces) {
          if (auto it = si->methods.find(fn.name); it != si->methods.end()) {
            super_im = it->second;
            check_sig_match(fn, *super_im, si->pretty_name());
          }
        }
        if (super_im && !fn.is_override)
          error(fn.decl->loc, std::format("'{}' hides member of super-interface '{}' and needs 'override'",
                                          fn.name, super_im->owner->pretty_name()));
        if (!super_im && fn.is_override) error(fn.decl->loc, std::format("'{}' overrides nothing", fn.name));
        if (!super_im) {
          uint32_t slot = static_cast<uint32_t>(c.vtable.size());
          c.vtable.push_back({fn.name, &fn, &fn});
          c.vtable_by_name[fn.name] = slot;
        }
        continue;
      }

      // Class method.
      if (fn.is_abstract && !c.is_abstract && !c.is_sealed)
        error(fn.decl->loc, std::format("abstract method '{}' cannot be declared in non-abstract class '{}'",
                                        fn.name, c.pretty_name()));
      if (fn.is_open && !c.is_inheritable())
        error(fn.decl->loc, std::format("'open' method '{}' has no effect in final class '{}'", fn.name, c.pretty_name()));
      if (fn.is_private && (fn.is_open || fn.is_abstract || fn.is_override))
        error(fn.decl->loc, std::format("method '{}' cannot be both 'private' and virtual/overriding", fn.name));
      if (fn.is_final && !fn.is_override)
        error(fn.decl->loc, "'final' is only allowed on 'override' methods (methods are final by default)");

      // Check superclass method of same name.
      FunSym* parent_m = nullptr;
      if (c.parent) {
        for (const ClassSym* p = c.parent; p; p = p->parent) {
          if (auto it = p->methods.find(fn.name); it != p->methods.end()) {
            parent_m = it->second;
            break;
          }
        }
      }
      // Check interface methods of same name.
      std::vector<FunSym*> iface_ms;
      for (ClassSym* iface : c.all_interfaces) {
        if (auto it = iface->methods.find(fn.name); it != iface->methods.end()) iface_ms.push_back(it->second);
      }

      bool overrides_something = false;
      if (parent_m) {
        overrides_something = true;
        if (!parent_m->is_virtual() || parent_m->is_final) {
          error(fn.decl->loc, std::format("cannot override final method '{}.{}'", parent_m->owner->pretty_name(), fn.name));
        } else {
          if (!fn.is_override)
            error(fn.decl->loc, std::format("'{}' hides member of superclass '{}' and needs 'override'", fn.name,
                                            parent_m->owner->pretty_name()));
          check_sig_match(fn, *parent_m, parent_m->owner->pretty_name());
        }
      }
      for (FunSym* im : iface_ms) {
        overrides_something = true;
        if (!fn.is_override)
          error(fn.decl->loc, std::format("'{}' implements member of interface '{}' and needs 'override'", fn.name,
                                          im->owner->pretty_name()));
        check_sig_match(fn, *im, im->owner->pretty_name());
      }
      if (fn.is_override && !overrides_something) {
        error(fn.decl->loc, std::format("'{}' overrides nothing", fn.name));
      }
      if (fn.is_override && !fn.is_final && c.is_inheritable()) fn.is_open = true;

      if (auto vit = c.vtable_by_name.find(fn.name); vit != c.vtable_by_name.end()) {
        c.vtable[vit->second].impl = &fn;
      } else if (fn.is_virtual()) {
        uint32_t slot = static_cast<uint32_t>(c.vtable.size());
        c.vtable.push_back({fn.name, &fn, &fn});
        c.vtable_by_name[fn.name] = slot;
      }
    }

    // Check concrete classes implement all abstract vtable slots and all interface methods.
    if (!c.is_interface && !c.is_abstract && !c.is_sealed) {
      for (const VSlotSym& vs : c.vtable) {
        if (!vs.impl || vs.impl->is_abstract) {
          error(c.decl->loc,
                std::format("class '{}' is not abstract and does not implement abstract method '{}'", c.pretty_name(),
                            vs.name));
        }
      }
      for (ClassSym* iface : c.all_interfaces) {
        for (const VSlotSym& ivs : iface->vtable) {
          FunSym* impl = find_method(&c, ivs.name);
          if (!impl || impl->is_abstract) {
            error(c.decl->loc,
                  std::format("class '{}' is not abstract and does not implement '{}.{}'", c.pretty_name(),
                              iface->pretty_name(), ivs.name));
          }
        }
      }
    }
  }

  void resolve_hierarchy() {
    // Index-based loops: resolving generic supertypes may append new ClassSyms to p_.classes.
    for (std::size_t i = 0; i < p_.classes.size(); ++i) resolve_supertypes_for(p_.classes[i]);
    for (std::size_t i = 0; i < p_.classes.size(); ++i) resolve_hierarchy_one(p_.classes[i]);
  }

  // After all expression-body return types have been inferred, verify that
  // overriding/implementing methods match their base slot's return type.
  void verify_inferred_override_returns() {
    for (ClassSym& c : p_.classes) {
      if (c.is_interface) continue;
      for (const VSlotSym& vs : c.vtable) {
        if (vs.decl && vs.impl && vs.decl != vs.impl && vs.decl->ret && vs.impl->ret &&
            !vs.decl->ret->is_error() && !vs.impl->ret->is_error() && vs.decl->ret != vs.impl->ret) {
          error(vs.impl->decl->loc,
                std::format("return type of '{}' is {}, expected {} to match '{}.{}'", vs.impl->name,
                            vs.impl->ret->name(), vs.decl->ret->name(), vs.decl->owner->name, vs.decl->name));
        }
      }
      for (ClassSym* iface : c.all_interfaces) {
        for (const VSlotSym& ivs : iface->vtable) {
          FunSym* imp = find_method(&c, ivs.name);
          if (imp && imp != ivs.decl && imp->owner == &c && ivs.decl->ret && imp->ret &&
              !ivs.decl->ret->is_error() && !imp->ret->is_error() && ivs.decl->ret != imp->ret) {
            error(imp->decl->loc,
                  std::format("return type of '{}' is {}, expected {} to match '{}.{}'", imp->name, imp->ret->name(),
                              ivs.decl->ret->name(), iface->name, ivs.decl->name));
          }
        }
      }
    }
  }

  void check_enum_entries() {
    for (ClassSym& c : p_.classes) {
      if (!c.is_enum) continue;
      for (EnumEntryDecl& entry : c.decl->enum_entries) {
        FnState st;
        st.global_initialized = 0;  // enum entries run before user top-level properties
        FnState* saved = cur_;
        cur_ = &st;
        push_scope();
        bool mutates = false;
        check_args_list(entry.loc, mutates, entry.args, c.ctor->params, c.name, c.type);
        pop_scope();
        cur_ = saved;
      }
    }
  }

  void check_global(GlobalSym& g) {
    g.state = GlobalSym::State::InProgress;
    auto saved_env = std::move(type_env_);
    type_env_.clear();
    FnState st;
    st.global_initialized = g.index;
    FnState* saved = cur_;
    cur_ = &st;
    push_scope();
    GlobalDecl& gd = *g.decl;
    const Type* declared = gd.type ? g.type : nullptr;
    const Type* t = check(*gd.init, declared, true);
    if (declared) {
      require(*gd.init, declared);
    } else {
      t = infer_decl_type(t, gd.loc, "the type of property", gd.name);
      if (t->is_unit() || t->is_nothing()) {
        if (t->is_unit()) error(gd.loc, "properties of type Unit are not supported");
        t = tc_.error();
      }
      g.type = t;
    }
    pop_scope();
    cur_ = saved;
    type_env_ = std::move(saved_env);
    g.state = GlobalSym::State::Done;
  }

  const Type* ensure_global_type(GlobalSym* g, SourceLoc loc) {
    if (g->type) return g->type;
    if (g->state == GlobalSym::State::Pending && inference_depth_ < kMaxInferenceDepth) {
      ++inference_depth_;
      bool saved = allow_int_to_double_;
      allow_int_to_double_ = false;
      check_global(*g);
      allow_int_to_double_ = saved;
      --inference_depth_;
    }
    if (g->type) return g->type;
    error(loc, std::format("cannot infer the type of property '{}' here (its initializer depends on it); "
                           "declare its type", g->name));
    return tc_.error();
  }

  void check_function(FunSym& fn) {
    fn.state = FunSym::State::InProgress;
    auto saved_env = std::move(type_env_);
    type_env_ = !fn.type_env.empty() ? fn.type_env : (fn.owner ? fn.owner->type_env : std::unordered_map<std::string, const Type*>{});
    FnState st;
    st.fn = &fn;
    FnState* saved = cur_;
    cur_ = &st;

    push_scope();
    if (fn.is_ctor) {
      // Only plain constructor parameters live in the constructor's local
      // scope; `val`/`var` parameters are accessed through their properties
      // (already initialized on `this` before body initializers and `init`).
      const auto& decl_params = fn.owner->decl->params;
      for (std::size_t i = 0; i < fn.params.size(); ++i)
        if (decl_params[i].kind == CtorParam::Plain)
          cur_->scopes.back().try_emplace(fn.params[i]->name, fn.params[i]);
      check_ctor_body(fn);
    } else {
      for (VarSym* param : fn.params) declare(param);
      FunDecl& decl = *fn.decl;
      if (decl.expr_body) {
        const Type* t = check(*decl.body, fn.ret, true);
        if (!fn.ret) fn.ret = infer_decl_type(t, decl.loc, "the return type of", fn.name);
        else require(*decl.body, fn.ret);
      } else {
        auto& body = *decl.body->as<BlockExpr>();
        const Type* t = check_block(body, nullptr, false, /*new_scope=*/true);
        if (!fn.ret->is_unit() && !fn.ret->is_error() && !t->is_nothing())
          error(body.rbrace, std::format("missing 'return' in function '{}' with return type {}",
                                         fn.name, fn.ret->name()));
      }
    }
    pop_scope();

    cur_ = saved;
    type_env_ = std::move(saved_env);
    fn.state = FunSym::State::Done;
  }

  // The type of a declaration inferred from its initializer / expression body.
  const Type* infer_decl_type(const Type* t, SourceLoc loc, std::string_view what, const std::string& name) {
    if (t->is(TypeKind::Range)) return tc_.error();
    if (t->is(TypeKind::Null)) {
      error(loc, std::format("cannot infer {} '{}' from 'null'; declare a nullable type such as 'Foo?'", what, name));
      return tc_.error();
    }
    return t;
  }

  // Property initializers and init blocks, in source order.
  void check_ctor_body(FunSym& fn) {
    ClassSym& c = *fn.owner;
    if (c.parent && c.super_args) {
      // Check superclass constructor arguments with all primary ctor params in scope, but no `this`.
      FnState st;
      FnState* saved = cur_;
      cur_ = &st;
      push_scope();
      for (VarSym* p : fn.params) cur_->scopes.back().try_emplace(p->name, p);
      bool mutates = false;
      check_args_list(c.decl->loc, mutates, *c.super_args, c.parent->ctor->params, c.parent->name, c.parent->type);
      pop_scope();
      cur_ = saved;
    }
    uint32_t initialized = 0;
    while (initialized < c.props.size() && !c.props[initialized]->decl) ++initialized;
    cur_->ctor_initialized = initialized;
    for (ClassMember& m : c.decl->members) {
      if (m.kind == ClassMember::Property) {
        PropSym* prop = nullptr;
        for (PropSym* p : c.props)
          if (p->decl == m.prop.get()) prop = p;
        PropertyDecl& pd = *m.prop;
        const Type* declared = pd.type ? prop->type : nullptr;
        const Type* t = check(*pd.init, declared, true);
        if (declared) {
          require(*pd.init, declared);
        } else {
          t = infer_decl_type(t, pd.loc, "the type of property", pd.name);
          if (t->is_unit() || t->is_nothing()) {
            if (t->is_unit()) error(pd.loc, "properties of type Unit are not supported");
            t = tc_.error();
          }
          prop->type = t;
        }
        cur_->ctor_initialized = prop->index + 1;
      } else if (m.kind == ClassMember::Init) {
        check_block(*m.init, nullptr, false, true);
      }
    }
    for (PropSym* p : c.props)
      if (!p->type) p->type = tc_.error();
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

  // Checks that `e` (already checked) can be used as a `want`.
  bool require(const Expr& e, const Type* want) {
    const Type* t = e.type;
    if (assignable(t, want)) return true;
    if (t->is(TypeKind::Null))
      error(start_of(e), std::format("null cannot be a value of the non-null type {}", want->name()));
    else
      error(start_of(e), std::format("type mismatch: expected {}, found {}", want->name(), t->name()));
    return false;
  }

  // Checks a condition: must be Boolean.
  void check_cond(Expr& e) {
    check(e, tc_.boolean(), true);
    require(e, tc_.boolean());
  }

  // Locals known non-null when a condition is true / false.
  struct Flow {
    Facts t, f;
  };

  // A local variable named directly by `e` (for smart casts).
  static VarSym* local_of(const Expr& e) {
    const auto* n = e.as<NameExpr>();
    return n ? n->sym : nullptr;
  }

  // Checks a Boolean condition and returns the smart-cast facts that hold
  // when it is true and when it is false. Leaves cur_->facts unspecified.
  Flow check_cond_flow(Expr& e) {
    if (auto* u = e.as<UnaryExpr>(); u && u->op == UnaryOp::Not) {
      Flow f = check_cond_flow(*u->operand);
      u->mutates = u->operand->mutates;
      u->type = check_not_type(*u);
      return {f.f, f.t};
    }
    if (auto* b = e.as<BinaryExpr>(); b && (b->op == BinaryOp::AndAnd || b->op == BinaryOp::OrOr)) {
      bool is_and = b->op == BinaryOp::AndAnd;
      Flow l = check_cond_flow(*b->lhs);
      require(*b->lhs, tc_.boolean());
      cur_->facts = is_and ? l.t : l.f;
      Flow r = check_cond_flow(*b->rhs);
      require(*b->rhs, tc_.boolean());
      b->mutates = b->lhs->mutates || b->rhs->mutates;
      b->type = logic_type(*b);
      if (is_and) return {r.t, intersect_facts(l.f, r.f)};
      return {intersect_facts(l.t, r.t), r.f};
    }
    check_cond(e);
    Flow out{cur_->facts, cur_->facts};
    if (auto* b = e.as<BinaryExpr>(); b && is_equality(b->op)) {
      // `x != null`, `null == x`, ...
      Expr* other = nullptr;
      if (b->rhs->as<NullLit>()) other = b->lhs.get();
      else if (b->lhs->as<NullLit>()) other = b->rhs.get();
      VarSym* v = other ? local_of(*other) : nullptr;
      if (v) {
        bool eq = b->op == BinaryOp::Eq || b->op == BinaryOp::Identical;
        narrow_non_null(eq ? out.f : out.t, v);
      }
    } else if (auto* ie = e.as<IsExpr>()) {
      VarSym* v = local_of(*ie->operand);
      if (v && ie->target_type && !ie->target_type->is_error() && !ie->target_type->nullable()) {
        narrow_fact(ie->negated ? out.f : out.t, v, ie->target_type);
      }
    }
    return out;
  }

  const Type* check_not_type(UnaryExpr& u) {
    const Type* t = u.operand->type;
    if (const Type* p = poisoned({t})) return p;
    if (!t->is(TypeKind::Boolean)) {
      error(u.loc, std::format("operator '!' cannot be applied to {}", t->name()));
      return tc_.error();
    }
    return t;
  }

  const Type* logic_type(BinaryExpr& b) {
    if (const Type* p = poisoned({b.lhs->type})) return p;
    if (b.lhs->type->is_error() || b.rhs->type->is_error()) return tc_.error();
    return tc_.boolean();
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
    bool hint = other && (other->is_numeric() || other->is(TypeKind::Byte));
    return check(e, hint ? other : nullptr, true);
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
    if (const Type* j = join(a, b)) {
      if (j->is_nullable_primitive()) {
        error(loc, std::format("the {} expression would have type {}; nullable {} is not supported yet "
                               "(it would need boxing)", what, j->name(), tc_.non_null(j)->name()));
        return tc_.error();
      }
      return j;
    }
    if ((a->is(TypeKind::Null) && b->is_primitive_kind()) || (b->is(TypeKind::Null) && a->is_primitive_kind())) {
      const Type* prim = a->is(TypeKind::Null) ? b : a;
      error(loc, std::format("the {} expression would have type {}?; nullable {} is not supported yet "
                             "(it would need boxing)", what, prim->name(), prim->name()));
      return tc_.error();
    }
    error(loc, std::format("incompatible types in {} branches: {} and {}", what, a->name(), b->name()));
    return tc_.error();
  }

  // The message Kotlin gives for `x.foo` with a nullable `x`.
  void nullable_receiver_error(SourceLoc loc, const Type* t) {
    error(loc, std::format("only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable "
                           "receiver of type {}", t->name()));
  }

  // --- expressions ---------------------------------------------------------------------

  // Checks `e` and returns its type (also stored in e.type). `expected` is a
  // hint used to type integer literals (and `null`); callers check
  // compatibility with require(). `used` says whether the value is needed
  // (affects if/when/blocks).
  //
  // A safe call that yields a primitive (`p?.x` with `x: Int`) has type `Int?`,
  // which kit cannot represent (it would need boxing). It is accepted only
  // where no value is needed, or where `?:` or `!!` consumes it directly
  // (they set allow_nullable_primitive_).
  const Type* check(Expr& e, const Type* expected, bool used) {
    bool allow_np = std::exchange(allow_nullable_primitive_, false) || !used;
    const Type* t = check_inner(e, expected, used, allow_np);
    e.type = t;
    return t;
  }

  const Type* check_inner(Expr& e, const Type* expected, bool used, bool allow_np) {
    switch (e.kind) {
      case ExprKind::IntLit: return check_int_lit(static_cast<IntLit&>(e), expected);
      case ExprKind::DoubleLit: return tc_.double_();
      case ExprKind::BoolLit: return tc_.boolean();
      case ExprKind::StringLit: return tc_.string();
      case ExprKind::CharLit: return tc_.char_();
      case ExprKind::NullLit: return tc_.null();
      case ExprKind::This: {
        auto& t = static_cast<ThisExpr&>(e);
        if (!cur_->fn || !cur_->fn->this_var) {
          error(t.loc, "'this' is not defined in this context (only in methods and initializers)");
          return tc_.error();
        }
        t.sym = cur_->fn->this_var;
        return t.sym->type;
      }
      case ExprKind::Super: {
        error(e.loc, "'super' can only be used to call a superclass method (e.g. 'super.foo()')");
        return tc_.error();
      }
      case ExprKind::Name: return check_name(static_cast<NameExpr&>(e));
      case ExprKind::Unary: return check_unary(static_cast<UnaryExpr&>(e), expected);
      case ExprKind::Binary: return check_binary(static_cast<BinaryExpr&>(e));
      case ExprKind::IncDec: return check_incdec(static_cast<IncDecExpr&>(e));
      case ExprKind::Call: return check_call(static_cast<CallExpr&>(e), expected);
      case ExprKind::MemberCall: return check_member_call(static_cast<MemberCallExpr&>(e), allow_np);
      case ExprKind::Member: return check_member(static_cast<MemberExpr&>(e), allow_np);
      case ExprKind::Index: return check_index(static_cast<IndexExpr&>(e));
      case ExprKind::NotNull: return check_not_null(static_cast<NotNullExpr&>(e), expected);
      case ExprKind::Elvis: return check_elvis(static_cast<ElvisExpr&>(e), expected);
      case ExprKind::Is: return check_is(static_cast<IsExpr&>(e));
      case ExprKind::Cast: return check_cast(static_cast<CastExpr&>(e));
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
    if (expected && expected->is(TypeKind::Byte) && !expected->nullable()) {
      if (lit.magnitude > (lit.negative ? 128u : 127u)) {
        error(lit.loc, std::format("integer literal {} is out of range for Byte", text));
        return tc_.error();
      }
      return tc_.byte();
    }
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

  // Reading property `p` of `this` (explicitly or implicitly) in a constructor
  // before its initializer has run is an error.
  void check_prop_initialized(const PropSym* p, SourceLoc loc) {
    if (cur_->fn && cur_->fn->is_ctor && p->owner == cur_->fn->owner && p->index >= cur_->ctor_initialized)
      error(loc, std::format("property '{}' must be initialized before it is used", p->name));
  }

  void check_global_initialized(const GlobalSym* g, SourceLoc loc) {
    if (!cur_->fn && !g->enum_owner && g->index >= cur_->global_initialized)
      error(loc, std::format("property '{}' must be initialized before it is used", g->name));
  }

  const Type* ensure_prop_type(PropSym* p, SourceLoc loc) {
    if (p->type) return p->type;
    FunSym& ctor = *p->owner->ctor;
    if (ctor.state == FunSym::State::Pending && inference_depth_ < kMaxInferenceDepth) {
      ++inference_depth_;
      bool saved = allow_int_to_double_;
      allow_int_to_double_ = false;
      check_function(ctor);
      allow_int_to_double_ = saved;
      --inference_depth_;
    }
    if (p->type) return p->type;
    error(loc, std::format("cannot infer the type of property '{}' here (its initializer depends on it); "
                           "declare its type", p->name));
    return tc_.error();
  }

  const Type* check_name(NameExpr& n) {
    if (VarSym* v = lookup(n.name)) {
      n.sym = v;
      if (auto it = cur_->facts.find(v); it != cur_->facts.end()) return it->second;  // smart cast
      return v->type;
    }
    if (ClassSym* c = cur_class()) {
      if (PropSym* prop = find_prop(c, n.name)) {
        n.prop = prop;
        check_member_access(prop->owner, prop->is_private, prop->name, n.loc);
        check_prop_initialized(n.prop, n.loc);
        return ensure_prop_type(n.prop, n.loc);
      }
    }
    if (auto it = globals_by_name_.find(n.name); it != globals_by_name_.end()) {
      n.global = it->second;
      check_top_access(n.global->loc.file, n.global->is_private, n.global->name, n.loc);
      check_global_initialized(n.global, n.loc);
      return ensure_global_type(n.global, n.loc);
    }
    if (funs_by_name_.contains(n.name) || generic_funs_by_name_.contains(n.name) ||
        (cur_class() && (find_method(cur_class(), n.name) || cur_class()->generic_methods.contains(n.name))))
      error(n.loc, std::format("function '{}' cannot be used as a value (call it with '()')", n.name));
    else if (auto it = classes_by_name_.find(n.name); it != classes_by_name_.end()) {
      if (it->second->is_enum)
        error(n.loc, std::format("enum class '{}' cannot be used as a value (access an entry like '{}.Entry')", n.name,
                                 n.name));
      else if (it->second->is_interface)
        error(n.loc, std::format("interface '{}' cannot be used as a value", n.name));
      else
        error(n.loc, std::format("class '{}' cannot be used as a value (call its constructor with '()')", n.name));
    } else if (auto git = generic_classes_by_name_.find(n.name); git != generic_classes_by_name_.end()) {
      if (git->second->is_interface)
        error(n.loc, std::format("interface '{}' cannot be used as a value", n.name));
      else
        error(n.loc, std::format("class '{}' cannot be used as a value (call its constructor with '()')", n.name));
    } else
      error(n.loc, std::format("unresolved reference '{}'", n.name));
    return tc_.error();
  }

  const Type* check_unary(UnaryExpr& u, const Type* expected) {
    if (u.op == UnaryOp::Not) {
      check(*u.operand, tc_.boolean(), true);
      u.mutates = u.operand->mutates;
      return check_not_type(u);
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
      Flow f = check_cond_flow(b);
      cur_->facts = intersect_facts(f.t, f.f);
      return b.type;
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
    auto cannot = [&] {
      error(b.loc, std::format("operator '{}' cannot be applied to {} and {}", binary_op_text(b.op),
                               lt->name(), rt->name()));
      return tc_.error();
    };
    if (is_equality(b.op) && (lt->is_ref() || rt->is_ref())) {
      if (!lt->is_ref() || !rt->is_ref()) return cannot();
      bool with_null = lt->is(TypeKind::Null) || rt->is(TypeKind::Null);
      const Type* lb = tc_.non_null(lt);
      const Type* rb = tc_.non_null(rt);
      bool ref_compat = with_null || lb == rb || assignable(lb, rb) || assignable(rb, lb) ||
                        (lb->is(TypeKind::Class) && rb->is(TypeKind::Class) &&
                         (lb->cls()->is_interface || rb->cls()->is_interface));
      if (!ref_compat) return cannot();
      if (!with_null && lt->is(TypeKind::String) && (b.op == BinaryOp::Eq || b.op == BinaryOp::Ne)) {
        if (!p_.string_equals_fn) {
          error(b.loc, std::format("comparing strings with '{}' is not supported yet (only with null); "
                                   "'===' compares identity", binary_op_text(b.op)));
          return tc_.error();
        }
      }
      return tc_.boolean();
    }
    if (b.op == BinaryOp::Add && lt->is(TypeKind::String) && !lt->nullable() &&
        rt->is(TypeKind::String) && !rt->nullable() && p_.string_plus_fn) {
      return tc_.string();
    }
    if (b.op == BinaryOp::Identical || b.op == BinaryOp::NotIdentical) return cannot();
    bool ok = false;
    if (lt == rt) {
      if (is_arith(b.op)) ok = lt->is_numeric();
      else if (is_compare(b.op)) ok = lt->is_numeric() || lt->is(TypeKind::Byte) || lt->is(TypeKind::Char);
      else ok = lt->has_value();
    }
    if (!ok) return cannot();
    return is_arith(b.op) ? lt : tc_.boolean();
  }

  // An assignable location, resolved by check_assign_target.
  struct Target {
    VarSym* var = nullptr;  // a local
    const Type* type = nullptr;
  };

  // Resolves the target of an assignment or ++/--: a `var` local, a `var`
  // property (`x` in a method, `p.x`), or an array / indexable element. Returns
  // a null type after reporting an error.
  Target check_assign_target(Expr& target, std::string_view what, bool needs_read = true) {
    auto val_error = [&](SourceLoc loc, const std::string& name) {
      error(loc, std::format("'{}' is a val and cannot be reassigned", name));
    };
    if (auto* n = target.as<NameExpr>()) {
      if (VarSym* v = lookup(n->name)) {
        n->sym = v;
        n->type = v->type;
        if (v->type->is_error()) return {};
        if (v->is_val) {
          val_error(n->loc, n->name);
          return {};
        }
        return {v, v->type};
      }
      if (ClassSym* c = cur_class()) {
        if (PropSym* prop = find_prop(c, n->name)) {
          n->prop = prop;
          check_member_access(prop->owner, prop->is_private, prop->name, n->loc);
          check_prop_initialized(n->prop, n->loc);
          n->type = ensure_prop_type(n->prop, n->loc);
          if (n->prop->is_val) {
            val_error(n->loc, n->name);
            return {};
          }
          return {nullptr, n->type->is_error() ? nullptr : n->type};
        }
      }
      if (auto it = globals_by_name_.find(n->name); it != globals_by_name_.end()) {
        n->global = it->second;
        check_top_access(n->global->loc.file, n->global->is_private, n->global->name, n->loc);
        check_global_initialized(n->global, n->loc);
        n->type = ensure_global_type(n->global, n->loc);
        if (n->global->is_val) {
          val_error(n->loc, n->name);
          return {};
        }
        return {nullptr, n->type->is_error() ? nullptr : n->type};
      }
      check(target, nullptr, true);  // reports the unresolved name
      return {};
    }
    if (auto* m = target.as<MemberExpr>()) {
      if (ClassSym* ec = resolve_enum_receiver(*m->receiver)) {
        check_top_access(ec->file_id, ec->is_private, ec->name, m->receiver->loc);
        m->type = tc_.error();
        if (m->name == "entries" || ec->enum_entries_by_name.contains(m->name)) {
          val_error(m->name_loc, m->name);
        } else {
          error(m->name_loc, std::format("unresolved enum entry '{}' on '{}'", m->name, ec->name));
        }
        return {};
      }
      const Type* rt = check(*m->receiver, nullptr, true);
      m->mutates = m->receiver->mutates;
      if (rt->is_nothing()) {
        m->type = tc_.nothing();
        return {nullptr, tc_.nothing()};
      }
      m->type = tc_.error();
      if (rt->is_error()) return {};
      if (m->safe) {
        error(m->name_loc, std::format("{} through '?.' is not supported yet", what));
        return {};
      }
      if (rt->nullable()) {
        nullable_receiver_error(m->name_loc, rt);
        return {};
      }
      if (ClassSym* c = class_of(rt)) {
        PropSym* prop = find_prop(c, m->name);
        if (!prop) {
          error(m->name_loc, std::format("unresolved reference '{}' on {}", m->name, rt->name()));
          return {};
        }
        m->prop = prop;
        check_member_access(prop->owner, m->prop->is_private, m->prop->name, m->name_loc);
        if (m->receiver->as<ThisExpr>()) check_prop_initialized(m->prop, m->name_loc);
        m->type = ensure_prop_type(m->prop, m->name_loc);
        if (m->prop->is_val) {
          val_error(m->name_loc, m->name);
          return {};
        }
        return {nullptr, m->type->is_error() ? nullptr : m->type};
      }
      if ((rt->is(TypeKind::String) && m->name == "length") ||
          (rt->is(TypeKind::Array) && (m->name == "size" || m->name == "lastIndex"))) {
        val_error(m->name_loc, m->name);
        return {};
      }
      error(m->name_loc, std::format("unresolved reference '{}' on {}", m->name, rt->name()));
      return {};
    }
    if (auto* x = target.as<IndexExpr>()) {
      const Type* tt = check(*x->target, nullptr, true);
      if (tt->is_error()) {
        check(*x->index, nullptr, true);
        x->type = tc_.error();
        return {};
      }
      if (tt->is_nothing()) {
        check(*x->index, nullptr, true);
        x->type = tc_.nothing();
        return {nullptr, tc_.nothing()};
      }
      if (tt->nullable()) {
        check(*x->index, nullptr, true);
        nullable_receiver_error(x->loc, tt);
        x->type = tc_.error();
        return {};
      }
      if (tt->is(TypeKind::Array)) {
        const Type* it = check(*x->index, tc_.int_(), true);
        x->mutates = x->target->mutates || x->index->mutates;
        if (const Type* p = poisoned({it})) {
          x->type = p;
          return p->is_nothing() ? Target{nullptr, tc_.nothing()} : Target{};
        }
        if (!require(*x->index, tc_.int_())) {
          x->type = tc_.error();
          return {};
        }
        x->type = tt->elem();
        return {nullptr, x->type};
      }
      if (ClassSym* c = class_of(tt)) {
        FunSym* set_fn = find_method(c, "set");
        if (!set_fn || set_fn->params.size() != 2) {
          check(*x->index, nullptr, true);
          error(x->loc, std::format("a value of type {} does not support indexed assignment (no 2-arg 'set' method)",
                                    tt->name()));
          x->type = tc_.error();
          return {};
        }
        check_member_access(set_fn->owner, set_fn->is_private, set_fn->name, x->loc);
        const Type* idx_want = set_fn->params[0]->type;
        const Type* val_want = set_fn->params[1]->type;
        const Type* it = check(*x->index, idx_want, true);
        x->mutates = x->target->mutates || x->index->mutates;
        if (const Type* p = poisoned({it})) {
          x->type = p;
          return p->is_nothing() ? Target{nullptr, tc_.nothing()} : Target{};
        }
        if (!require(*x->index, idx_want)) {
          x->type = tc_.error();
          return {};
        }
        if (needs_read) {
          FunSym* get_fn = find_method(c, "get");
          if (!get_fn || get_fn->params.size() != 1 || get_fn->params[0]->type != idx_want) {
            error(x->loc, std::format("a value of type {} does not support compound indexed assignment (no matching 'get')",
                                      tt->name()));
            x->type = tc_.error();
            return {};
          }
          check_member_access(get_fn->owner, get_fn->is_private, get_fn->name, x->loc);
          const Type* gr = ensure_return_type(*get_fn, x->loc);
          if (gr != val_want && !gr->is_error()) {
            error(x->loc, std::format("indexed '{}' on {} requires 'get' ({}) and 'set' ({}) to use the same value type",
                                      what, tt->name(), gr->name(), val_want->name()));
            x->type = tc_.error();
            return {};
          }
          x->get_fn = get_fn;
        }
        x->set_fn = set_fn;
        x->dispatch_owner = c;
        x->type = val_want;
        return {nullptr, val_want};
      }
      check(*x->index, nullptr, true);
      error(x->loc, std::format("a value of type {} cannot be indexed", tt->name()));
      x->type = tc_.error();
      return {};
    }
    check(target, nullptr, true);
    error(start_of(target), std::format("invalid target for {}", what));
    return {};
  }

  const Type* check_incdec(IncDecExpr& e) {
    e.mutates = true;
    Target t = check_assign_target(*e.target, e.increment ? "'++'" : "'--'");
    if (!t.type) return tc_.error();
    if (t.type->is_nothing()) return tc_.nothing();
    if (!t.type->is_numeric()) {
      error(e.loc, std::format("operator '{}' cannot be applied to {}", e.increment ? "++" : "--", t.type->name()));
      return tc_.error();
    }
    return t.type;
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

  // Checks call arguments against parameters. Returns the result type
  // (`ret`, Error or Nothing).
  const Type* check_args_list(SourceLoc call_loc, bool& mutates, std::vector<ExprPtr>& args,
                              const std::vector<VarSym*>& params, const std::string& name, const Type* ret) {
    bool bad = false;
    std::vector<const Type*> arg_types;
    for (std::size_t i = 0; i < args.size(); ++i) {
      Expr& a = *args[i];
      const Type* want = i < params.size() ? params[i]->type : nullptr;
      arg_types.push_back(check(a, want, true));
      mutates = mutates || a.mutates;
      if (want && !require(a, want)) bad = true;
      if (a.type->is(TypeKind::Unit)) {
        error(start_of(a), "a Unit value cannot be passed as an argument");
        bad = true;
      }
    }
    if (args.size() > params.size()) {
      error(start_of(*args[params.size()]),
            std::format("too many arguments for '{}': expected {}, got {}", name, params.size(), args.size()));
      bad = true;
    } else if (args.size() < params.size()) {
      error(call_loc, std::format("no value passed for parameter '{}' of '{}' (expected {} argument{}, got {})",
                                  params[args.size()]->name, name, params.size(), params.size() == 1 ? "" : "s",
                                  args.size()));
      bad = true;
    }
    if (bad) return tc_.error();
    for (const Type* t : arg_types)
      if (t->is_error()) return tc_.error();
    for (const Type* t : arg_types)
      if (t->is_nothing()) return tc_.nothing();
    return ret;
  }

  const Type* check_args(Expr& call, std::vector<ExprPtr>& args, const std::vector<VarSym*>& params,
                         const std::string& name, const Type* ret) {
    return check_args_list(call.loc, call.mutates, args, params, name, ret);
  }

  // Checks already-checked call arguments against parameters.
  const Type* check_checked_args(SourceLoc call_loc, std::vector<ExprPtr>& args, const std::vector<VarSym*>& params,
                                 const std::string& name, const Type* ret) {
    bool bad = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
      Expr& a = *args[i];
      const Type* want = i < params.size() ? params[i]->type : nullptr;
      if (want && !require(a, want)) bad = true;
      if (a.type->is(TypeKind::Unit)) {
        error(start_of(a), "a Unit value cannot be passed as an argument");
        bad = true;
      }
    }
    if (args.size() > params.size()) {
      error(start_of(*args[params.size()]),
            std::format("too many arguments for '{}': expected {}, got {}", name, params.size(), args.size()));
      bad = true;
    } else if (args.size() < params.size()) {
      error(call_loc, std::format("no value passed for parameter '{}' of '{}' (expected {} argument{}, got {})",
                                  params[args.size()]->name, name, params.size(), params.size() == 1 ? "" : "s",
                                  args.size()));
      bad = true;
    }
    if (bad) return tc_.error();
    for (const auto& a : args)
      if (a->type->is_error()) return tc_.error();
    for (const auto& a : args)
      if (a->type->is_nothing()) return tc_.nothing();
    return ret;
  }

  static bool type_node_uses_params(const TypeNode& tn, const std::unordered_set<std::string>& tp_names) {
    if (tn.args.empty() && tp_names.contains(tn.name)) return true;
    for (const TypeNode& a : tn.args)
      if (type_node_uses_params(a, tp_names)) return true;
    return false;
  }

  void unify_type_pattern(const TypeNode& pat, const Type* actual, const std::unordered_set<std::string>& tp_names,
                          std::unordered_map<std::string, const Type*>& inferred) {
    if (!actual || actual->is_error() || actual->is_nothing()) return;
    if (pat.args.empty() && tp_names.contains(pat.name)) {
      if (actual->is(TypeKind::Null)) return;  // cannot bind T from bare null
      const Type* cand = pat.nullable ? tc_.non_null(actual) : actual;
      auto it = inferred.find(pat.name);
      if (it == inferred.end()) {
        inferred[pat.name] = cand;
      } else if (const Type* j = join(it->second, cand)) {
        it->second = j;
      }
      return;
    }
    const Type* base = tc_.non_null(actual);
    if (pat.name == "Array" && pat.args.size() == 1 && base->is(TypeKind::Array)) {
      unify_type_pattern(pat.args[0], base->elem(), tp_names, inferred);
      return;
    }
    if (base->is(TypeKind::Class) && !pat.args.empty()) {
      const ClassSym* cls = base->cls();
      auto try_match = [&](const ClassSym* c) -> bool {
        if (c && c->generic_template && c->generic_template->name == pat.name &&
            c->type_args.size() == pat.args.size()) {
          for (std::size_t i = 0; i < pat.args.size(); ++i)
            unify_type_pattern(pat.args[i], c->type_args[i], tp_names, inferred);
          return true;
        }
        return false;
      };
      if (try_match(cls)) return;
      for (const ClassSym* p = cls->parent; p; p = p->parent)
        if (try_match(p)) return;
      for (const ClassSym* iface : cls->all_interfaces)
        if (try_match(iface)) return;
    }
  }

  void match_expected_class_supertypes(const ClassDecl* tpl, const ClassSym* exp_cls,
                                       const std::unordered_set<std::string>& tp_names,
                                       std::unordered_map<std::string, const Type*>& inferred, int depth = 0) {
    if (!tpl || !exp_cls || !exp_cls->generic_template || depth > 16) return;
    if (exp_cls->generic_template == tpl) {
      for (std::size_t i = 0; i < tpl->type_params.size() && i < exp_cls->type_args.size(); ++i) {
        if (!inferred.contains(tpl->type_params[i].name)) inferred[tpl->type_params[i].name] = exp_cls->type_args[i];
      }
      return;
    }
    for (const SuperTypeEntry& st : tpl->supertypes) {
      if (st.name == exp_cls->generic_template->name && st.type_args.size() == exp_cls->type_args.size()) {
        for (std::size_t i = 0; i < st.type_args.size(); ++i)
          unify_type_pattern(st.type_args[i], exp_cls->type_args[i], tp_names, inferred);
        return;
      }
      if (auto git = generic_classes_by_name_.find(st.name); git != generic_classes_by_name_.end()) {
        const ClassDecl* sup_tpl = git->second;
        if (st.type_args.size() == sup_tpl->type_params.size()) {
          std::unordered_set<std::string> sup_tps;
          for (const TypeParam& tp : sup_tpl->type_params) sup_tps.insert(tp.name);
          std::unordered_map<std::string, const Type*> sup_inf;
          match_expected_class_supertypes(sup_tpl, exp_cls, sup_tps, sup_inf, depth + 1);
          for (std::size_t i = 0; i < sup_tpl->type_params.size(); ++i) {
            if (auto it = sup_inf.find(sup_tpl->type_params[i].name); it != sup_inf.end())
              unify_type_pattern(st.type_args[i], it->second, tp_names, inferred);
          }
        }
      }
    }
  }

  // Infers type arguments for a generic function or constructor call.
  // Returns resolved type args (empty on error) and sets `args_checked` if
  // `call_args` were checked during inference.
  std::vector<const Type*> resolve_or_infer_type_args(
      const std::string& callee_name, SourceLoc call_loc, const std::vector<TypeParam>& type_params,
      const std::vector<TypeNode>& param_type_nodes, const TypeNode* ret_type_node, const ClassDecl* ctor_tpl,
      const std::vector<TypeNode>& explicit_type_args, std::vector<ExprPtr>& call_args, bool& call_mutates,
      const Type* expected, bool& args_checked) {
    args_checked = false;
    if (!explicit_type_args.empty()) {
      if (explicit_type_args.size() != type_params.size()) {
        for (auto& a : call_args) check(*a, nullptr, true);
        args_checked = true;
        error(call_loc, std::format("'{}' expects {} type argument{}, got {}", callee_name, type_params.size(),
                                    type_params.size() == 1 ? "" : "s", explicit_type_args.size()));
        return {};
      }
      std::vector<const Type*> out;
      out.reserve(explicit_type_args.size());
      for (const TypeNode& ta : explicit_type_args) {
        const Type* t = resolve_type(ta);
        if (!check_type_arg_valid(t, ta.loc)) {
          for (auto& a : call_args) check(*a, nullptr, true);
          args_checked = true;
          return {};
        }
        out.push_back(t);
      }
      return out;
    }

    std::unordered_set<std::string> tp_names;
    for (const TypeParam& tp : type_params) tp_names.insert(tp.name);
    std::unordered_map<std::string, const Type*> inferred;

    // 1. Try matching against expected return type first (handles `val xs: List<Int> = ArrayList()`).
    if (expected && !expected->is_error() && !expected->is_nothing()) {
      const Type* eb = tc_.non_null(expected);
      if (ret_type_node) {
        unify_type_pattern(*ret_type_node, expected, tp_names, inferred);
      } else if (ctor_tpl && eb->is(TypeKind::Class)) {
        match_expected_class_supertypes(ctor_tpl, eb->cls(), tp_names, inferred);
      }
    }

    // If all type args were inferred from expected, don't pre-check args; let normal check_args give hints!
    bool all_bound = inferred.size() == type_params.size();
    if (!all_bound) {
      args_checked = true;
      for (std::size_t i = 0; i < call_args.size(); ++i) {
        const Type* hint = nullptr;
        if (i < param_type_nodes.size()) {
          if (!type_node_uses_params(param_type_nodes[i], tp_names)) {
            hint = resolve_type(param_type_nodes[i]);
            if (hint->is_error()) hint = nullptr;
          } else if (param_type_nodes[i].args.empty()) {
            if (auto it = inferred.find(param_type_nodes[i].name); it != inferred.end()) {
              hint = param_type_nodes[i].nullable ? tc_.nullable(it->second) : it->second;
            }
          }
        }
        const Type* at = check(*call_args[i], hint, true);
        call_mutates = call_mutates || call_args[i]->mutates;
        if (i < param_type_nodes.size()) unify_type_pattern(param_type_nodes[i], at, tp_names, inferred);
      }
    }

    std::vector<const Type*> out;
    out.reserve(type_params.size());
    for (const TypeParam& tp : type_params) {
      auto it = inferred.find(tp.name);
      if (it == inferred.end() || !it->second || it->second->is_error()) {
        error(call_loc, std::format("cannot infer type argument for '{}' in '{}'; specify it explicitly", tp.name,
                                    callee_name));
        return {};
      }
      if (!check_type_arg_valid(it->second, call_loc)) return {};
      out.push_back(it->second);
    }
    return out;
  }

  const Type* finish_generic_fun_call(CallExpr& c, FunSym* fn, bool args_checked) {
    if (!fn) return tc_.error();
    c.fn = fn;
    const Type* result = args_checked ? check_checked_args(c.loc, c.args, fn->params, fn->name, tc_.unit())
                                      : check_args(c, c.args, fn->params, fn->name, tc_.unit());
    const Type* ret = fn->is_ctor ? fn->ret : ensure_return_type(*fn, c.loc);
    if (result->is_error() || result->is_nothing()) return result;
    return ret;
  }

  const Type* check_call(CallExpr& c, const Type* expected) {
    ClassSym* cls = cur_class();
    FunSym* fn = nullptr;
    if (cls) {
      if (auto [gm_owner, tpl] = find_generic_method(cls, c.callee); tpl) {
        check_member_access(gm_owner, tpl->is_private, tpl->name, c.loc);
        std::vector<TypeNode> pnodes;
        for (const Param& p : tpl->params) pnodes.push_back(p.type);
        bool args_checked = false;
        auto targs = resolve_or_infer_type_args(tpl->name, c.loc, tpl->type_params, pnodes,
                                                tpl->ret_type ? &*tpl->ret_type : nullptr, nullptr, c.type_args,
                                                c.args, c.mutates, expected, args_checked);
        if (targs.empty()) return tc_.error();
        c.implicit_this = true;
        return finish_generic_fun_call(c, instantiate_fun(tpl, gm_owner, targs, c.loc), args_checked);
      }
      if (FunSym* m = find_method(cls, c.callee)) {
        fn = m;
        c.implicit_this = true;
      }
    }
    if (!fn) {
      if (auto git = generic_funs_by_name_.find(c.callee); git != generic_funs_by_name_.end()) {
        const FunDecl* tpl = git->second;
        check_top_access(tpl->loc.file, tpl->is_private, tpl->name, c.loc);
        std::vector<TypeNode> pnodes;
        for (const Param& p : tpl->params) pnodes.push_back(p.type);
        bool args_checked = false;
        auto targs = resolve_or_infer_type_args(tpl->name, c.loc, tpl->type_params, pnodes,
                                                tpl->ret_type ? &*tpl->ret_type : nullptr, nullptr, c.type_args,
                                                c.args, c.mutates, expected, args_checked);
        if (targs.empty()) return tc_.error();
        return finish_generic_fun_call(c, instantiate_fun(tpl, nullptr, targs, c.loc), args_checked);
      }
      if (auto gct = generic_classes_by_name_.find(c.callee); gct != generic_classes_by_name_.end()) {
        const ClassDecl* tpl = gct->second;
        check_top_access(tpl->loc.file, tpl->is_private, tpl->name, c.loc);
        if (tpl->is_interface) {
          for (auto& a : c.args) check(*a, nullptr, true);
          error(c.loc, std::format("interface '{}' cannot be instantiated", tpl->name));
          return tc_.error();
        }
        if (tpl->is_abstract || tpl->is_sealed) {
          for (auto& a : c.args) check(*a, nullptr, true);
          error(c.loc, std::format("{} class '{}' cannot be instantiated",
                                   tpl->is_sealed ? "sealed" : "abstract", tpl->name));
          return tc_.error();
        }
        std::vector<TypeNode> pnodes;
        for (const CtorParam& p : tpl->params) pnodes.push_back(p.type);
        bool args_checked = false;
        auto targs = resolve_or_infer_type_args(tpl->name, c.loc, tpl->type_params, pnodes, nullptr, tpl, c.type_args,
                                                c.args, c.mutates, expected, args_checked);
        if (targs.empty()) return tc_.error();
        ClassSym* inst = instantiate_class(tpl, targs, c.loc);
        if (!inst) return tc_.error();
        return finish_generic_fun_call(c, inst->ctor, args_checked);
      }
      if (auto it = funs_by_name_.find(c.callee); it != funs_by_name_.end()) {
        fn = it->second;
      } else if (auto ct = classes_by_name_.find(c.callee); ct != classes_by_name_.end()) {
        ClassSym* target = ct->second;
        if (target->is_interface) {
          for (auto& a : c.args) check(*a, nullptr, true);
          error(c.loc, std::format("interface '{}' cannot be instantiated", target->name));
          return tc_.error();
        }
        if (target->is_abstract || target->is_sealed) {
          for (auto& a : c.args) check(*a, nullptr, true);
          error(c.loc, std::format("{} class '{}' cannot be instantiated",
                                   target->is_sealed ? "sealed" : "abstract", target->name));
          return tc_.error();
        }
        fn = target->ctor;
      }
    }
    if (fn) {
      c.fn = fn;
      if (fn->is_ctor && fn->owner->is_enum) {
        for (auto& a : c.args) check(*a, nullptr, true);
        error(c.loc, std::format("enum class '{}' cannot be instantiated directly", fn->owner->name));
        return tc_.error();
      }
      if (fn->is_ctor && fn->owner == p_.string_class && !p_.is_stdlib(c.loc.file)) {
        error(c.loc, "String cannot be constructed directly; use 'stringFromBytes(bytes, len)'");
        return tc_.error();
      }
      if (c.implicit_this) check_member_access(fn->owner, fn->is_private, fn->name, c.loc);
      else check_top_access(fn->file_id, fn->is_private, fn->name, c.loc);
      const Type* result = check_args(c, c.args, fn->params, fn->name, tc_.unit());
      const Type* ret = fn->is_ctor ? fn->ret : ensure_return_type(*fn, c.loc);
      if (!c.type_args.empty()) {
        error(c.loc, std::format("'{}' does not take type arguments", c.callee));
        return tc_.error();
      }
      if (result->is_error() || result->is_nothing()) return result;
      return ret;
    }
    if (const Type* t = check_builtin_call(c, expected)) return t;
    for (auto& a : c.args) check(*a, nullptr, true);
    if (lookup(c.callee) || (cls && cls->props_by_name.contains(c.callee)))
      error(c.loc, std::format("'{}' is not a function", c.callee));
    else
      error(c.loc, std::format("unresolved reference '{}'", c.callee));
    return tc_.error();
  }

  // println, array constructors and array literals. Returns nullptr if
  // `c.callee` is not a built-in.
  const Type* check_builtin_call(CallExpr& c, const Type* expected) {
    const std::string& n = c.callee;
    auto check_all_args = [&](const Type* hint) {
      for (auto& a : c.args) {
        check(*a, hint, true);
        c.mutates = c.mutates || a->mutates;
      }
    };
    auto arity = [&](std::size_t want) {
      if (c.args.size() == want) return true;
      error(c.loc, std::format("'{}' expects {} argument{}, got {}", n, want, want == 1 ? "" : "s", c.args.size()));
      return false;
    };
    auto no_type_args = [&] {
      if (c.type_args.empty()) return true;
      error(c.loc, std::format("'{}' does not take type arguments", n));
      return false;
    };
    auto poisoned_args = [&]() -> const Type* {
      for (auto& a : c.args)
        if (a->type->is_error()) return tc_.error();
      for (auto& a : c.args)
        if (a->type->is_nothing()) return tc_.nothing();
      return nullptr;
    };

    if (n == "println") {
      check_all_args(nullptr);
      c.builtin = Builtin::Println;
      if (!no_type_args() || c.args.size() > 1) {
        if (c.args.size() > 1) arity(1);
        return tc_.error();
      }
      if (const Type* p = poisoned_args()) return p;
      if (c.args.empty()) return tc_.unit();
      const Type* t = c.args[0]->type;
      if (t->is_numeric() || t->is(TypeKind::Boolean) || t->is(TypeKind::Byte) || t->is(TypeKind::String) ||
          t->is(TypeKind::Null))
        return tc_.unit();
      error(start_of(*c.args[0]), std::format("println of {} is not supported yet", t->name()));
      return tc_.error();
    }

    const Type* prim = nullptr;
    if (n == "IntArray" || n == "intArrayOf") prim = tc_.int_();
    else if (n == "LongArray" || n == "longArrayOf") prim = tc_.long_();
    else if (n == "DoubleArray" || n == "doubleArrayOf") prim = tc_.double_();
    else if (n == "BooleanArray" || n == "booleanArrayOf") prim = tc_.boolean();
    else if (n == "ByteArray" || n == "byteArrayOf") prim = tc_.byte();
    else if (n == "CharArray" || n == "charArrayOf") prim = tc_.char_();

    if (prim && n.ends_with("Array")) {  // IntArray(n)
      c.builtin = Builtin::NewArray;
      check_all_args(tc_.int_());
      if (!no_type_args() || !arity(1)) return tc_.error();
      if (!require(*c.args[0], tc_.int_())) return tc_.error();
      if (const Type* p = poisoned_args()) return p;
      return tc_.array_of(prim);
    }
    if (prim) {  // intArrayOf(...)
      c.builtin = Builtin::ArrayOf;
      bool ok = no_type_args();
      for (auto& a : c.args) {
        check_literal_operand(*a, prim);
        c.mutates = c.mutates || a->mutates;
        ok = require(*a, prim) && ok;
      }
      if (!ok) return tc_.error();
      if (const Type* p = poisoned_args()) return p;
      return tc_.array_of(prim);
    }
    if (n == "arrayOfNulls") {
      c.builtin = Builtin::NewArray;
      check_all_args(tc_.int_());
      if (c.type_args.size() != 1) {
        error(c.loc, "'arrayOfNulls' needs a type argument, as in 'arrayOfNulls<String>(n)'");
        return tc_.error();
      }
      const Type* elem = resolve_type(c.type_args[0]);
      if (!arity(1) || elem->is_error()) return tc_.error();
      if (!require(*c.args[0], tc_.int_())) return tc_.error();
      if (!elem->is_ref()) {
        error(c.type_args[0].loc, std::format("'arrayOfNulls<{}>' is not supported (it would box its elements)",
                                              elem->name()));
        return tc_.error();
      }
      if (const Type* p = poisoned_args()) return p;
      return tc_.array_of(tc_.nullable(elem));
    }
    if (n == "arrayOf") {
      c.builtin = Builtin::ArrayOf;
      const Type* elem = nullptr;
      if (c.type_args.size() > 1) {
        error(c.loc, "'arrayOf' takes one type argument");
        return tc_.error();
      }
      if (c.type_args.size() == 1) {
        elem = resolve_type(c.type_args[0]);
        if (elem->is_error()) {
          check_all_args(nullptr);
          return elem;
        }
      } else if (expected && expected->is(TypeKind::Array)) {
        elem = expected->elem();
      }
      bool ok = true;
      const Type* joined = nullptr;
      for (auto& a : c.args) {
        const Type* t = check(*a, elem, true);
        c.mutates = c.mutates || a->mutates;
        if (elem) ok = require(*a, elem) && ok;
        else if (!joined) joined = t;
        else if (const Type* j = join(joined, t)) joined = j;
        else {
          error(start_of(*a), std::format("arrayOf elements have incompatible types {} and {}", joined->name(),
                                          t->name()));
          ok = false;
        }
      }
      if (!ok) return tc_.error();
      if (const Type* p = poisoned_args()) return p;
      if (!elem) elem = joined;
      if (!elem || elem->is(TypeKind::Null)) {
        error(c.loc, "cannot infer the element type of 'arrayOf'; add a type argument, as in 'arrayOf<String>()'");
        return tc_.error();
      }
      if (!elem->is_ref()) {
        error(c.loc, std::format("'arrayOf' with {} elements is not supported (it would box them); use {}ArrayOf",
                                 elem->name(), [&] {
                                   std::string s = tc_.non_null(elem)->name();
                                   s[0] = static_cast<char>(s[0] - 'A' + 'a');
                                   return s;
                                 }()));
        return tc_.error();
      }
      return tc_.array_of(elem);
    }
    if (n == "allocArray" && p_.is_stdlib(c.loc.file)) {
      c.builtin = Builtin::AllocArray;
      check_all_args(tc_.int_());
      if (c.type_args.size() != 1) {
        error(c.loc, "'allocArray' needs one type argument");
        return tc_.error();
      }
      const Type* elem = resolve_type(c.type_args[0], /*allow_prim_array=*/true);
      if (!arity(1) || elem->is_error()) return tc_.error();
      if (!require(*c.args[0], tc_.int_())) return tc_.error();
      if (elem->is_unit() || elem->is_nothing() || elem->is_nullable_primitive()) {
        error(c.type_args[0].loc, std::format("'allocArray<{}>' is not supported", elem->name()));
        return tc_.error();
      }
      if (const Type* p = poisoned_args()) return p;
      return tc_.array_of(elem);
    }
    if (n == "defaultValue" && p_.is_stdlib(c.loc.file)) {
      c.builtin = Builtin::DefaultValue;
      check_all_args(nullptr);
      if (c.type_args.size() != 1) {
        error(c.loc, "'defaultValue' needs one type argument");
        return tc_.error();
      }
      const Type* t = resolve_type(c.type_args[0], /*allow_prim_array=*/true);
      if (!arity(0) || t->is_error()) return tc_.error();
      if (!t->has_value()) {
        error(c.type_args[0].loc, std::format("'defaultValue<{}>' is not supported", t->name()));
        return tc_.error();
      }
      return t;
    }
    if (n == "hashOf") {
      c.builtin = Builtin::HashOf;
      check_all_args(nullptr);
      if (!no_type_args() || !arity(1)) return tc_.error();
      if (const Type* p = poisoned_args()) return p;
      const Type* at = c.args[0]->type;
      if (!at->has_value() && !at->is(TypeKind::Null)) {
        error(start_of(*c.args[0]), std::format("'hashOf' cannot be applied to {}", at->name()));
        return tc_.error();
      }
      const Type* base = tc_.non_null(at);
      if (ClassSym* hc = class_of(base)) {
        if (FunSym* hm = find_method(hc, "hashCode"); hm && hm->params.empty()) {
          const Type* hr = ensure_return_type(*hm, c.loc);
          if (hr->is(TypeKind::Int) && (!hm->is_private || cur_class() == hm->owner)) {
            c.fn = hm;
            c.hash_owner = hc;
          }
        }
      }
      return tc_.int_();
    }
    if (n == "Array") {
      check_all_args(nullptr);
      error(c.loc, "the 'Array' constructor needs an initializer lambda, which is not supported yet; "
                   "use 'arrayOfNulls<T>(n)' or 'arrayOf(...)'");
      return tc_.error();
    }
    if (!c.type_args.empty()) {
      check_all_args(nullptr);
      error(c.loc, std::format("unresolved reference '{}'", n));
      return tc_.error();
    }
    return nullptr;
  }

  // The type of a safe call `r?.m` whose member has type `t`.
  const Type* safe_result(const Type* t, SourceLoc loc, bool allow_np) {
    if (t->is_error() || t->is_unit() || t->is_nothing()) return t->is_nothing() ? tc_.unit() : t;
    if (t->is_primitive_kind() && !allow_np) {
      error(loc, std::format("this safe call has type {}?; nullable {} is not supported yet (it would need boxing), "
                             "so use '?:' to give a default or '!!'", t->name(), t->name()));
      return tc_.error();
    }
    return tc_.nullable(t);
  }

  ClassSym* resolve_enum_receiver(const Expr& recv) const {
    const auto* rn = recv.as<NameExpr>();
    if (!rn) return nullptr;
    if (lookup(rn->name)) return nullptr;
    if (cur_class() && cur_class()->props_by_name.contains(rn->name)) return nullptr;
    if (globals_by_name_.contains(rn->name)) return nullptr;
    auto it = classes_by_name_.find(rn->name);
    if (it != classes_by_name_.end() && it->second->is_enum) return it->second;
    return nullptr;
  }

  const Type* check_member(MemberExpr& m, bool allow_np) {
    if (ClassSym* c = resolve_enum_receiver(*m.receiver)) {
      check_top_access(c->file_id, c->is_private, c->name, m.receiver->loc);
      m.receiver->type = c->type;
      if (m.safe) {
        error(m.name_loc, std::format("safe access '?.' cannot be used on enum class '{}'", c->name));
        return tc_.error();
      }
      if (m.name == "entries") {
        m.enum_global = c->entries_global;
        return c->entries_global->type;
      }
      if (auto it = c->enum_entries_by_name.find(m.name); it != c->enum_entries_by_name.end()) {
        m.enum_global = it->second;
        return c->type;
      }
      error(m.name_loc, std::format("unresolved enum entry '{}' on '{}'", m.name, c->name));
      return tc_.error();
    }
    const Type* rt = check(*m.receiver, nullptr, true);
    m.mutates = m.receiver->mutates;
    if (const Type* p = poisoned({rt})) return p;
    if (!m.safe && rt->nullable()) {
      nullable_receiver_error(m.name_loc, rt);
      return tc_.error();
    }
    const Type* base = tc_.non_null(rt);
    if (!base->is_ref()) m.safe = false;  // `?.` on a non-null primitive: a plain access
    const Type* t = nullptr;
    if (ClassSym* c = class_of(base)) {
      if (PropSym* prop = find_prop(c, m.name)) {
        m.prop = prop;
        check_member_access(prop->owner, m.prop->is_private, m.prop->name, m.name_loc);
        if (m.receiver->as<ThisExpr>()) check_prop_initialized(m.prop, m.name_loc);
        t = ensure_prop_type(m.prop, m.name_loc);
      } else if (find_method(c, m.name)) {
        error(m.name_loc, std::format("'{}' is a method; call it with '()'", m.name));
        return tc_.error();
      }
    } else if (base->is(TypeKind::Char) && m.name == "code") {
      m.builtin = Builtin::CharCode;
      t = tc_.int_();
    } else if (base->is(TypeKind::String) && m.name == "length") {
      m.builtin = Builtin::StringLength;
      t = tc_.int_();
    } else if (base->is(TypeKind::Array) && (m.name == "size" || m.name == "lastIndex")) {
      m.builtin = m.name == "size" ? Builtin::ArraySize : Builtin::ArrayLastIndex;
      t = tc_.int_();
    } else if (base->is(TypeKind::Array) && m.name == "indices") {
      error(m.name_loc, "'indices' can only be used as a 'for' loop iterable (for now)");
      return tc_.error();
    }
    if (!t) {
      error(m.name_loc, std::format("unresolved reference '{}' on {}", m.name, rt->name()));
      return tc_.error();
    }
    return m.safe ? safe_result(t, m.name_loc, allow_np) : t;
  }

  const Type* check_member_call(MemberCallExpr& m, bool allow_np) {
    if (m.receiver->as<SuperExpr>()) {
      if (m.safe) {
        error(m.name_loc, "safe call '?.' cannot be used on 'super'");
        return tc_.error();
      }
      ClassSym* c = cur_class();
      if (!c || !c->parent) {
        for (auto& a : m.args) check(*a, nullptr, true);
        error(m.receiver->loc, !c ? "'super' is only allowed inside a class"
                                  : std::format("class '{}' has no superclass", c->name));
        return tc_.error();
      }
      m.receiver->type = c->parent->type;
      FunSym* fn = find_method(c->parent, m.name);
      if (!fn) {
        for (auto& a : m.args) check(*a, nullptr, true);
        error(m.name_loc, std::format("unresolved method '{}' on superclass '{}'", m.name, c->parent->name));
        return tc_.error();
      }
      check_member_access(fn->owner, fn->is_private, fn->name, m.name_loc);
      if (fn->is_abstract) {
        for (auto& a : m.args) check(*a, nullptr, true);
        error(m.name_loc, std::format("cannot call abstract method '{}.{}' via 'super'", fn->owner->name, fn->name));
        return tc_.error();
      }
      m.is_super_call = true;
      m.fn = fn;
      m.dispatch_owner = c->parent;
      const Type* result = check_args(m, m.args, fn->params, fn->name, tc_.unit());
      const Type* ret = ensure_return_type(*fn, m.name_loc);
      if (result->is_error() || result->is_nothing()) return result;
      return ret;
    }

    const Type* rt = check(*m.receiver, nullptr, true);
    m.mutates = m.receiver->mutates;
    const Type* base = tc_.non_null(rt);
    if (!base->is_ref()) m.safe = false;

    // Methods of classes and interfaces (including SDK String).
    if (ClassSym* c = class_of(base); c && !rt->is_error()) {
      if (auto [gm_owner, tpl] = find_generic_method(c, m.name); tpl) {
        check_member_access(gm_owner, tpl->is_private, tpl->name, m.name_loc);
        std::vector<TypeNode> pnodes;
        for (const Param& p : tpl->params) pnodes.push_back(p.type);
        bool args_checked = false;
        Facts before = cur_->facts;
        auto targs = resolve_or_infer_type_args(tpl->name, m.name_loc, tpl->type_params, pnodes,
                                                tpl->ret_type ? &*tpl->ret_type : nullptr, nullptr, m.type_args,
                                                m.args, m.mutates, nullptr, args_checked);
        if (m.safe) cur_->facts = intersect_facts(before, cur_->facts);
        if (targs.empty()) return tc_.error();
        FunSym* gfn = instantiate_fun(tpl, gm_owner, targs, m.name_loc);
        if (!gfn) return tc_.error();
        m.fn = gfn;
        m.dispatch_owner = gm_owner;
        const Type* result = args_checked ? check_checked_args(m.name_loc, m.args, gfn->params, gfn->name, tc_.unit())
                                          : check_args(m, m.args, gfn->params, gfn->name, tc_.unit());
        if (m.safe && !args_checked) cur_->facts = intersect_facts(before, cur_->facts);
        const Type* ret = ensure_return_type(*gfn, m.name_loc);
        if (!m.safe && rt->nullable()) {
          nullable_receiver_error(m.name_loc, rt);
          return tc_.error();
        }
        if (result->is_error()) return result;
        if (result->is_nothing() && !m.safe) return result;
        return m.safe ? safe_result(ret, m.name_loc, allow_np) : ret;
      }
      FunSym* fn = find_method(c, m.name);
      if (!fn) {
        for (auto& a : m.args) check(*a, nullptr, true);
        if (find_prop(c, m.name))
          error(m.name_loc, std::format("'{}' is a property of {}, not a method", m.name, c->pretty_name()));
        else
          error(m.name_loc, std::format("unresolved reference '{}' on {}", m.name, rt->name()));
        return tc_.error();
      }
      if (!m.type_args.empty()) {
        for (auto& a : m.args) check(*a, nullptr, true);
        error(m.name_loc, std::format("'{}' does not take type arguments", m.name));
        return tc_.error();
      }
      check_member_access(fn->owner, fn->is_private, fn->name, m.name_loc);
      m.fn = fn;
      m.dispatch_owner = c;
      Facts before = cur_->facts;
      const Type* result = check_args(m, m.args, fn->params, fn->name, tc_.unit());
      if (m.safe) cur_->facts = intersect_facts(before, cur_->facts);  // the arguments may not run
      const Type* ret = ensure_return_type(*fn, m.name_loc);
      if (!m.safe && rt->nullable()) {
        nullable_receiver_error(m.name_loc, rt);
        return tc_.error();
      }
      if (result->is_error()) return result;
      if (result->is_nothing() && !m.safe) return result;
      return m.safe ? safe_result(ret, m.name_loc, allow_np) : ret;
    }

    // Built-in members of primitives. Arguments: an integer literal adapts
    // to the receiver's type (`x and 0xFF`).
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
    if (rt->nullable() && !m.safe) {
      nullable_receiver_error(m.name_loc, rt);
      return tc_.error();
    }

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
    bool byte = rt->is(TypeKind::Byte);
    bool ch = rt->is(TypeKind::Char);
    if ((n == "toInt" || n == "toLong" || n == "toDouble") && (rt->is_numeric() || byte || (ch && n == "toInt"))) {
      if (!arity(0)) return tc_.error();
      if (n == "toInt") m.builtin = Builtin::ToInt;
      if (n == "toLong") m.builtin = Builtin::ToLong;
      if (n == "toDouble") m.builtin = Builtin::ToDouble;
      return n == "toInt" ? tc_.int_() : n == "toLong" ? tc_.long_() : tc_.double_();
    }
    if (n == "toByte" && (rt->is_integral() || byte || ch)) {
      if (!arity(0)) return tc_.error();
      m.builtin = Builtin::ToByte;
      return tc_.byte();
    }
    if (n == "toChar" && (rt->is(TypeKind::Int) || ch)) {
      if (!arity(0)) return tc_.error();
      m.builtin = Builtin::ToChar;
      return tc_.char_();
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

  const Type* check_index(IndexExpr& x) {
    const Type* tt = check(*x.target, nullptr, true);
    if (const Type* p = poisoned({tt})) {
      check(*x.index, nullptr, true);
      x.mutates = x.target->mutates || x.index->mutates;
      return p;
    }
    if (tt->nullable()) {
      check(*x.index, nullptr, true);
      x.mutates = x.target->mutates || x.index->mutates;
      nullable_receiver_error(x.loc, tt);
      return tc_.error();
    }
    if (tt->is(TypeKind::String)) {
      check(*x.index, tc_.int_(), true);
      x.mutates = x.target->mutates || x.index->mutates;
      error(x.loc, "indexing a String is not supported yet (there is no Char type)");
      return tc_.error();
    }
    if (tt->is(TypeKind::Array)) {
      const Type* it = check(*x.index, tc_.int_(), true);
      x.mutates = x.target->mutates || x.index->mutates;
      if (const Type* p = poisoned({it})) return p;
      if (!require(*x.index, tc_.int_())) return tc_.error();
      return tt->elem();
    }
    if (ClassSym* c = class_of(tt)) {
      if (FunSym* get_fn = find_method(c, "get"); get_fn && get_fn->params.size() == 1) {
        check_member_access(get_fn->owner, get_fn->is_private, get_fn->name, x.loc);
        const Type* idx_want = get_fn->params[0]->type;
        const Type* it = check(*x.index, idx_want, true);
        x.mutates = x.target->mutates || x.index->mutates;
        if (const Type* p = poisoned({it})) return p;
        if (!require(*x.index, idx_want)) return tc_.error();
        x.get_fn = get_fn;
        x.dispatch_owner = c;
        return ensure_return_type(*get_fn, x.loc);
      }
    }
    check(*x.index, nullptr, true);
    x.mutates = x.target->mutates || x.index->mutates;
    error(x.loc, std::format("a value of type {} cannot be indexed", tt->name()));
    return tc_.error();
  }

  const Type* check_not_null(NotNullExpr& e, const Type* expected) {
    allow_nullable_primitive_ = true;
    const Type* t = check(*e.operand, expected ? tc_.nullable(expected) : nullptr, true);
    e.mutates = e.operand->mutates;
    if (const Type* p = poisoned({t})) return p;
    if (t->is(TypeKind::Null)) return tc_.nothing();  // `null!!` always fails
    if (VarSym* v = local_of(*e.operand)) narrow_non_null(cur_->facts, v);
    return tc_.non_null(t);
  }

  const Type* check_elvis(ElvisExpr& e, const Type* expected) {
    allow_nullable_primitive_ = true;
    const Type* lt = check(*e.lhs, expected ? tc_.nullable(expected) : nullptr, true);
    Facts after_lhs = cur_->facts;
    const Type* hint = expected ? expected : (lt->is_ref() || lt->is_primitive_kind() ? tc_.non_null(lt) : nullptr);
    const Type* rt = check(*e.rhs, hint, true);
    e.mutates = e.lhs->mutates || e.rhs->mutates;
    if (rt->is_nothing()) {
      cur_->facts = after_lhs;
      if (VarSym* v = local_of(*e.lhs)) narrow_non_null(cur_->facts, v);  // `x ?: return`
    } else {
      cur_->facts = intersect_facts(after_lhs, cur_->facts);
    }
    if (lt->is_error() || rt->is_error()) return tc_.error();
    if (lt->is_nothing()) return lt;
    if (lt->is(TypeKind::Null)) return rt;
    return unify(tc_.non_null(lt), rt, e.loc, "'?:'");
  }

  const Type* check_is(IsExpr& e) {
    const Type* ot = check(*e.operand, nullptr, true);
    e.mutates = e.operand->mutates;
    const Type* tt = resolve_type(e.target);
    e.target_type = tt;
    if (const Type* p = poisoned({ot, tt})) return p;
    if (!ot->is_ref()) {
      error(e.loc, std::format("'{}' requires a reference operand, found {}", e.negated ? "!is" : "is", ot->name()));
      return tc_.error();
    }
    if (!tt->is_ref() || tt->is(TypeKind::Null)) {
      error(e.target.loc, std::format("'{}' target must be a reference type, found {}", e.negated ? "!is" : "is",
                                      tt->name()));
      return tc_.error();
    }
    return tc_.boolean();
  }

  const Type* check_cast(CastExpr& e) {
    const Type* ot = check(*e.operand, nullptr, true);
    e.mutates = e.operand->mutates;
    const Type* tt = resolve_type(e.target);
    e.target_type = tt;
    if (const Type* p = poisoned({ot, tt})) return p;
    if (!ot->is_ref()) {
      error(e.loc, std::format("'{}' requires a reference operand, found {}", e.safe ? "as?" : "as", ot->name()));
      return tc_.error();
    }
    if (!tt->is_ref() || tt->is(TypeKind::Null)) {
      error(e.target.loc, std::format("'{}' target must be a reference type, found {}", e.safe ? "as?" : "as",
                                      tt->name()));
      return tc_.error();
    }
    if (!e.safe && !tt->nullable()) {
      if (VarSym* v = local_of(*e.operand)) narrow_fact(cur_->facts, v, tt);
    }
    return e.safe ? tc_.nullable(tt) : tt;
  }

  // Checks a range; returns its element type (Int, Long or Char), Error, or Nothing.
  const Type* check_range(RangeExpr& r, bool allow_step) {
    auto [st, et] = check_operands(*r.start, *r.end);
    r.mutates = r.start->mutates || r.end->mutates;
    const Type* elem = nullptr;
    auto is_range_elem = [](const Type* t) { return t->is_integral() || t->is(TypeKind::Char); };
    if (const Type* p = poisoned({st, et})) {
      elem = p;
    } else if (st != et || !is_range_elem(st)) {
      error(r.loc, std::format("range bounds must both be Int, Long or Char, found {} and {}", st->name(), et->name()));
      elem = tc_.error();
    } else {
      elem = st;
    }
    if (r.step) {
      const Type* step_want = elem->is(TypeKind::Char) ? tc_.int_() : (elem->is_integral() ? elem : nullptr);
      const Type* stt = check(*r.step, step_want, true);
      r.mutates = r.mutates || r.step->mutates;
      if (!allow_step) {
        error(start_of(*r.step), "'in' checks on stepped progressions are not supported yet");
        elem = tc_.error();
      } else if (step_want && !require(*r.step, step_want)) {
        elem = tc_.error();
      } else if (auto* lit = r.step->as<IntLit>(); lit && !stt->is_error() && (lit->negative || lit->magnitude == 0)) {
        error(lit->loc, std::format("step must be positive, was {}", lit->value()));
        elem = tc_.error();
      } else if (stt->is_nothing() && !elem->is_error()) {
        elem = tc_.nothing();
      }
    }
    r.type = is_range_elem(elem) ? tc_.range_of(elem) : elem;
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
    Flow fl = check_cond_flow(*e.cond);
    cur_->facts = fl.t;
    const Type* tt = check_body(*e.then_branch, expected, used);
    Facts then_end = cur_->facts;
    cur_->facts = fl.f;
    const Type* et = e.else_branch ? check_body(*e.else_branch, expected, used) : nullptr;
    Facts else_end = cur_->facts;
    if (tt->is_nothing()) cur_->facts = else_end;
    else if (et && et->is_nothing()) cur_->facts = then_end;
    else cur_->facts = intersect_facts(then_end, else_end);
    e.mutates = e.cond->mutates || e.then_branch->mutates || (e.else_branch && e.else_branch->mutates);
    if (e.cond->type->is_nothing()) return tc_.nothing();
    if (!used) return et && tt->is_nothing() && et->is_nothing() ? tc_.nothing() : tc_.unit();
    if (!et) {
      error(e.loc, "'if' must have both main and 'else' branches if used as an expression");
      return tc_.error();
    }
    return unify(tt, et, e.loc, "'if'");
  }

  static bool is_sealed_covered(const ClassSym* s, const std::unordered_set<const ClassSym*>& covered) {
    if (covered.contains(s)) return true;
    if (s->is_sealed && !s->sealed_subclasses.empty()) {
      for (const ClassSym* sub : s->sealed_subclasses)
        if (!is_sealed_covered(sub, covered)) return false;
      return true;
    }
    return false;
  }

  const Type* check_when(WhenExpr& e, const Type* expected, bool used) {
    e.used_as_value = used;
    push_scope();
    const Type* subject = nullptr;
    VarSym* subject_local = nullptr;
    if (e.subject_var) {
      check_var_decl(*e.subject_var);
      subject = e.subject_var->sym ? e.subject_var->sym->type : tc_.error();
      subject_local = e.subject_var->sym;
      e.mutates = e.subject_var->init->mutates;
    } else if (e.subject) {
      subject = check(*e.subject, nullptr, true);
      subject_local = local_of(*e.subject);
      e.mutates = e.subject->mutates;
    }
    if (subject && !subject->has_value() && !subject->is_error() && !subject->is_nothing()) {
      error(start_of(e.subject ? *e.subject : *e.subject_var->init),
            std::format("'when' subject of type {} is not supported", subject->name()));
      subject = tc_.error();
    } else if (subject && subject->is_ref() &&
               !(subject->is(TypeKind::String) && p_.string_equals_fn) &&
               !subject->is(TypeKind::Class)) {
      error(start_of(e.subject ? *e.subject : *e.subject_var->init),
            std::format("'when' subject of type {} is not supported yet", subject->name()));
      subject = tc_.error();
    }

    bool has_else = false, has_true = false, has_false = false, covered_null = false;
    std::unordered_set<const GlobalSym*> covered_enum_entries;
    std::unordered_set<const ClassSym*> covered_sealed;
    bool is_enum_subject = subject && subject->is(TypeKind::Class) && subject->cls()->is_enum;
    bool is_sealed_subject = subject && subject->is(TypeKind::Class) && subject->cls()->is_sealed;
    const Type* result = nullptr;
    bool all_nothing = true;
    // Smart casts: `next` holds when every earlier condition was false; the
    // result joins the end states of the branches that complete.
    Facts next = cur_->facts;
    std::optional<Facts> joined;
    auto join_end = [&](const Facts& f) { joined = joined ? intersect_facts(*joined, f) : f; };
    for (std::size_t i = 0; i < e.branches.size(); ++i) {
      WhenBranch& br = e.branches[i];
      cur_->facts = next;
      if (br.is_else) {
        if (has_else) error(br.loc, "'when' can have only one 'else' branch");
        else if (i + 1 != e.branches.size()) error(br.loc, "'else' must be the last branch of 'when'");
        has_else = true;
      }
      std::optional<Facts> body_facts;
      for (WhenCond& c : br.conds) {
        if (c.kind == WhenCond::Is || c.kind == WhenCond::NotIs) {
          const Type* tt = resolve_type(*c.type_target);
          c.resolved_type = tt;
          if (!subject) {
            error(br.loc, "'is' conditions require a 'when' subject");
          } else if (!poisoned({subject, tt})) {
            if (!subject->is_ref())
              error(br.loc, std::format("'is' condition requires a reference subject, found {}", subject->name()));
            else if (!tt->is_ref() || tt->is(TypeKind::Null))
              error(c.type_target->loc, std::format("'is' target must be a reference type, found {}", tt->name()));
          }
          Facts cond_true = cur_->facts;
          if (subject_local && tt && !tt->is_error() && !tt->nullable()) {
            if (c.kind == WhenCond::Is) narrow_fact(cond_true, subject_local, tt);
            else narrow_fact(cur_->facts, subject_local, tt);
          }
          if (c.kind == WhenCond::Is && is_sealed_subject && tt && tt->is(TypeKind::Class) && !tt->nullable()) {
            covered_sealed.insert(tt->cls());
          }
          body_facts = body_facts ? intersect_facts(*body_facts, cond_true) : cond_true;
        } else if (c.kind != WhenCond::Value) {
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
          body_facts = body_facts ? intersect_facts(*body_facts, cur_->facts) : cur_->facts;
          e.mutates = e.mutates || c.expr->mutates;
        } else if (subject) {
          const Type* t = check_literal_operand(*c.expr, subject);
          bool compat = t == subject ||
                        (subject->is(TypeKind::String) &&
                         (t->is(TypeKind::String) || (subject->nullable() && t->is(TypeKind::Null)))) ||
                        (subject->is(TypeKind::Class) &&
                         (assignable(t, subject) || assignable(subject, t)));
          if (!poisoned({t, subject}) && !compat)
            error(start_of(*c.expr),
                  std::format("incompatible types: {} subject and {} condition", subject->name(), t->name()));
          if (auto* b = c.expr->as<BoolLit>(); b && subject->is(TypeKind::Boolean))
            (b->value ? has_true : has_false) = true;
          if (c.expr->as<NullLit>()) {
            covered_null = true;
            if (subject_local) narrow_non_null(cur_->facts, subject_local);
          } else if (is_enum_subject) {
            if (auto* me = c.expr->as<MemberExpr>();
                me && me->enum_global && me->enum_global->enum_owner == subject->cls() &&
                !me->enum_global->is_enum_entries_array) {
              covered_enum_entries.insert(me->enum_global);
            }
          }
          body_facts = body_facts ? intersect_facts(*body_facts, cur_->facts) : cur_->facts;
          e.mutates = e.mutates || c.expr->mutates;
        } else {
          Flow fl = check_cond_flow(*c.expr);
          body_facts = body_facts ? intersect_facts(*body_facts, fl.t) : fl.t;
          cur_->facts = fl.f;
          e.mutates = e.mutates || c.expr->mutates;
        }
      }
      next = cur_->facts;
      if (body_facts) cur_->facts = *body_facts;
      const Type* bt = check_body(*br.body, expected, used);
      if (!bt->is_nothing()) join_end(cur_->facts);
      e.mutates = e.mutates || br.body->mutates;
      if (!bt->is_nothing()) all_nothing = false;
      if (used) result = result ? unify(result, bt, br.loc, "'when'") : bt;
    }
    pop_scope();

    bool enum_exhaustive = is_enum_subject &&
                           covered_enum_entries.size() == subject->cls()->enum_entries.size() &&
                           (!subject->nullable() || covered_null);
    bool sealed_exhaustive = is_sealed_subject &&
                             is_sealed_covered(subject->cls(), covered_sealed) &&
                             (!subject->nullable() || covered_null);
    bool exhaustive = has_else || (has_true && has_false) || enum_exhaustive || sealed_exhaustive;
    if (!exhaustive) join_end(next);
    cur_->facts = joined ? *joined : next;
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
    if (!cur_->fn) {
      if (r.value) check(*r.value, nullptr, true);
      error(r.loc, "'return' is not allowed in a top-level initializer");
      return tc_.nothing();
    }
    FunSym& fn = *cur_->fn;
    if (fn.is_ctor) {
      if (r.value) check(*r.value, nullptr, true);
      error(r.loc, "'return' is not allowed in a class initializer");
      return tc_.nothing();
    }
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

  // Smart casts that survive a loop: facts about locals the loop never assigns.
  Facts loop_entry_facts(const Stmt& loop) const {
    std::unordered_set<std::string> assigned;
    collect_assigned(loop, assigned);
    Facts out;
    for (const auto& [v, t] : cur_->facts)
      if (!assigned.contains(v->name)) out.emplace(v, t);
    return out;
  }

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
        Facts entry = loop_entry_facts(s);
        cur_->facts = entry;
        Flow fl = check_cond_flow(*w.cond);
        cur_->facts = fl.t;
        cur_->loops.emplace_back();
        check_body(*w.body, nullptr, false);
        Loop loop = cur_->loops.back();
        cur_->loops.pop_back();
        cur_->facts = loop.has_break ? entry : fl.f;
        auto* lit = w.cond->as<BoolLit>();
        return w.cond->type->is_nothing() || (lit && lit->value && !loop.has_break);
      }
      case StmtKind::DoWhile: {
        auto& w = static_cast<DoWhileStmt&>(s);
        Facts entry = loop_entry_facts(s);
        cur_->facts = entry;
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
        if (cur_->loops.back().has_continue) cur_->facts = entry;
        Flow fl = check_cond_flow(*w.cond);
        pop_scope();
        Loop loop = cur_->loops.back();
        cur_->loops.pop_back();
        cur_->facts = loop.has_break ? entry : fl.f;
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
      var_type = infer_decl_type(t, v.loc, "the type of", v.name);
    }
    v.sym = new_var(v.name, var_type, v.is_val, v.loc);
    declare(v.sym);
    if (var_type->nullable() && !t->nullable() && t->is_ref()) cur_->facts[v.sym] = tc_.non_null(var_type);
  }

  bool check_assign(AssignStmt& a) {
    Target target = check_assign_target(*a.target, "assignment", /*needs_read=*/a.op.has_value());
    const Type* vt = target.type;
    const Type* hint = vt && !vt->is_nothing() ? vt : nullptr;
    const Type* t = nullptr;
    if (a.op) {
      t = check_literal_operand(*a.value, hint);
      if (vt && !poisoned({vt, t}) && (vt != t || !vt->is_numeric()))
        error(a.loc, std::format("operator '{}=' cannot be applied to {} and {}", binary_op_text(*a.op),
                                 vt->name(), t->name()));
    } else {
      t = check(*a.value, hint, true);
      if (hint) require(*a.value, hint);
    }
    if (target.var) {
      cur_->facts.erase(target.var);
      if (target.var->type->nullable() && t->is_ref() && !t->nullable())
        cur_->facts[target.var] = tc_.non_null(target.var->type);
    }
    return (vt && vt->is_nothing()) || t->is_nothing();
  }

  bool check_for(ForStmt& f) {
    const Type* elem = nullptr;
    auto* m = f.iterable->as<MemberExpr>();
    if (auto* r = f.iterable->as<RangeExpr>()) {
      elem = check_range(*r, true);
    } else if (m && m->name == "indices" && !m->safe) {
      // for (i in array.indices)
      const Type* rt = check(*m->receiver, nullptr, true);
      m->mutates = m->receiver->mutates;
      if (const Type* p = poisoned({rt})) {
        elem = p;
      } else if (rt->nullable()) {
        nullable_receiver_error(m->name_loc, rt);
        elem = tc_.error();
      } else if (!rt->is(TypeKind::Array)) {
        error(m->name_loc, std::format("unresolved reference 'indices' on {}", rt->name()));
        elem = tc_.error();
      } else {
        m->builtin = Builtin::ArrayIndices;
        elem = tc_.int_();
      }
      m->type = elem->is_integral() ? tc_.range_of(elem) : elem;
    } else {
      const Type* t = check(*f.iterable, nullptr, true);
      if (const Type* p = poisoned({t})) {
        elem = p;
      } else if (t->is(TypeKind::Array) && !t->nullable()) {
        elem = t->elem();
      } else if (t->is(TypeKind::Array)) {
        nullable_receiver_error(start_of(*f.iterable), t);
        elem = tc_.error();
      } else if (t->is(TypeKind::String)) {
        error(start_of(*f.iterable), "iterating over a String is not supported yet (there is no Char type)");
        elem = tc_.error();
      } else if (t->is(TypeKind::Class) && !t->nullable()) {
        ClassSym* c = class_of(t);
        FunSym* sz = c ? find_method(c, "size") : nullptr;
        FunSym* gt = c ? find_method(c, "get") : nullptr;
        if (sz && sz->params.empty() && ensure_return_type(*sz, start_of(*f.iterable))->is(TypeKind::Int) &&
            gt && gt->params.size() == 1 && gt->params[0]->type->is(TypeKind::Int)) {
          check_member_access(sz->owner, sz->is_private, sz->name, start_of(*f.iterable));
          check_member_access(gt->owner, gt->is_private, gt->name, start_of(*f.iterable));
          const Type* ge = ensure_return_type(*gt, start_of(*f.iterable));
          if (ge->has_value()) {
            f.iter_size_fn = sz;
            f.iter_get_fn = gt;
            f.iter_owner = c;
            elem = ge;
          } else {
            error(start_of(*f.iterable), "for loops can only iterate over ranges, arrays, and lists");
            elem = tc_.error();
          }
        } else {
          error(start_of(*f.iterable), "for loops can only iterate over ranges and arrays (for now)");
          elem = tc_.error();
        }
      } else {
        error(start_of(*f.iterable), "for loops can only iterate over ranges and arrays (for now)");
        elem = tc_.error();
      }
    }
    if (f.var_type) {
      const Type* declared = resolve_type(*f.var_type);
      if (!poisoned({declared, elem}) && declared != elem)
        error(f.var_type->loc, std::format("loop variable type {} does not match the element type {}",
                                           declared->name(), elem->name()));
    }
    Facts entry = loop_entry_facts(f);
    cur_->facts = entry;
    push_scope();
    f.sym = new_var(f.var_name, elem, true, f.var_loc);
    declare(f.sym);
    cur_->loops.emplace_back();
    check_body(*f.body, nullptr, false);
    cur_->loops.pop_back();
    pop_scope();
    cur_->facts = entry;
    return elem->is_nothing();
  }

  Program& p_;
  Diagnostics& d_;
  TypeContext& tc_;
  std::unordered_map<std::string, FunSym*> funs_by_name_;
  std::unordered_map<std::string, ClassSym*> classes_by_name_;
  std::unordered_map<std::string, GlobalSym*> globals_by_name_;
  std::unordered_map<std::string, const ClassDecl*> generic_classes_by_name_;
  std::unordered_map<std::string, const FunDecl*> generic_funs_by_name_;
  std::unordered_map<std::string, ClassSym*> class_inst_cache_;
  std::unordered_map<std::string, FunSym*> fun_inst_cache_;
  std::unordered_map<std::string, const Type*> type_env_;
  FnState* cur_ = nullptr;
  int inference_depth_ = 0;
  int inst_depth_ = 0;
  bool hierarchy_phase_started_ = false;
  bool allow_int_to_double_ = false;
  bool allow_nullable_primitive_ = false;
};

}  // namespace

bool check_program(Program& program, Diagnostics& diags) { return Checker(program, diags).run(); }

}  // namespace kit::front
