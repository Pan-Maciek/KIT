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

  bool interface_extends(uint32_t sub_idx, uint32_t target_idx, std::unordered_set<uint32_t>& seen) const {
    if (sub_idx == target_idx) return true;
    if (!seen.insert(sub_idx).second) return false;
    const ClassInfo& c = m_.classes[sub_idx];
    for (uint32_t si : c.super_interface_indices) {
      if (si < m_.classes.size() && interface_extends(si, target_idx, seen)) return true;
    }
    return false;
  }

  bool is_class_subtype(uint32_t sub_idx, uint32_t super_idx) const {
    if (sub_idx == super_idx) return true;
    if (sub_idx >= m_.classes.size() || super_idx >= m_.classes.size()) return false;
    const ClassInfo& sub = m_.classes[sub_idx];
    const ClassInfo& sup = m_.classes[super_idx];
    if (sub.is_interface) {
      if (!sup.is_interface) return false;
      std::unordered_set<uint32_t> seen;
      return interface_extends(sub_idx, super_idx, seen);
    }
    if (sup.is_interface) {
      for (const IfaceImplInfo& ii : sub.iface_impls) {
        if (ii.iface_index == super_idx) return true;
      }
      return false;
    }
    std::unordered_set<uint32_t> seen;
    uint32_t cur = sub.parent_index;
    while (cur < m_.classes.size() && seen.insert(cur).second) {
      if (cur == super_idx) return true;
      cur = m_.classes[cur].parent_index;
    }
    return false;
  }

  // Assignability (kit::is_assignable) plus class / interface subtyping: a
  // non-null ref goes anywhere its nullable twin or a supertype goes; a
  // nullable ref never goes where a non-null one is expected.
  bool is_subtype(Type from, Type to) const {
    if (is_assignable(from, to)) return true;
    if (!from.is_ref() || !to.is_ref() || (from.nullable && !to.nullable)) return false;
    from = from.non_null();
    to = to.non_null();
    if (from == to) return true;
    if (from.is_class() && to.is_class()) {
      uint32_t fi = m_.class_index(from.ref_type->name);
      uint32_t ti = m_.class_index(to.ref_type->name);
      return is_class_subtype(fi, ti);
    }
    return false;
  }

  void verify_vmethod_impl(const ClassInfo& owner, uint32_t owner_idx, std::string_view label,
                           const VMethodInfo& sig, const std::string& impl_name, uint32_t impl_idx) {
    if (impl_idx >= m_.functions.size() || m_.functions[impl_idx].name != impl_name) {
      error(std::format("{} references unknown function '{}'", label, impl_name));
      return;
    }
    const Function& fn = m_.functions[impl_idx];
    if (fn.num_params != 1 + sig.params.size()) {
      error(std::format("{} implementation '{}' expects {} parameter(s), slot needs {}", label, fn.name,
                        fn.num_params, 1 + sig.params.size()));
      return;
    }
    // Dispatch never passes null: the receiver parameter may be non-null.
    if (fn.regs.empty() || !is_subtype(Type::ref_class(owner.name).non_null(), fn.regs[0].type)) {
      error(std::format("{} implementation '{}' receiver type {} is not compatible with ref<{}>", label, fn.name,
                        fn.regs.empty() ? "none" : to_string(fn.regs[0].type), owner.name));
    }
    for (std::size_t k = 0; k < sig.params.size(); ++k) {
      if (fn.regs[1 + k].type != sig.params[k]) {
        error(std::format("{} implementation '{}' parameter {} has type {}, expected {}", label, fn.name, k + 2,
                          to_string(fn.regs[1 + k].type), to_string(sig.params[k])));
      }
    }
    if (fn.ret != sig.ret) {
      error(std::format("{} implementation '{}' returns {}, expected {}", label, fn.name, to_string(fn.ret),
                        to_string(sig.ret)));
    }
    (void)owner_idx;
  }

  void verify_class(const ClassInfo& c) {
    uint32_t c_idx = static_cast<uint32_t>(&c - m_.classes.data());
    if (is_reserved_type_name(c.name)) error(std::format("class name '{}' is reserved", c.name));
    if (c.is_interface) {
      if (!c.parent.empty()) error(std::format("interface '{}' cannot have a parent class", c.name));
      if (!c.fields.empty()) error(std::format("interface '{}' cannot have fields", c.name));
      if (!c.iface_impls.empty()) error(std::format("interface '{}' cannot have iface impls", c.name));
      std::unordered_set<uint32_t> seen_si;
      for (std::size_t i = 0; i < c.super_interfaces.size(); ++i) {
        uint32_t si = i < c.super_interface_indices.size() ? c.super_interface_indices[i] : kUnresolved;
        if (si >= m_.classes.size() || m_.classes[si].name != c.super_interfaces[i]) {
          error(std::format("interface '{}' has unknown super-interface '{}'", c.name, c.super_interfaces[i]));
        } else if (!m_.classes[si].is_interface) {
          error(std::format("interface '{}' cannot extend class '{}'", c.name, c.super_interfaces[i]));
        } else {
          if (!seen_si.insert(si).second)
            error(std::format("interface '{}' lists super-interface '{}' twice", c.name, c.super_interfaces[i]));
          std::unordered_set<uint32_t> cycle_seen;
          if (interface_extends(si, c_idx, cycle_seen))
            error(std::format("interface '{}' has an inheritance cycle", c.name));
        }
      }
    } else if (!c.super_interfaces.empty()) {
      error(std::format("class '{}' cannot declare super_interfaces (use iface impls)", c.name));
    }

    const ClassInfo* parent = nullptr;
    if (!c.parent.empty() && !c.is_interface) {
      if (c.parent_index >= m_.classes.size() || m_.classes[c.parent_index].name != c.parent) {
        error(std::format("class '{}' has unknown parent '{}'", c.name, c.parent));
      } else if (m_.classes[c.parent_index].is_interface) {
        error(std::format("class '{}' cannot extend interface '{}'", c.name, c.parent));
      } else {
        // Cycle detection.
        std::unordered_set<uint32_t> seen{c_idx};
        uint32_t cur = c.parent_index;
        bool cycle = false;
        while (cur < m_.classes.size()) {
          if (!seen.insert(cur).second) {
            cycle = true;
            break;
          }
          cur = m_.classes[cur].parent_index;
        }
        if (cycle) error(std::format("class '{}' has an inheritance cycle", c.name));
        else parent = &m_.classes[c.parent_index];
      }
    }

    std::unordered_set<std::string_view> fields;
    for (const FieldInfo& f : c.fields) {
      std::string what = std::format("field {}.{}", c.name, f.name);
      if (!fields.insert(f.name).second) error(std::format("duplicate field {}", what));
      if (!f.type.is_storage_type()) error(std::format("{} has type {}", what, to_string(f.type)));
      check_type_resolves(f.type, what);
    }

    // Verify vtable.
    std::unordered_set<std::string_view> vnames;
    for (std::size_t i = 0; i < c.vtable.size(); ++i) {
      const VMethodInfo& vm = c.vtable[i];
      std::string what = std::format("vmethod {}.{}", c.name, vm.name);
      if (!vnames.insert(vm.name).second) error(std::format("duplicate {}", what));
      if (vm.ret.kind == TypeKind::U8) error(std::format("{} return type cannot be u8", what));
      check_type_resolves(vm.ret, what);
      for (Type pt : vm.params) {
        if (!pt.is_register_type()) error(std::format("{} has invalid parameter type {}", what, to_string(pt)));
        check_type_resolves(pt, what);
      }
      if (c.is_interface) {
        if (!vm.impl.empty()) error(std::format("interface {} cannot have an implementation", what));
      } else if (vm.impl.empty()) {
        if (!c.is_abstract) error(std::format("concrete class '{}' has abstract {}", c.name, what));
      } else {
        verify_vmethod_impl(c, c_idx, what, vm, vm.impl, vm.impl_index);
      }
    }
    if (parent) {
      if (c.vtable.size() < parent->vtable.size()) {
        error(std::format("class '{}' vtable is shorter than parent '{}' vtable", c.name, parent->name));
      } else {
        for (std::size_t i = 0; i < parent->vtable.size(); ++i) {
          const VMethodInfo& pvm = parent->vtable[i];
          const VMethodInfo& cvm = c.vtable[i];
          if (cvm.name != pvm.name || cvm.params != pvm.params || cvm.ret != pvm.ret) {
            error(std::format("class '{}' vtable slot {} ('{}') does not match parent '{}' slot ('{}')", c.name, i,
                              cvm.name, parent->name, pvm.name));
          }
        }
      }
    }

    // Verify interface implementations.
    std::unordered_set<uint32_t> implemented_ifaces;
    for (const IfaceImplInfo& ii : c.iface_impls) {
      if (ii.iface_index >= m_.classes.size() || m_.classes[ii.iface_index].name != ii.iface) {
        error(std::format("class '{}' implements unknown interface '{}'", c.name, ii.iface));
        continue;
      }
      const ClassInfo& iface = m_.classes[ii.iface_index];
      if (!iface.is_interface) {
        error(std::format("class '{}' iface entry '{}' is not an interface", c.name, ii.iface));
        continue;
      }
      if (!implemented_ifaces.insert(ii.iface_index).second)
        error(std::format("class '{}' lists interface '{}' twice", c.name, ii.iface));
      if (ii.impls.size() != iface.vtable.size()) {
        error(std::format("class '{}' impl for interface '{}' has {} slot(s), expected {}", c.name, ii.iface,
                          ii.impls.size(), iface.vtable.size()));
        continue;
      }
      for (std::size_t j = 0; j < ii.impls.size(); ++j) {
        std::string label = std::format("class '{}' iface '{}.{}'", c.name, ii.iface, iface.vtable[j].name);
        if (ii.impls[j].empty()) {
          if (!c.is_abstract) error(std::format("{} is unimplemented on concrete class", label));
        } else {
          uint32_t fn_idx = j < ii.impl_indices.size() ? ii.impl_indices[j] : kUnresolved;
          verify_vmethod_impl(c, c_idx, label, iface.vtable[j], ii.impls[j], fn_idx);
        }
      }
    }
    // Every super-interface of an implemented interface must also be listed.
    for (uint32_t iface_idx : implemented_ifaces) {
      for (uint32_t si : m_.classes[iface_idx].super_interface_indices) {
        if (si < m_.classes.size() && !implemented_ifaces.contains(si)) {
          error(std::format("class '{}' implements '{}' but is missing its super-interface '{}'", c.name,
                            m_.classes[iface_idx].name, m_.classes[si].name));
        }
      }
    }

    if (c.name == "String") {
      if (c.is_interface || c.is_abstract || !c.parent.empty())
        error("class 'String' cannot be an interface, abstract, or have a parent");
      if (c.fields.size() != 2 || c.fields[0].type.erased() != Type::ref_array(Type::u8()).erased() ||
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

  // Exact or subtype-compatible type (from the register to `want`).
  bool check_typed(uint16_t r, Type want, std::string_view role) {
    if (!check_reg(r, role)) return false;
    Type got = reg_type(r);
    if (!is_subtype(got, want)) {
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
    const std::size_t errors_before = errors_.size();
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
          !fn.type_ops.empty() || !fn.strings.empty())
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
    if (errors_.size() == errors_before) check_definite_assignment(fn);
    fn_ = nullptr;
  }

  // Calls f(reg) for every register `in` reads. Assumes the instruction
  // passed verify_instr (side-table indices in range).
  template <typename F>
  void for_each_read(const Instr& in, F&& f) const {
    const OpInfo& info = op_info(in.op);
    switch (info.shape) {
      case Shape::Const:
      case Shape::ConstStr:
      case Shape::New:
      case Shape::GlobalLoad:
      case Shape::Jmp:
        break;
      case Shape::Mov:
      case Shape::Unary:
      case Shape::Br:
      case Shape::FieldLoad:
      case Shape::GlobalStore:
      case Shape::TypeOp:
      case Shape::Effect:
        f(in.a);
        break;
      case Shape::Ret:
        if (in.a != kNoReg) f(in.a);
        break;
      case Shape::Binary:
        f(in.a);
        if (!in.imm_b()) f(in.b);
        break;
      case Shape::Store:
        f(in.a);
        if (!in.imm_b()) f(in.b);
        f(in.c);
        break;
      case Shape::FieldStore:
        f(in.a);
        f(in.c);
        break;
      case Shape::Call:
        for (Reg r : fn_->calls[static_cast<std::size_t>(in.imm)].args) f(r);
        break;
    }
  }

  // Definite assignment (docs/ir.md "Definite assignment"): no register is
  // read on any path from the entry before it is written. Parameters are
  // written on entry. A forward "must" dataflow over the CFG: a register is
  // assigned at a block's start iff it is assigned at the end of every
  // predecessor. Unreachable blocks are not checked (their state stays "all
  // assigned"). Edges come from successors(); exceptional edges into handler
  // blocks, when the IR gets them, are added there.
  static void successors(const Block& b, std::vector<BlockId>& out) {
    out.clear();
    const Instr& t = b.instrs.back();
    switch (op_info(t.op).shape) {
      case Shape::Jmp: out.push_back(t.b); break;
      case Shape::Br: out.push_back(t.b); out.push_back(t.c); break;
      default: break;
    }
  }

  // Registers start zeroed, and the zero is a valid value of every primitive
  // and nullable ref type, so reading one of those before its first write is
  // well-defined. Only for non-null refs is the zero (null) not a value of
  // the type; definite assignment is what makes non-null register types a
  // guarantee. (The frozen C++ front end reads never-written nullable and
  // primitive registers on paths that are dynamically unreachable, e.g.
  // after an exhaustive `when`; that stays valid.)
  static bool needs_definite_assignment(Type t) { return t.is_ref() && !t.nullable; }

  void check_definite_assignment(const Function& fn) {
    const std::size_t nregs = fn.regs.size(), nwords = (nregs + 63) / 64, nblocks = fn.blocks.size();
    if (nblocks == 0) return;
    using Bits = std::vector<uint64_t>;
    auto set = [](Bits& b, std::size_t r) { b[r / 64] |= uint64_t{1} << (r % 64); };
    auto test = [](const Bits& b, std::size_t r) { return (b[r / 64] >> (r % 64)) & 1; };
    // in[b]: registers assigned on every path to b's start. Start at "all"
    // (top) and shrink; reached[b] marks blocks reached from the entry.
    std::vector<Bits> in(nblocks, Bits(nwords, ~uint64_t{0}));
    std::vector<char> reached(nblocks, 0);
    Bits entry(nwords, 0);
    for (std::size_t r = 0; r < fn.num_params; ++r) set(entry, r);
    in[0] = entry;
    reached[0] = 1;
    std::vector<BlockId> work{0}, succ;
    std::vector<char> queued(nblocks, 0);
    queued[0] = 1;
    while (!work.empty()) {
      BlockId b = work.back();
      work.pop_back();
      queued[b] = 0;
      Bits cur = in[b];
      for (const Instr& in_ : fn.blocks[b].instrs)
        if (in_.dst != kNoReg && in_.dst < nregs) set(cur, in_.dst);
      successors(fn.blocks[b], succ);
      for (BlockId s : succ) {
        bool changed = !reached[s];
        reached[s] = 1;
        for (std::size_t w = 0; w < nwords; ++w) {
          uint64_t v = in[s][w] & cur[w];
          if (v != in[s][w]) changed = true;
          in[s][w] = v;
        }
        if (changed && !queued[s]) {
          queued[s] = 1;
          work.push_back(s);
        }
      }
    }
    for (std::size_t bi = 0; bi < nblocks; ++bi) {
      if (!reached[bi]) continue;
      block_ = &fn.blocks[bi];
      Bits cur = in[bi];
      for (const Instr& i : fn.blocks[bi].instrs) {
        instr_ = &i;
        for_each_read(i, [&](Reg r) {
          if (r < nregs && !test(cur, r) && needs_definite_assignment(fn.regs[r].type)) {
            error(std::format("register %{} may be read before it is written", fn.regs[r].name));
            set(cur, r);  // report once per path segment
          }
        });
        if (i.dst != kNoReg && i.dst < nregs) set(cur, i.dst);
      }
    }
    block_ = nullptr;
    instr_ = nullptr;
  }

  void verify_instr(const Instr& in) {
    if (static_cast<std::size_t>(in.op) >= kNumOps) {
      error("invalid opcode");
      return;
    }
    const OpInfo& info = op_info(in.op);
    switch (info.shape) {
      case Shape::Const:
        if (in.op == Op::Default) {  // any register type: its zero value
          check_reg(in.dst, "destination");
          check_no_imm();
          if (in.imm != 0) error("'default' takes no operand");
          break;
        }
        check_kind(in.dst, info.result, "destination");  // const.null: any nullable ref type
        if (in.op == Op::ConstNull && in.dst < fn_->regs.size() && reg_type(in.dst).is_ref() &&
            !reg_type(in.dst).nullable)
          error(std::format("const.null into non-null register %{} of type {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst))));
        if (in.op == Op::ConstI32 && (in.imm < INT32_MIN || in.imm > INT32_MAX))
          error("i32 constant out of range");
        if (in.op == Op::ConstBool && in.imm != 0 && in.imm != 1) error("bool constant must be 0 or 1");
        check_no_imm();
        break;
      case Shape::Mov:
        check_no_imm();
        if (check_reg(in.dst, "destination") && check_reg(in.a, "source") &&
            !is_subtype(reg_type(in.a), reg_type(in.dst)))
          error(std::format("mov between different types ({} <- {})", to_string(reg_type(in.dst)),
                            to_string(reg_type(in.a))));
        break;
      case Shape::Unary:
        check_no_imm();
        check_kind(in.dst, info.result, "destination");
        if (check_kind(in.a, info.a, "operand") && in.op == Op::NonNull && check_reg(in.dst, "destination") &&
            !is_subtype(reg_type(in.a).non_null(), reg_type(in.dst)))
          error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(reg_type(in.a).non_null())));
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
        if (check_reg(in.dst, "destination") && !is_subtype(Type::ref_string().non_null(), reg_type(in.dst)))
          error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(Type::ref_string().non_null())));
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
      case Shape::TypeOp:
        check_no_imm();
        verify_type_op(in);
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
    Type obj_type = Type::ref_class(c.name);  // nullable: a null object operand traps
    if (info.shape == Shape::New) {
      obj_type = obj_type.non_null();
      if (!mr->field.empty()) error("'new' takes a class, not a field");
      if (c.is_interface) error(std::format("cannot instantiate interface '{}'", c.name));
      if (c.is_abstract) error(std::format("cannot instantiate abstract class '{}'", c.name));
      if (check_reg(in.dst, "destination") && !is_subtype(obj_type, reg_type(in.dst)))
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(obj_type)));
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
      if (check_reg(in.dst, "destination") && !is_subtype(value_type(f.type), reg_type(in.dst)))
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(value_type(f.type))));
    } else {
      if (in.dst != kNoReg) error("field.store has no destination");
      check_typed(in.c, value_type(f.type), "value operand");
    }
  }

  void verify_type_op(const Instr& in) {
    if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn_->type_ops.size()) {
      error("type_ops side-table index out of range");
      return;
    }
    Type target = fn_->type_ops[static_cast<std::size_t>(in.imm)];
    if (!target.is_ref() || target.is_untyped_ref()) {
      error(std::format("'{}' target type must be a typed ref, got {}", op_name(in.op), to_string(target)));
      return;
    }
    check_type_resolves(target, op_name(in.op));
    bool operand_ok = check_kind(in.a, TypeKind::Ref, "operand");
    if (in.op == Op::IsType) {
      check_typed(in.dst, Type::bool_(), "destination");  // the target's `?` is ignored: null is never an instance
    } else {
      // null passes through a cast, so the result is nullable if the operand is.
      Type result = target.with_nullable(target.nullable || (operand_ok && reg_type(in.a).nullable));
      if (check_reg(in.dst, "destination") && !is_subtype(result, reg_type(in.dst)))
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(result)));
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
      if (check_reg(in.dst, "destination") && !is_subtype(value_type(g.type), reg_type(in.dst)))
        error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(value_type(g.type))));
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
      if (is_array_load(in.op)) {
        if (check_reg(in.dst, "destination") && !is_subtype(elem, reg_type(in.dst)))
          error(std::format("destination %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(elem)));
      } else {
        check_typed(in.c, elem, "value operand");
      }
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
    if (in.op == Op::Call) {
      if (!ci.method.empty()) {
        error("direct 'call' cannot name a virtual method");
        return;
      }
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
        else if (check_reg(in.dst, "call result") && !is_subtype(callee.ret, reg_type(in.dst)))
          error(std::format("call result %{} has type {}, expected {}", fn_->regs[in.dst].name,
                            to_string(reg_type(in.dst)), to_string(callee.ret)));
      }
      return;
    }
    // CallVirt or CallIface.
    if (ci.method.empty() || ci.callee_index >= m_.classes.size() || m_.classes[ci.callee_index].name != ci.callee) {
      error(std::format("unresolved virtual call to '{}.{}'", ci.callee, ci.method));
      return;
    }
    const ClassInfo& cls = m_.classes[ci.callee_index];
    if (in.op == Op::CallVirt && cls.is_interface) {
      error(std::format("'call.virt' cannot target interface '{}' (use 'call.iface')", cls.name));
      return;
    }
    if (in.op == Op::CallIface && !cls.is_interface) {
      error(std::format("'call.iface' cannot target class '{}' (use 'call.virt')", cls.name));
      return;
    }
    if (ci.slot_index >= cls.vtable.size() || cls.vtable[ci.slot_index].name != ci.method) {
      error(std::format("unresolved virtual method '{}.{}'", ci.callee, ci.method));
      return;
    }
    const VMethodInfo& vm = cls.vtable[ci.slot_index];
    if (ci.args.size() != 1 + vm.params.size()) {
      error(std::format("'{}.{}' expects {} argument(s) (including receiver), got {}", cls.name, vm.name,
                        1 + vm.params.size(), ci.args.size()));
    } else {
      check_typed(ci.args[0], Type::ref_class(cls.name), "receiver");
      for (std::size_t i = 0; i < vm.params.size(); ++i)
        check_typed(ci.args[1 + i], vm.params[i], std::format("argument {}", i + 2));
    }
    if (in.dst != kNoReg) {
      if (vm.ret.is_void())
        error(std::format("'{}.{}' returns void; cannot assign its result", cls.name, vm.name));
      else if (check_reg(in.dst, "call result") && !is_subtype(vm.ret, reg_type(in.dst)))
        error(std::format("call result %{} has type {}, expected {}", fn_->regs[in.dst].name,
                          to_string(reg_type(in.dst)), to_string(vm.ret)));
    }
  }
};

}  // namespace

std::vector<std::string> verify(const Module& m) { return Verifier(m).run(); }

}  // namespace kit
