#include "jit/inliner.h"
#include "ir/successors.h"

#include <string>
#include <utility>

#include "jit/share/reads.h"

namespace kit {
namespace {

std::size_t instr_count(const Function& fn) {
  std::size_t n = 0;
  for (const Block& b : fn.blocks) n += b.instrs.size();
  return n;
}

// What a callee's side tables and registers move by in the merged function.
struct Offsets {
  uint32_t reg = 0, call = 0, member = 0, global = 0, type_op = 0, str = 0, constant = 0, sw = 0, block = 0;
};

// `in` of the callee as it reads in the merged function (not for `ret`).
Instr relocate(Instr in, const Offsets& o) {
  auto r = [&](uint16_t x) -> uint16_t { return x == kNoReg ? x : static_cast<uint16_t>(x + o.reg); };
  auto imm = [&](uint32_t by) { in.imm += static_cast<int32_t>(by); };
  if (in.dst != kNoReg) in.dst = r(in.dst);
  switch (op_info(in).shape) {
    case Shape::Const:
      if (uses_const_pool(in)) imm(o.constant);
      break;
    case Shape::ConstStr:
    case Shape::Trap: imm(o.str); break;
    case Shape::New: imm(o.member); break;
    case Shape::GlobalLoad: imm(o.global); break;
    case Shape::Jmp: in.b = static_cast<uint16_t>(in.b + o.block); break;
    case Shape::Mov:
    case Shape::Unary:
    case Shape::Effect: in.a = r(in.a); break;
    case Shape::RefStore: break;  // only in bodies with byrefs, which are never merged
    case Shape::TypeOp:
      in.a = r(in.a);
      imm(o.type_op);
      break;
    case Shape::Br:
      in.a = r(in.a);
      in.b = static_cast<uint16_t>(in.b + o.block);
      in.c = static_cast<uint16_t>(in.c + o.block);
      break;
    case Shape::Switch:
      in.a = r(in.a);
      imm(o.sw);
      break;
    case Shape::FieldLoad:
      in.a = r(in.a);
      imm(o.member);
      break;
    case Shape::GlobalStore:
      in.a = r(in.a);
      imm(o.global);
      break;
    case Shape::Binary:
      in.a = r(in.a);
      if (in.imm_b()) {
        if (uses_const_pool(in)) imm(o.constant);
      } else {
        in.b = r(in.b);
      }
      break;
    case Shape::Store:
      in.a = r(in.a);
      if (in.imm_b()) {
        if (uses_const_pool(in)) imm(o.constant);
      } else {
        in.b = r(in.b);
      }
      in.c = r(in.c);
      break;
    case Shape::FieldStore:
      in.a = r(in.a);
      in.c = r(in.c);
      imm(o.member);
      break;
    case Shape::Call:
    case Shape::ClosureNew: imm(o.call); break;
    case Shape::ClosureCall:
      in.a = r(in.a);
      imm(o.call);
      break;
    case Shape::ClosureCap: break;  // not inlined
    case Shape::Ret: in.a = r(in.a); break;  // `throw`: the caller rewrites `ret` and `ret.err` itself
  }
  return in;
}

// The registers of the quickened callee `code_body` that some path reads before
// writing them. A fresh activation has them zero (docs/internals/ir.md,
// "Definite assignment"), so an inlined copy must clear them.
std::vector<Reg> read_before_write(const Function& fn, const FnBody& code_body) {
  const std::size_t nblocks = fn.blocks.size(), nregs = fn.regs.size();
  auto code = [&](std::size_t bi) {
    return std::span<const Instr>(code_body.block_start[bi], fn.blocks[bi].instrs.size());
  };
  using Bits = std::vector<bool>;
  std::vector<Bits> def_in(nblocks, Bits(nregs, true));  // true: not reached yet
  def_in[0].assign(nregs, false);
  for (std::size_t r = 0; r < fn.num_params; ++r) def_in[0][r] = true;
  auto out_of = [&](std::size_t bi) {
    Bits cur = def_in[bi];
    for (const Instr& in : code(bi))
      if (in.dst != kNoReg && !is_try_call(in.op)) cur[in.dst] = true;
    return cur;
  };
  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t bi = 0; bi < nblocks; ++bi) {
      const Bits cur = out_of(bi);
      const Instr& t = code(bi).back();
      // The entry block also follows the function's start, where only the parameters are written.
      // `def`: what a fallible call writes on the edge taken.
      auto flow = [&](std::size_t to, Reg def) {
        if (to == 0) return;
        for (std::size_t r = 0; r < nregs; ++r) {
          if (def_in[to][r] && !cur[r] && r != def) {
            def_in[to][r] = false;
            changed = true;
          }
        }
      };
      for_each_successor(fn, t, flow);
    }
  }
  std::vector<bool> need(nregs, false);
  for (std::size_t bi = 0; bi < nblocks; ++bi) {
    Bits cur = def_in[bi];
    for (const Instr& in : code(bi)) {
      for_each_read(fn, in, [&](Reg r) {
        if (!cur[r]) need[r] = true;
      });
      if (in.dst != kNoReg) cur[in.dst] = true;
    }
  }
  std::vector<Reg> out;
  for (std::size_t r = fn.num_params; r < nregs; ++r)
    if (need[r]) out.push_back(static_cast<Reg>(r));
  return out;
}

}  // namespace

std::optional<Inlined> inline_calls(const FnBody& b, const InlineOptions& options, const InlineResolver& resolver) {
  const Function& fn = *b.fn;
  // Struct and byref registers have their own storage and may be address-taken:
  // bodies that have them stay as they are.
  // Handlers cover block ranges, which merged blocks (appended at the end) would fall out of: a body with
  // handlers is not merged into, nor is one merged into another.
  if (fn.is_extern() || fn.blocks.empty() || b.has_wide() || !fn.handlers.empty())
    return std::nullopt;

  // Which calls: direct, resolvable, small, not recursive, no captures.
  std::size_t budget = options.max_total_instrs;
  std::size_t regs = fn.regs.size();
  const Function& origin_fn = b.origin ? *b.origin->fn : fn;  // a view's own calls of it are recursion too
  auto pick = [&](const Instr& in) -> const FnBody* {
    const Op kind = plain_call(in.op);
    if (kind != Op::Call && kind != Op::CallIface) return nullptr;
    const auto index = static_cast<std::size_t>(in.imm);
    const CallInfo& ci = fn.calls[index];
    const FnBody* cb = nullptr;
    if (kind == Op::Call) {
      if (!ci.method.empty() || !resolver.call) return nullptr;
      cb = b.call_target[index];
      if (!cb) cb = resolver.call(resolver.context, b, index);
    } else if (resolver.exact && index < b.call_gvm.size() && b.call_gvm[index] == kNoGvm) {
      // Only a receiver the SSA view proved to be a fresh or immortal object: the call cannot trap on null.
      const auto exact = b.exact_receiver.find(static_cast<uint32_t>(index));
      if (exact == b.exact_receiver.end() || ci.args.empty()) return nullptr;
      cb = resolver.exact(resolver.context, b, index, exact->second);
    }
    if (!cb || cb->fn == b.fn || cb->fn == &origin_fn || cb->origin) return nullptr;
    const Function& cf = *cb->fn;
    if (cf.is_extern() || !cf.captures.empty() || cf.blocks.empty() || cb->has_wide() ||
        !cf.handlers.empty())
      return nullptr;
    if (cf.fallible != is_try_call(in.op)) return nullptr;
    const std::size_t n = instr_count(cf);
    const std::size_t reg_limit = std::min<std::size_t>(options.max_regs, kMaxRegs);
    if (n > options.max_callee_instrs || n > budget || regs + cf.regs.size() > reg_limit) return nullptr;
    budget -= n;
    regs += cf.regs.size();
    return cb;
  };

  auto view = std::make_unique<FnBody>();
  auto nf = std::make_unique<Function>(fn);
  Inlined out;
  out.where.resize(fn.blocks.size());
  std::vector<int32_t> block_scope(fn.blocks.size(), -1);
  bool any = false;
  // A view of an earlier round keeps the scopes of what it inlined; the blocks this round adds to a block that is
  // in one (the rest of it after an inlined call) stay in it.
  const bool nested = !b.scopes.empty();
  if (nested) {
    view->scopes = b.scopes;
    for (std::size_t i = 0; i < block_scope.size() && i < b.block_scope.size(); ++i) block_scope[i] = b.block_scope[i];
  }

  // The merged body's side tables start as the origin's.
  view->fn_index = b.fn_index;
  view->inst = b.inst;
  // SSA, register coloring and the GC map must agree on the concrete types.
  for (std::size_t i = 0; i < nf->regs.size(); ++i) nf->regs[i].type = b.reg_types[i];
  view->owned_strings = *b.strings;
  view->reg_mt = b.reg_mt;
  view->reg_types = b.reg_types;
  view->capture_is_ref = b.capture_is_ref;
  view->capture_slot = b.capture_slot;
  view->capture_slots = b.capture_slots;
  view->member_mt = b.member_mt;
  view->member_offset = b.member_offset;
  view->global_index = b.global_index;
  view->call_iface_mt = b.call_iface_mt;
  view->call_gvm = b.call_gvm;
  view->call_target = b.call_target;
  view->exact_receiver = b.exact_receiver;
  view->type_op_mt = b.type_op_mt;

  // Instructions keep their source positions: the callee's files follow the caller's.
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
    // Use the VM's quickened instructions on both sides of the call. The open
    // declaration still contains .t accesses and unspecialized equality calls.
    const std::span<const Instr> src(b.block_start[bi], fn.blocks[bi].instrs.size());
    const std::string label = fn.blocks[bi].label;
    uint32_t cur = static_cast<uint32_t>(bi);
    Block code;  // what cur holds so far
    out.where[bi].reserve(src.size());
    for (std::size_t ii = 0; ii < src.size(); ++ii) {
      const Instr& in = src[ii];
      const SourceMark at = fn.blocks[bi].position(ii);
      out.where[bi].push_back({cur, static_cast<uint32_t>(code.instrs.size())});
      const FnBody* cb = pick(in);
      if (!cb) {
        code.append(in, at);
        continue;
      }
      any = true;
      const Function& cf = *cb->fn;
      const CallInfo ci = fn.calls[static_cast<std::size_t>(in.imm)];
      // A fallible call ends its block: the callee's returns go straight to its two successors,
      // so there is no tail block and nothing left to test.
      const bool fallible = is_try_call(in.op);
      Offsets o;
      o.reg = static_cast<uint32_t>(nf->regs.size());
      o.call = static_cast<uint32_t>(nf->calls.size());
      o.member = static_cast<uint32_t>(nf->members.size());
      o.global = static_cast<uint32_t>(nf->globals.size());
      o.type_op = static_cast<uint32_t>(nf->type_ops.size());
      o.str = static_cast<uint32_t>(nf->strings.size());
      o.constant = static_cast<uint32_t>(nf->consts.size());
      o.sw = static_cast<uint32_t>(nf->switches.size());
      o.block = static_cast<uint32_t>(nf->blocks.size());
      if (static_cast<std::size_t>(o.block) + cf.blocks.size() + 1 > kMaxBlocks) return std::nullopt;
      const uint32_t tail = o.block + static_cast<uint32_t>(cf.blocks.size());

      for (std::size_t i = 0; i < cf.regs.size(); ++i)
        nf->regs.push_back({cf.name + "." + cf.regs[i].name, cb->reg_types[i]});
      for (CallInfo c : cf.calls) {
        // Nested calls and closures resolve lazily against the merged caller.
        // Close their arguments in the callee's scope before it disappears.
        for (Type& t : c.type_args) {
          auto closed = t.subst(cb->inst);
          if (!closed) return std::nullopt;
          t = *closed;
        }
        for (Reg& a : c.args) a = static_cast<Reg>(a + o.reg);
        if (c.err_reg != kNoReg) {
          c.err_reg = static_cast<Reg>(c.err_reg + o.reg);
          c.ok_block = static_cast<BlockId>(c.ok_block + o.block);
          c.err_block = static_cast<BlockId>(c.err_block + o.block);
        }
        nf->calls.push_back(std::move(c));
      }
      for (MemberRef m : cf.members) {
        for (Type& t : m.type_args) {
          auto closed = t.subst(cb->inst);
          if (!closed) return std::nullopt;
          t = *closed;
        }
        nf->members.push_back(std::move(m));
      }
      nf->globals.insert(nf->globals.end(), cf.globals.begin(), cf.globals.end());
      for (Type t : cf.type_ops) {
        auto closed = t.subst(cb->inst);
        if (!closed) return std::nullopt;
        nf->type_ops.push_back(*closed);
      }
      nf->strings.insert(nf->strings.end(), cf.strings.begin(), cf.strings.end());
      nf->consts.insert(nf->consts.end(), cf.consts.begin(), cf.consts.end());
      for (SwitchInfo sw : cf.switches) {
        sw.default_block = static_cast<BlockId>(sw.default_block + o.block);
        for (SwitchCase& c : sw.cases) c.target = static_cast<BlockId>(c.target + o.block);
        nf->switches.push_back(std::move(sw));
      }
      view->owned_strings.insert(view->owned_strings.end(), cb->strings->begin(), cb->strings->end());
      view->reg_mt.insert(view->reg_mt.end(), cb->reg_mt.begin(), cb->reg_mt.end());
      view->reg_types.insert(view->reg_types.end(), cb->reg_types.begin(), cb->reg_types.end());
      view->member_mt.insert(view->member_mt.end(), cb->member_mt.begin(), cb->member_mt.end());
      view->member_offset.insert(view->member_offset.end(), cb->member_offset.begin(), cb->member_offset.end());
      view->global_index.insert(view->global_index.end(), cb->global_index.begin(), cb->global_index.end());
      view->call_iface_mt.insert(view->call_iface_mt.end(), cb->call_iface_mt.begin(), cb->call_iface_mt.end());
      view->call_gvm.insert(view->call_gvm.end(), cb->call_gvm.begin(), cb->call_gvm.end());
      view->call_target.insert(view->call_target.end(), cb->call_target.begin(), cb->call_target.end());
      view->type_op_mt.insert(view->type_op_mt.end(), cb->type_op_mt.begin(), cb->type_op_mt.end());

      // The arguments become the callee's parameters, then control enters its entry block.
      for (std::size_t k = 0; k < ci.args.size(); ++k) {
        Instr mv;
        mv.op = Op::Mov;
        mv.dst = static_cast<Reg>(o.reg + k);
        mv.a = ci.args[k];
        code.append(mv, at);
      }
      for (Reg r : read_before_write(cf, *cb)) {
        Instr zero;
        zero.op = Op::Default;
        zero.dst = static_cast<Reg>(o.reg + r);
        code.append(zero, at);
      }
      Instr enter;
      enter.op = Op::Jmp;
      enter.b = static_cast<uint16_t>(o.block);
      code.append(enter, at);
      nf->blocks[cur].instrs = std::move(code.instrs);
      nf->blocks[cur].marks = std::move(code.marks);
      code = {};

      // The callee's blocks, then the rest of the caller's block.
      const uint32_t end = fallible ? tail : tail + 1;
      block_scope.resize(end, -1);
      const int32_t scope = static_cast<int32_t>(view->scopes.size());
      view->scopes.push_back({&cf, label, at, block_scope[cur]});
      const auto files = static_cast<uint16_t>(nf->sources.size());
      nf->sources.insert(nf->sources.end(), cf.sources.begin(), cf.sources.end());
      nf->blocks.resize(end);
      for (std::size_t j = 0; j < cf.blocks.size(); ++j) {
        Block& blk = nf->blocks[o.block + j];
        blk.label = cf.blocks[j].label;
        block_scope[o.block + j] = scope;
        const std::span<const Instr> callee_code(cb->block_start[j], cf.blocks[j].instrs.size());
        for (std::size_t ci_i = 0; ci_i < callee_code.size(); ++ci_i) {
          const Instr& ci_in = callee_code[ci_i];
          SourceMark there = cf.blocks[j].position(ci_i);
          if (there.line != 0) there.file = static_cast<uint16_t>(there.file + files);
          if (ci_in.op != Op::Ret && ci_in.op != Op::RetErr) {
            blk.append(relocate(ci_in, o), there);
            continue;
          }
          const bool error = ci_in.op == Op::RetErr;
          const Reg to = error ? ci.err_reg : in.dst;
          if (to != kNoReg && ci_in.a != kNoReg) {
            Instr mv;
            mv.op = Op::Mov;
            mv.dst = to;
            mv.a = static_cast<uint16_t>(ci_in.a + o.reg);
            blk.append(mv, there);
          }
          Instr jmp;
          jmp.op = Op::Jmp;
          jmp.b = static_cast<uint16_t>(!fallible ? tail : error ? ci.err_block : ci.ok_block);
          blk.append(jmp, there);
        }
      }
      if (fallible) break;  // the call was the block's terminator
      nf->blocks[tail].label = label;
      block_scope[tail] = block_scope[cur];
      cur = tail;
    }
    // (After an inlined fallible call the block is complete.)
    if (!code.instrs.empty()) {
      nf->blocks[cur].instrs = std::move(code.instrs);
      nf->blocks[cur].marks = std::move(code.marks);
    }
  }
  if (!any) return std::nullopt;

  view->closure_sites.resize(nf->calls.size());
  view->frame_slots = static_cast<uint32_t>(nf->regs.size());
  view->ref_map.words.assign((nf->regs.size() + 63) / 64, 0);
  for (std::size_t i = 0; i < nf->regs.size(); ++i)
    if (nf->regs[i].type.is_ref()) view->ref_map.words[i / 64] |= uint64_t{1} << (i % 64);
  for (const Block& blk : nf->blocks) view->block_start.push_back(blk.instrs.data());
  view->has_loops = has_cycle(*nf);
  view->fn = nf.get();
  view->owned_fn = std::move(nf);
  view->strings = &view->owned_strings;
  view->block_scope = std::move(block_scope);
  view->origin = b.origin ? b.origin : &b;  // always the body the tiers belong to, not an earlier view
  view->id = b.id;
  out.view = std::move(view);
  return out;
}

}  // namespace kit
