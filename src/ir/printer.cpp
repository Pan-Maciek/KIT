#include "ir/printer.h"

#include <bit>
#include <format>
#include <unordered_map>
#include <utility>

#include "ir/string_literal.h"

namespace kit {

namespace {

// While print_module runs, signatures are written with the names of the type parameters of the declaration they
// identify (`[ref<Box<#T>>, #T]`); elsewhere, or when that declaration is unknown, with their ordinals (`#0`).
struct NamingContext {
  const Module* m;
  std::unordered_map<std::string, uint32_t> fn_by_key;  // name + canonical signature
};
thread_local const NamingContext* naming = nullptr;

// `name[sig]` with the signature in the function's own parameter names.
std::string named_fn_ref(const std::string& ref) {
  if (!naming) return ref;
  auto [n, s] = split_fn_ref(ref);
  if (s.empty()) return ref;
  auto it = naming->fn_by_key.find(ref);
  if (it == naming->fn_by_key.end()) return ref;
  return std::string(n) + Module::name_sig_params(s, naming->m->functions[it->second].type_params);
}

// The signature of a virtual method declared by class `cls`, in that class's parameter names.
std::string named_decl_sig(const std::string& cls, const std::string& sig) {
  if (!naming || sig.empty()) return sig;
  const ClassInfo* c = naming->m->find_class(cls);
  return c ? Module::name_sig_params(sig, c->type_params) : sig;
}

std::string named_call_sig(const CallInfo& ci) {
  if (!naming || ci.sig.empty() || ci.callee_index == kUnresolved) return ci.sig;
  const Module& m = *naming->m;
  if (ci.method.empty()) {
    if (ci.callee_index >= m.functions.size()) return ci.sig;
    return Module::name_sig_params(ci.sig, m.functions[ci.callee_index].type_params);
  }
  if (ci.callee_index >= m.classes.size() || ci.slot_index >= m.classes[ci.callee_index].vtable.size()) return ci.sig;
  uint32_t decl = m.classes[ci.callee_index].vtable[ci.slot_index].decl_class;
  return decl < m.classes.size() ? Module::name_sig_params(ci.sig, m.classes[decl].type_params) : ci.sig;
}

std::string reg_name(const Function& fn, uint16_t r) {
  if (r < fn.regs.size()) return "%" + fn.regs[r].name;
  return std::format("%?{}", r);
}

std::string block_name(const Function& fn, uint16_t b) {
  if (b < fn.blocks.size()) return fn.blocks[b].label;
  return std::format("?{}", b);
}

std::string imm_text(TypeKind t, int64_t imm) {
  switch (t) {
    case TypeKind::F64: return format_f64(std::bit_cast<double>(imm));
    case TypeKind::Bool: return imm ? "true" : "false";
    case TypeKind::U32: return std::to_string(static_cast<uint32_t>(imm));
    case TypeKind::U64: return std::to_string(static_cast<uint64_t>(imm));
    default: return std::to_string(imm);
  }
}

// `<a, b>` in element spelling (empty for no arguments).
std::string type_args_text(const std::vector<Type>& args) {
  if (args.empty()) return {};
  std::string s = "<";
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (i) s += ", ";
    s += element_spelling(args[i]);
  }
  return s + ">";
}

std::string type_params_text(const std::vector<TypeParam>& tps, uint16_t num_this) {
  if (tps.empty()) return {};
  std::string s = "<";
  for (std::size_t i = 0; i < tps.size(); ++i) {
    if (i) s += ", ";
    if (i < num_this) s += "this ";
    s += param_spelling(tps[i].name);
    if (!tps[i].bound.is_void()) s += ": " + to_string(tps[i].bound);
  }
  return s + ">";
}

std::string member_name(const Function& fn, int64_t imm) {
  if (imm < 0 || static_cast<std::size_t>(imm) >= fn.members.size()) return std::format("?member{}", imm);
  const MemberRef& mr = fn.members[static_cast<std::size_t>(imm)];
  std::string cls = mr.cls + type_args_text(mr.type_args);
  return mr.field.empty() ? cls : cls + "::" + mr.field;
}

std::string global_name(const Function& fn, int64_t imm) {
  if (imm < 0 || static_cast<std::size_t>(imm) >= fn.globals.size()) return std::format("?global{}", imm);
  return fn.globals[static_cast<std::size_t>(imm)].name;
}

}  // namespace

std::string format_f64(double d) {
  std::string s = std::format("{}", d);
  // Make sure it does not read as an integer literal.
  if (s.find_first_of(".einra") == std::string::npos) s += ".0";
  return s;
}

std::string print_instr(const Function& fn, const Instr& in) {
  const OpInfo& info = op_info(in);
  std::string s;
  if (in.dst != kNoReg) s += reg_name(fn, in.dst) + " = ";
  s += info.name;

  auto const_or_imm = [&](TypeKind t) {
    if (uses_const_pool(in) && (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn.consts.size()))
      return std::format("?const{}", in.imm);
    return imm_text(t, fn.const_value(in));
  };
  auto operand_b = [&](TypeKind t) {
    return in.imm_b() ? const_or_imm(t) : reg_name(fn, in.b);
  };

  switch (info.shape) {
    case Shape::Const:
      if (in.op != Op::ConstNull && in.op != Op::Default) s += " " + const_or_imm(info.result);
      break;
    case Shape::Mov:
    case Shape::Unary:
      s += " " + reg_name(fn, in.a);
      break;
    case Shape::Binary:
      s += " " + reg_name(fn, in.a) + ", " + operand_b(info.b);
      break;
    case Shape::Store:
      s += " " + reg_name(fn, in.a) + ", " + operand_b(info.b) + ", " + reg_name(fn, in.c);
      break;
    case Shape::Call:
    case Shape::ClosureNew: {
      if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn.calls.size()) {
        s += std::format(" ?call{}()", in.imm);
        break;
      }
      const CallInfo& ci = fn.calls[static_cast<std::size_t>(in.imm)];
      s += " " + ci.callee + type_args_text(ci.type_args) + (ci.method.empty() ? "" : "::" + ci.method) +
           named_call_sig(ci) + "(";
      for (std::size_t i = 0; i < ci.args.size(); ++i) {
        if (i) s += ", ";
        s += reg_name(fn, ci.args[i]);
      }
      s += ")";
      break;
    }
    case Shape::Jmp:
      s += " " + block_name(fn, in.b);
      break;
    case Shape::Br:
      s += " " + reg_name(fn, in.a) + ", " + block_name(fn, in.b) + ", " + block_name(fn, in.c);
      break;
    case Shape::Switch: {
      s += " " + reg_name(fn, in.a) + ", ";
      if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn.switches.size()) {
        s += std::format("?switch{}", in.imm);
        break;
      }
      const SwitchInfo& sw = fn.switches[static_cast<std::size_t>(in.imm)];
      s += block_name(fn, sw.default_block) + ", [";
      for (std::size_t i = 0; i < sw.cases.size(); ++i) {
        if (i) s += ", ";
        s += std::format("{} -> {}", sw.cases[i].value, block_name(fn, sw.cases[i].target));
      }
      s += "]";
      break;
    }
    case Shape::Ret:
      if (in.a != kNoReg) s += " " + reg_name(fn, in.a);
      break;
    case Shape::ConstStr:
    case Shape::Trap:
      if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn.strings.size())
        s += std::format(" ?str{}", in.imm);
      else
        s += " " + encode_string_literal(fn.strings[static_cast<std::size_t>(in.imm)]);
      break;
    case Shape::New:
      s += " " + member_name(fn, in.imm);
      break;
    case Shape::FieldLoad:
      s += " " + reg_name(fn, in.a) + ", " + member_name(fn, in.imm);
      break;
    case Shape::FieldStore:
      s += " " + reg_name(fn, in.a) + ", " + member_name(fn, in.imm) + ", " + reg_name(fn, in.c);
      break;
    case Shape::GlobalLoad:
      s += " " + global_name(fn, in.imm);
      break;
    case Shape::GlobalStore:
      s += " " + global_name(fn, in.imm) + ", " + reg_name(fn, in.a);
      break;
    case Shape::TypeOp:
      s += " " + reg_name(fn, in.a) + ", ";
      if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn.type_ops.size())
        s += std::format("?type{}", in.imm);
      else
        s += to_string(fn.type_ops[static_cast<std::size_t>(in.imm)]);
      break;
    case Shape::Effect:
      s += " " + reg_name(fn, in.a);
      break;
    case Shape::RefStore:
      s += " " + reg_name(fn, in.a) + ", " + reg_name(fn, in.c);
      break;
    case Shape::ClosureCap:
      s += " " + reg_name(fn, in.a) + ", " + std::to_string(in.imm);
      break;
    case Shape::ClosureCall: {
      s += " " + reg_name(fn, in.a);
      if (in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn.calls.size()) {
        s += std::format("(?call{})", in.imm);
        break;
      }
      const CallInfo& ci = fn.calls[static_cast<std::size_t>(in.imm)];
      s += "(";
      for (std::size_t i = 0; i < ci.args.size(); ++i) {
        if (i) s += ", ";
        s += reg_name(fn, ci.args[i]);
      }
      s += ")";
      break;
    }
  }
  return s;
}

// The `meta` line before a declaration (docs/internals/ir.md "Modules and metadata"); "" for the default.
std::string meta_line(const DeclMeta& meta, std::string_view indent = "") {
  if (meta == DeclMeta{}) return {};
  std::string s(indent);
  s += meta.visibility == Visibility::Public     ? "meta public"
       : meta.visibility == Visibility::Internal ? "meta internal"
                                                 : "meta private";
  if (meta.generated != GeneratedKind::Source) s += std::format(" {}", generated_kind_name(meta.generated));
  if (!meta.owner.empty()) s += " owner " + encode_string_literal(meta.owner);
  if (!meta.provenance.empty()) s += " file " + encode_string_literal(meta.provenance);
  s += "\n";
  return s;
}

std::string print_function(const Function& fn) {
  std::string s = meta_line(fn.meta);
  if (!fn.native_name.empty()) s += "native " + fn.native_name + "\n";
  s += (fn.is_extern ? "extern fun " : "fun ") + fn.name +
                  type_params_text(fn.type_params, fn.num_this_tparams) + "(";
  for (std::size_t i = 0; i < fn.num_params && i < fn.regs.size(); ++i) {
    if (i) s += ", ";
    s += "%" + fn.regs[i].name + ": " + to_string(fn.regs[i].type);
  }
  s += ")";
  if (!fn.ret.is_void()) s += ": " + to_string(fn.ret);
  if (!fn.captures.empty()) {
    s += " captures ";
    for (std::size_t i = 0; i < fn.captures.size(); ++i) {
      if (i) s += ", ";
      s += to_string(fn.captures[i]);
    }
  }
  s += "\n";
  if (fn.is_extern) return s;
  if (fn.regs.size() > fn.num_params) {
    s += "  regs ";
    for (std::size_t i = fn.num_params; i < fn.regs.size(); ++i) {
      if (i != fn.num_params) s += ", ";
      s += "%" + fn.regs[i].name + ": " + to_string(fn.regs[i].type);
    }
    s += "\n";
  }
  for (const Block& b : fn.blocks) {
    s += b.label + ":\n";
    for (const Instr& in : b.instrs) s += "  " + print_instr(fn, in) + "\n";
  }
  s += "end\n";
  return s;
}

std::string print_class(const ClassInfo& c) {
  std::string s = meta_line(c.meta);
  if (c.is_interface) {
    s += "interface " + c.name + type_params_text(c.type_params, 0);
    if (!c.super_interfaces.empty()) {
      s += " extends ";
      for (std::size_t i = 0; i < c.super_interfaces.size(); ++i) {
        if (i) s += ", ";
        s += c.super_interfaces[i];
        if (i < c.super_interface_args.size()) s += type_args_text(c.super_interface_args[i]);
      }
    }
  } else {
    s += (c.is_abstract ? "abstract class " : "class ") + c.name + type_params_text(c.type_params, 0);
    if (!c.parent.empty()) s += " extends " + c.parent + type_args_text(c.parent_args);
  }
  s += "\n";
  for (const FieldInfo& f : c.fields)
    s += meta_line(f.meta, "  ") + "  field " + f.name + ": " + to_string(f.type) + (f.readonly ? " readonly" : "") + "\n";
  for (const VMethodInfo& vm : c.vdecls) {
    s += meta_line(vm.meta, "  ");
    s += "  virtual " + vm.name + "(";
    for (std::size_t i = 0; i < vm.params.size(); ++i) {
      if (i) s += ", ";
      s += to_string(vm.params[i]);
    }
    s += ")";
    if (!vm.ret.is_void()) s += ": " + to_string(vm.ret);
    if (!vm.impl.empty()) s += " = " + named_fn_ref(vm.impl);
    s += "\n";
  }
  for (const OverrideInfo& ov : c.overrides) {
    s += "  override " + ov.cls + "::" + ov.name + named_decl_sig(ov.cls, ov.sig);
    if (!ov.impl.empty()) s += " = " + named_fn_ref(ov.impl);
    s += "\n";
  }
  for (const IfaceImplInfo& ii : c.iface_impls) {
    s += "  iface " + ii.iface + type_args_text(ii.iface_args) + "\n";
    for (const IfaceEntryInfo& e : ii.entries) {
      s += "  implement " + ii.iface + type_args_text(ii.iface_args) + "::" + e.name + named_decl_sig(ii.iface, e.sig);
      if (!e.impl.empty()) s += " = " + named_fn_ref(e.impl);
      s += "\n";
    }
  }
  s += "end\n";
  return s;
}

std::string print_struct(const StructInfo& st) {
  std::string s = meta_line(st.meta) + std::format("struct {} size {} align {}\n", st.name, st.size, st.align);
  for (const StructField& f : st.fields)
    s += meta_line(f.meta, "  ") + std::format("  field {}: {} at {}\n", f.name, to_string(f.type), f.offset);
  if (!st.equals_fn.empty()) s += std::format("  equals {}\n", named_fn_ref(st.equals_fn));
  if (!st.hash_fn.empty()) s += std::format("  hash {}\n", named_fn_ref(st.hash_fn));
  s += "end\n";
  return s;
}

std::string print_module(const Module& m) {
  NamingContext ctx{&m, {}};
  for (std::size_t i = 0; i < m.functions.size(); ++i)
    ctx.fn_by_key.try_emplace(m.functions[i].name + m.functions[i].sig(), static_cast<uint32_t>(i));
  struct Scope {
    const NamingContext* saved = std::exchange(naming, nullptr);
    ~Scope() { naming = saved; }
  } scope;
  naming = &ctx;
  std::string s;
  for (const ModuleDef& def : m.modules) {
    s += "module " + encode_string_literal(def.name) + " " + encode_string_literal(def.version);
    for (std::size_t i = 0; i < def.dependencies.size(); ++i)
      s += (i ? ", " : " deps ") + encode_string_literal(def.dependencies[i]);
    if (def.implicit) s += " implicit";
    s += "\n";
  }
  bool first = m.modules.empty();
  if (!m.entry.empty()) {
    s += "entry " + m.entry + "\n";
    first = false;
  }
  if (!m.globals.empty()) {
    for (const GlobalInfo& g : m.globals)
      s += meta_line(g.meta) + "global " + g.name + ": " + to_string(g.type) + (g.init.empty() ? "" : " init " + named_fn_ref(g.init)) + "\n";
    first = false;
  }
  for (const StructInfo& st : m.structs) {
    if (!first) s += "\n";
    first = false;
    s += print_struct(st);
  }
  for (const ClassInfo& c : m.classes) {
    if (!first) s += "\n";
    first = false;
    s += print_class(c);
  }
  for (const Function& fn : m.functions) {
    if (!first) s += "\n";
    first = false;
    s += print_function(fn);
  }
  return s;
}

}  // namespace kit
