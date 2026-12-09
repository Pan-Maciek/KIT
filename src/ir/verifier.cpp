#include "ir/verifier.h"

#include <format>
#include <optional>
#include <unordered_set>

#include "ir/printer.h"
#include "ir/string_literal.h"

namespace kit {

namespace {

class Verifier {
 public:
  explicit Verifier(const Module& m) : m_(m) {}

  std::vector<std::string> run() {
    std::unordered_set<std::string_view> global_names;
    for (const GlobalInfo& g : m_.globals) {
      if (!global_names.insert(g.name).second) errors_.push_back(std::format("duplicate global '{}'", g.name));
      std::string what = std::format("global '{}'", g.name);
      if (!g.type.is_storage_type()) errors_.push_back(std::format("{} has type {}", what, to_string(g.type)));
      check_type_resolves(g.type, what);
    }
    std::unordered_set<std::string_view> class_names;
    for (const ClassInfo& c : m_.classes) {
      if (!class_names.insert(c.name).second) errors_.push_back(std::format("duplicate class '{}'", c.name));
      verify_class(c);
    }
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
    if (!fn_) {
      errors_.push_back(std::move(msg));
      return;
    }
    std::string where = std::format("function '{}'", fn_->name);
    if (block_) where += std::format(", block '{}'", block_->label);
    if (instr_) where += std::format(", `{}`", print_instr(*fn_, *instr_));
    errors_.push_back(where + ": " + msg);
  }

  // Every class named by a ref type (also as an array element) must exist.
  bool type_resolves(Type t) const {
    while (t.is_array()) t = t.element();
    return !t.is_class() || m_.find_class(t.ref_type->name) != nullptr;
  }

  void check_type_resolves(Type t, std::string_view what) {
    if (!type_resolves(t)) error(std::format("{} has type {}, which names an unknown class", what, to_string(t)));
  }

  void verify_class(const ClassInfo& c) {
    if (is_reserved_type_name(c.name)) error(std::format("class name '{}' is reserved", c.name));
    std::unordered_set<std::string_view> fields;
    for (const FieldInfo& f : c.fields) {
      std::string what = std::format("field {}.{}", c.name, f.name);
      if (!fields.insert(f.name).second) error(std::format("duplicate field {}", what));
      if (!f.type.is_storage_type()) error(std::format("{} has type {}", what, to_string(f.type)));
      check_type_resolves(f.type, what);
    }
    if (c.name == "String") {
      if (c.fields.size() != 2 || c.fields[0].type != Type::ref_array(Type::u8()) ||
          c.fields[1].type != Type::i32()) {
        error("class 'String' must have fields (ref<u8[]>, i32)");
      }
    }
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

  Type reg_type(uint16_t r) const { return fn_->regs[r].type; }

  // Exact type (per is_assignable from the register to `want`).
  bool check_typed(uint16_t r, Type want, std::string_view role) {
    if (!check_reg(r, role)) return false;
    Type got = reg_type(r);
    if (!is_assignable(got, want)) {
      error(std::format("{} %{} has type {}, expected {}", role, fn_->regs[r].name, to_string(got),
                        to_string(want)));
      return false;
    }
    return true;
  }

  // Kind only: any ref type satisfies TypeKind::Ref. Used for the generic
  // columns of ops.def; heap ops then check the exact ref types.
  bool check_kind(uint16_t r, TypeKind want, std::string_view role) {
    if (!check_reg(r, role)) return false;
    Type got = reg_type(r);
    if (got.kind != want) {
      error(std::format("{} %{} has type {}, expected {}", role, fn_->regs[r].name, to_string(got),
                        want == TypeKind::Ref ? "a ref type" : type_kind_name(want)));
      return false;
    }
    return true;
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
    if (fn.ret.kind == TypeKind::U8) error("return type cannot be u8");
    check_type_resolves(fn.ret, "return value");
    std::unordered_set<std::string_view> reg_names;
    for (const RegInfo& r : fn.regs) {
      if (!r.type.is_register_type()) error(std::format("register %{} has type {}", r.name, to_string(r.type)));
      check_type_resolves(r.type, std::format("register %{}", r.name));
      if (!reg_names.insert(r.name).second) error(std::format("duplicate register %{}", r.name));
    }
    if (fn.is_extern) {
      if (fn.regs.size() != fn.num_params) error("extern function cannot declare local registers");
      if (!fn.blocks.empty() || !fn.calls.empty() || !fn.members.empty() || !fn.globals.empty() ||
          !fn.strings.empty())
        error("extern function cannot have a body");
      fn_ = nullptr;
      return;
    }
    for (const std::string& s : fn.strings)
      if (!is_valid_utf8(s)) error("string literal is not valid UTF-8");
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
        check_kind(in.dst, info.result, "destination");  // const.null: any ref type
        if (in.op == Op::ConstI32 && (in.imm < INT32_MIN || in.imm > INT32_MAX))
          error("i32 constant out of range");
        if (in.op == Op::ConstBool && in.imm != 0 && in.imm != 1) error("bool constant must be 0 or 1");
        check_no_imm();
        break;
      case Shape::Mov:
        check_no_imm();
        if (check_reg(in.dst, "destination") && check_reg(in.a, "source") &&
            !is_assignable(reg_type(in.a), reg_type(in.dst)))
          error(std::format("mov between different types ({} <- {})", to_string(reg_type(in.dst)),
                            to_string(reg_type(in.a))));
        break;
      case Shape::Unary:
        check_no_imm();
        check_kind(in.dst, info.result, "destination");
        check_kind(in.a, info.a, "operand");
        break;
      case Shape::Binary:
      case Shape::Store:
        if (info.shape == Shape::Binary) check_kind(in.dst, info.result, "destination");
        else if (in.dst != kNoReg) error("store has no destination");
        check_kind(in.a, info.a, "first operand");
        if (in.imm_b()) {
          if (info.b == TypeKind::Ref) error("ref operands cannot be immediates");
          if (info.b == TypeKind::I32 && (in.imm < INT32_MIN || in.imm > INT32_MAX))
            error("i32 immediate out of range");
          if (info.b == TypeKind::Bool && in.imm != 0 && in.imm != 1) error("bool immediate must be 0 or 1");
        } else {
          check_kind(in.b, info.b, "second operand");
        }
        if (info.shape == Shape::Store) check_kind(in.c, info.c, "value operand");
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
      case Shape::ConstStr:
        check_no_imm();
        check_typed(in.dst, Type::ref_string(), "destination");
        if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->strings.size())
          error("string literal index out of range");
        break;
      case Shape::New:
      case Shape::FieldLoad:
      case Shape::FieldStore:
        check_no_imm();
        verify_member_op(in, info);
        break;
      case Shape::GlobalLoad:
      case Shape::GlobalStore:
        check_no_imm();
        verify_global_op(in, info);
        break;
      case Shape::Effect:
        check_no_imm();
        if (in.dst != kNoReg) error(std::format("'{}' has no destination", info.name));
        check_kind(in.a, info.a, "operand");
        break;
    }
    verify_heap_types(in);
  }

  // Resolves the MemberRef of a New / FieldLoad / FieldStore.
  const MemberRef* member(const Instr& in) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->members.size()) {
      error("member side-table index out of range");
      return nullptr;
    }
    const MemberRef& mr = fn_->members[static_cast<std::size_t>(in.imm)];
    if (mr.class_index >= m_.classes.size() || m_.classes[mr.class_index].name != mr.cls) {
      error(std::format("unresolved class '{}'", mr.cls));
      return nullptr;
    }
    const ClassInfo& c = m_.classes[mr.class_index];
    if (!mr.field.empty() &&
        (mr.field_index >= c.fields.size() || c.fields[mr.field_index].name != mr.field)) {
      error(std::format("unresolved field '{}.{}'", mr.cls, mr.field));
      return nullptr;
    }
    return &mr;
  }

  // Register type for a value of storage type `t` (u8 is widened to i32).
  static Type value_type(Type t) { return t.kind == TypeKind::U8 ? Type::i32() : t; }

  void check_storage(Type t, std::string_view what) {
    if (t.kind != storage_kind(instr_->op))
      error(std::format("{} has type {}, but '{}' accesses {}", what, to_string(t), op_name(instr_->op),
                        type_kind_name(storage_kind(instr_->op))));
  }

  void verify_member_op(const Instr& in, const OpInfo& info) {
    const MemberRef* mr = member(in);
    if (!mr) return;
    const ClassInfo& c = m_.classes[mr->class_index];
    Type obj_type = Type::ref_class(c.name);
    if (info.shape == Shape::New) {
      if (!mr->field.empty()) error("'new' takes a class, not a field");
      check_typed(in.dst, obj_type, "destination");
      return;
    }
    if (mr->field.empty()) {
      error("expected a field reference (Class.field)");
      return;
    }
    check_typed(in.a, obj_type, "object operand");
    const FieldInfo& f = c.fields[mr->field_index];
    check_storage(f.type, std::format("field {}.{}", c.name, f.name));
    if (f.type.kind != storage_kind(in.op)) return;
    if (info.shape == Shape::FieldLoad) {
      if (in.c != kNoReg) error("field.load has no value operand");
      check_typed(in.dst, value_type(f.type), "destination");
    } else {
      if (in.dst != kNoReg) error("field.store has no destination");
      check_typed(in.c, value_type(f.type), "value operand");
    }
  }

  void verify_global_op(const Instr& in, const OpInfo& info) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->globals.size()) {
      error("global side-table index out of range");
      return;
    }
    const GlobalRef& gr = fn_->globals[static_cast<std::size_t>(in.imm)];
    if (gr.global_index >= m_.globals.size() || m_.globals[gr.global_index].name != gr.name) {
      error(std::format("unresolved global '{}'", gr.name));
      return;
    }
    const GlobalInfo& g = m_.globals[gr.global_index];
    check_storage(g.type, std::format("global '{}'", g.name));
    if (g.type.kind != storage_kind(in.op)) return;
    if (info.shape == Shape::GlobalLoad) {
      check_typed(in.dst, value_type(g.type), "destination");
    } else {
      if (in.dst != kNoReg) error("global.store has no destination");
      check_typed(in.a, value_type(g.type), "value operand");
    }
  }

  // Exact ref types for the array and string ops (the generic shape checks
  // already ran and checked kinds).
  void verify_heap_types(const Instr& in) {
    auto check_array = [&](uint16_t r, std::string_view role) -> std::optional<Type> {
      if (r >= fn_->regs.size()) return std::nullopt;
      Type t = reg_type(r);
      if (!t.is_ref()) return std::nullopt;  // already reported by check_kind
      if (!t.is_array()) {
        error(std::format("{} %{} has type {}, expected an array type", role, fn_->regs[r].name, to_string(t)));
        return std::nullopt;
      }
      return t;
    };
    if (is_array_new(in.op)) {
      if (auto arr = check_array(in.dst, "destination")) check_storage(arr->element(), "array element");
    } else if (in.op == Op::ArrayLen) {
      check_array(in.a, "operand");
    } else if (is_array_load(in.op) || is_array_store(in.op)) {
      auto arr = check_array(in.a, "array operand");
      if (!arr) return;
      Type elem = arr->element();
      check_storage(elem, "array element");
      if (elem.kind != storage_kind(in.op)) return;
      if (!elem.is_ref()) return;  // primitive operand types were fully checked by the shape
      if (is_array_load(in.op)) check_typed(in.dst, elem, "destination");
      else check_typed(in.c, elem, "value operand");
    } else if (in.op == Op::StringLen || in.op == Op::PrintStr) {
      if (in.a < fn_->regs.size() && reg_type(in.a).is_ref()) check_typed(in.a, Type::ref_string(), "operand");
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
