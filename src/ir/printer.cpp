#include "ir/printer.h"

#include <bit>
#include <format>

#include "ir/string_literal.h"

namespace kit {

std::string name_sig_params(std::string_view sig, std::span<const TypeParam> scope) {
  std::string out;
  for (std::size_t i = 0; i < sig.size(); ++i) {
    if (sig[i] != '#' || i + 1 >= sig.size() || sig[i + 1] < '0' || sig[i + 1] > '9') {
      out += sig[i];
      continue;
    }
    std::size_t end = i + 1;
    std::size_t k = 0;
    while (end < sig.size() && sig[end] >= '0' && sig[end] <= '9') k = k * 10 + static_cast<std::size_t>(sig[end++] - '0');
    out += k < scope.size() ? "#" + scope[k].name : std::string(sig.substr(i, end - i));
    i = end - 1;
  }
  return out;
}

namespace {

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
std::string type_args_text(const Function& fn, const std::vector<Type>& args) {
  if (args.empty()) return {};
  std::string s = "<";
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (i) s += ", ";
    s += name_sig_params(element_spelling(args[i]), fn.type_params);
  }
  return s + ">";
}

std::string member_name(const Function& fn, int64_t imm) {
  if (imm < 0 || static_cast<std::size_t>(imm) >= fn.members.size()) return std::format("?member{}", imm);
  const MemberRef& mr = fn.members[static_cast<std::size_t>(imm)];
  std::string cls = mr.cls + type_args_text(fn, mr.type_args);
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
      if (in.op != Op::ConstNull && in.op != Op::Default && in.op != Op::OptNone) s += " " + const_or_imm(info.result);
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
      s += " " + ci.callee + type_args_text(fn, ci.type_args) + (ci.method.empty() ? "" : "::" + ci.method) +
           ci.sig + "(";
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
      if (in.op == Op::ConstObj) s += ", " + std::to_string(in.a);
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
        s += name_sig_params(to_string(fn.type_ops[static_cast<std::size_t>(in.imm)]), fn.type_params);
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
  return s + error_edges_text(fn, in);
}

std::string error_edges_text(const Function& fn, const Instr& in) {
  if (!is_try_call(in.op) || in.imm < 0 || static_cast<std::size_t>(in.imm) >= fn.calls.size()) return {};
  const CallInfo& ci = fn.calls[static_cast<std::size_t>(in.imm)];
  return " -> " + block_name(fn, ci.ok_block) + ", err(" + reg_name(fn, ci.err_reg) + ") -> " +
         block_name(fn, ci.err_block);
}

}  // namespace kit
