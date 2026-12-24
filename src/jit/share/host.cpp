// The boundary with a JIT written in Kit (jit/core): the bodies it is given and the code it hands
// back. Both are little-endian byte strings; jit/core/src/Input.kit and Output.kit are the other side.

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "jit/share/analysis.h"
#include "jit/share/jit_internal.h"
#include "jit/share/layout_offsets.h"
#include "jit/share/reads.h"

namespace kit {

namespace {

struct Writer {
  std::vector<uint8_t> out;
  void u8(uint8_t v) { out.push_back(v); }
  void u32(uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (i * 8)));
  }
  void i64(int64_t v) {
    u32(static_cast<uint32_t>(v));
    u32(static_cast<uint32_t>(static_cast<uint64_t>(v) >> 32));
  }
};

struct Reader {
  std::span<const uint8_t> in;
  bool failed = false;
  std::span<const uint8_t> bytes(std::size_t n) {
    if (n > in.size()) {
      failed = true;
      return {};
    }
    auto result = in.first(n);
    in = in.subspan(n);
    return result;
  }
  uint8_t u8() {
    auto b = bytes(1);
    return b.empty() ? 0 : b[0];
  }
  uint32_t u32() {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= uint32_t{u8()} << (i * 8);
    return v;
  }
};

// The flags of a described instruction (jit/core/src/Input.kit).
enum : uint8_t { kDescImmB = 1, kDescNonNull = 2, kDescInBounds = 4, kDescCheckLoad = 8, kDescPointer = 16 };

// How `is.type` tells whether an object is of its type (jit/core/src/Input.kit).
enum : uint32_t { kTestAny, kTestSingleton, kTestHeader, kTestSupertype, kTestInterface };

// Which body a call runs (Selector in jit/core/src/Input.kit): the one named, the one in the closure, the
// receiver's by (method, type arguments), by the slot's color or by searching its interfaces; or no call at
// all, but the load or store of the field behind a trait accessor; or none that resolves, which raises.
enum : uint32_t {
  kSelectDirect, kSelectClosure, kSelectGeneric, kSelectColor, kSelectSearch, kSelectAccessor, kSelectUnresolved,
  kSelectExact
};

// What a `closure.new` does (ClosureKind in jit/core/src/Input.kit).
enum : uint32_t { kClosureMake, kClosureSingleton, kClosureUnresolved };

// Where a load, store or length instruction finds things: `offset` is the field's or the first element's,
// `len_off` the count's. For `is.type` and `cast` they are the kind of test and, of a singleton, its class.
// For an allocation `offset` is the object's size (`new`) or what precedes the elements (`new.inline`, whose
// `len_off` is the count's); for a global it is the global's index, and for `const.obj` / `const.entries` the
// class's.
struct Access {
  uint32_t offset = 0;
  uint32_t len_off = 0;
  bool check_load = false;
};

Access access_of(const Vm& vm, const FnBody& b, const Instr& in) {
  Access a;
  const Family family = op_family(in.op);
  if (family == Family::FieldLoad || family == Family::FieldStore || in.op == Op::RefField) {
    a.offset = b.member_offset.at(static_cast<std::size_t>(in.imm));
  } else if (in.op == Op::FieldArrayLoad || in.op == Op::FieldArrayStore || in.op == Op::FieldArrayLen) {
    const MethodTable* mt = b.reg_mt.at(in.a);
    a.offset = static_cast<uint32_t>(mt->base_size);
    a.len_off = mt->inline_len_off;
  } else if (family == Family::ArrayLoad || family == Family::ArrayStore || in.op == Op::ArrayLen ||
             in.op == Op::RefElem || in.op == Op::RefView) {
    a.offset = kArrayDataOffset;
    a.len_off = kOffArrayLength;
  } else if (in.op == Op::StringLen) {
    a.len_off = vm.types().string_mt()->inline_len_off;
  }
  if ((family == Family::FieldLoad || family == Family::ArrayLoad || family == Family::RefLoad) &&
      storage_kind(in) == TypeKind::Ref) {
    // Storage starts zeroed: a load into a non-null register checks what it read.
    const Type type = b.reg_types.empty() ? b.fn->regs[in.dst].type : b.reg_types[in.dst];
    a.check_load = type.is_ref() && !type.is_nullable();
  }
  if (in.op == Op::ClosureCap) {
    a.offset = static_cast<uint32_t>(kClosureDataOffset) +
               static_cast<uint32_t>(b.capture_slot.at(static_cast<std::size_t>(in.imm))) * 8;
  }
  if (in.op == Op::IsType || in.op == Op::Cast) {
    const MethodTable* target = b.type_op_mt.at(static_cast<std::size_t>(in.imm));
    const bool cls = target->kind == ObjectKind::Class && !target->is_interface && target->class_index != kNoClass;
    if (target->is_any) {
      a.offset = kTestAny;
    } else if (cls && vm.module().classes[target->class_index].is_singleton()) {
      a.offset = kTestSingleton;
      a.len_off = target->class_index;
    } else if (target->kind == ObjectKind::Closure ||
               (target->kind == ObjectKind::Array && target->has_no_instances)) {
      a.offset = kTestSupertype;  // closures and read-only views are matched by their direct subtypes
    } else {
      a.offset = target->is_interface ? kTestInterface : kTestHeader;
    }
  }
  if (in.op == Op::New) {
    a.offset = static_cast<uint32_t>(align8(b.member_mt.at(static_cast<std::size_t>(in.imm))->base_size));
  } else if (in.op == Op::NewInline) {
    const MethodTable* mt = b.reg_mt.at(in.dst);
    a.offset = static_cast<uint32_t>(mt->base_size);
    a.len_off = mt->inline_len_off;
  } else if (family == Family::GlobalLoad || family == Family::GlobalStore) {
    a.offset = b.global_index.at(static_cast<std::size_t>(in.imm));
    if (family == Family::GlobalLoad && storage_kind(in) == TypeKind::Ref) {
      const Type type = b.reg_types.empty() ? b.fn->regs[in.dst].type : b.reg_types[in.dst];
      a.check_load = type.is_ref() && !type.is_nullable();
    }
  } else if (in.op == Op::ConstObj || in.op == Op::ConstEntries) {
    a.offset = b.fn->members.at(static_cast<std::size_t>(in.imm)).class_index;
    a.len_off = vm.module().classes[a.offset].immortal_count > 1;
  }
  return a;
}

}  // namespace

namespace {

// The description starts with the layout (Layout in jit/core/src/Input.kit).
void write_layout(Writer& w, bool stressed) {
  w.u32(kFrameSize);
  w.u32(kOffTaskFrameEnd);
  w.u32(kOffCtxSlotsEnd);
  w.u32(off_ctx_helper(Helper::Raise));
  w.u32(kRaiseOverflow);
  w.u32(kRaiseNull);
  w.u32(kRaiseDivZero);
  w.u32(kRaiseBounds);
  w.u32(kRaiseUninitialized);
  w.u32(kOffTaskFrameTop);
  w.u32(kOffFrameBody);
  w.u32(kOffFrameRegs);
  w.u32(kOffCtxOldBegin);
  w.u32(kOffCtxOldSpan);
  w.u32(kOffCtxCards);
  w.u32(kCardShift);
  w.u32(kOffCtxMtBase);
  w.u32(kOffMtSupertypeOff);
  w.u32(kOffMtItablesOff);
  w.u32(kOffMtItablesCount);
  w.u32(kOffIdIfaceOff);
  w.u32(kOffIdSize);
  w.u32(kRaiseCast);
  w.u32(kOffFrameSite);
  w.u32(kOffCtxTierCalls);
  w.u32(off_calls_counter(0));
  w.u32(off_ctx_helper(Helper::Hot));
  w.u32(kOffCtxTierLoops);
  w.u32(off_loops_counter(0));
  w.u32(kOffMtGvmCount);
  w.u32(kOffMtGvmIds);
  w.u32(kOffMtDispatchIdsOff);
  w.u32(kOffIdBodyIdsOff);
  w.u32(off_ctx_helper(Helper::Dispatch));
  w.u32(kRaisePending);
  w.u32(kOffClosureBodyId);
  w.u32(kOffCtxBodies);
  w.u32(kOffFramePool);
  w.u32(static_cast<uint32_t>(offsetof(FrameBody, entry_frame)));  // of tier 0, the first
  w.u32(static_cast<uint32_t>(offsetof(FrameBody, entry_pool)));
  // Allocation and globals (HeapLayout). Under stress every allocation goes through the runtime.
  w.u32(stressed);
  w.u32(kOffCtxAlloc);
  w.u32(kOffAllocTop);
  w.u32(kOffAllocLimit);
  w.u32(kOffAllocObjects);
  w.u32(kOffArrayLength);
  w.u32(kArrayDataOffset);
  w.u32(kOffClosureBodyId);
  w.u32(kOffClosureNumCaps);
  w.u32(kClosureDataOffset);
  w.u32(off_ctx_helper(Helper::New));
  w.u32(off_ctx_helper(Helper::NewArray));
  w.u32(off_ctx_helper(Helper::NewInline));
  w.u32(off_ctx_helper(Helper::NewClosure));
  w.u32(kRaiseNegLen);
  w.u32(kRaiseOom);
  w.u32(kOffCtxGlobals);
  w.u32(kOffCtxGlobalReady);
  w.u32(kOffCtxImmortalReady);
  w.u32(off_ctx_helper(Helper::Global));
  w.u32(off_ctx_helper(Helper::ImmortalInit));
  // The other calls to the runtime (HelperLayout).
  w.u32(kRaiseTrap);
  w.u32(off_ctx_helper(Helper::Print));
  w.u32(off_ctx_helper(Helper::Fmod));
  w.u32(off_ctx_helper(Helper::F64ToI32));
  w.u32(off_ctx_helper(Helper::F64ToI64));
  w.u32(off_ctx_helper(Helper::F64ToU32));
  w.u32(off_ctx_helper(Helper::F64ToU64));
  w.u32(off_ctx_helper(Helper::EqF64Same));
  w.u32(off_ctx_helper(Helper::HashF64));
  w.u32(off_ctx_helper(Helper::EqStruct));
  w.u32(off_ctx_helper(Helper::HashStruct));
  w.u32(off_ctx_helper(Helper::Throw));
  w.u32(kRaiseNotQuickened);
  w.u32(kRaiseViewBounds);
  w.u32(kRaiseResolveCall);
  w.u32(kRaiseResolveClosure);
}

// The registers that take more than one slot (WideValues in jit/core/src/Wide.kit): the number of words, then for
// each its register, first slot, slots, size, presence byte and payload offset if optional (else -1), kind
// (Struct, Byref or the payload's) and the offsets of the references in it.
void describe_wide(const Vm& vm, Writer& w, const FnBody& b) {
  std::vector<uint32_t> words;
  for (std::size_t r = 0; r < b.wide_offset.size(); ++r) {
    if (b.wide_offset[r] == 0) continue;
    const Type t = b.reg_types[r];
    const uint32_t size = t.is_byref() ? 16 : vm.types().struct_size(t);
    const bool optional = !t.is_byref() && t.is_opt_value();
    const bool primitive = optional && !t.is_struct();
    std::vector<uint32_t> refs;
    if (const ValueLayout* v = t.is_byref() ? nullptr : vm.types().value_layout(t))
      for (const GcRun& run : v->ref_runs)
        for (uint32_t k = 0; k < run.count; ++k) refs.push_back(run.offset + 8 * k);
    words.push_back(static_cast<uint32_t>(r));
    words.push_back(b.wide_offset[r]);
    words.push_back((size + 7) / 8);
    words.push_back(size);
    words.push_back(optional ? vm.types().flag_offset(t) : UINT32_MAX);
    words.push_back(primitive ? size / 2 : UINT32_MAX);  // the presence byte, then the payload at its alignment
    words.push_back(static_cast<uint32_t>(t.is_byref() ? TypeKind::Byref : primitive ? access_kind(t.kind)
                                                                                    : TypeKind::Struct));
    words.push_back(static_cast<uint32_t>(refs.size()));
    words.insert(words.end(), refs.begin(), refs.end());
  }
  w.u32(static_cast<uint32_t>(words.size()));
  for (uint32_t word : words) w.u32(word);
}

// What allocating registers needs: the registers that hold references, then those of them that are never null.
void describe_references(Writer& w, const FnBody& b) {
  std::vector<uint32_t> refs, non_null;
  for (std::size_t r = 0; r < b.fn->regs.size(); ++r) {
    const Type type = b.reg_types.empty() ? b.fn->regs[r].type : b.reg_types[r];
    if (!type.is_ref()) continue;
    refs.push_back(static_cast<uint32_t>(r));
    if (!type.is_nullable()) non_null.push_back(static_cast<uint32_t>(r));
  }
  for (const std::vector<uint32_t>* list : {&refs, &non_null}) {
    w.u32(static_cast<uint32_t>(list->size()));
    for (const uint32_t r : *list) w.u32(r);
  }
}

// What `c` has no other use for: the size of what `ref.elem` and `ref.view` point at.
uint32_t third_operand(const Vm& vm, const FnBody& b, const Instr& in) {
  if (in.op == Op::RefView) return vm.types().struct_size(b.reg_types[in.dst].byref_elem());
  if (in.op != Op::RefElem) return in.c;
  const Type elem = b.reg_types[in.a].element();
  return elem.is_struct() ? vm.types().struct_size(elem) : storage_size(elem);
}

// The C functions that the Kit JIT computes with the processor's own instructions: what it gets in place of a call
// to one is a `BitOp` of its argument (jit/core Ops.kit), whose `offset` is the index here.
constexpr std::string_view kBitOps[] = {"kit_i32_popcount", "kit_i32_leading_zeros", "kit_i32_trailing_zeros",
                                        "kit_i64_popcount", "kit_i64_leading_zeros", "kit_i64_trailing_zeros"};
constexpr uint8_t kDescBitOp = static_cast<uint8_t>(kNumOps);  // after the runtime's opcodes

// The index in kBitOps of what `in` calls, or -1. A declaration with another signature stays a call.
int bit_op(JitImpl& j, const FnBody& b, const Instr& in) {
  if (in.op != Op::Call) return -1;
  const auto call_index = static_cast<std::size_t>(in.imm);
  const FnBody* callee = b.call_target[call_index];
  if (!callee) {
    auto resolved = j.resolve_call(b, call_index);
    if (!resolved) return -1;
    callee = *resolved;
  }
  const Function& f = *callee->fn;
  if (f.binding_kind != BindingKind::C || f.num_params != 1 || b.fn->calls[call_index].args.size() != 1) return -1;
  const auto* found = std::find(std::begin(kBitOps), std::end(kBitOps), f.binding());
  if (found == std::end(kBitOps)) return -1;
  const int index = static_cast<int>(found - std::begin(kBitOps));
  const Type arg = f.params()[0].type;
  return arg.kind == (index < 3 ? TypeKind::I32 : TypeKind::I64) && f.ret.kind == TypeKind::I32 ? index : -1;
}

// What follows a call instruction: the selector and its two operands, then the registers passed.
void describe_call(JitImpl& j, Writer& w, const FnBody& b, const Instr& in) {
  const auto call_index = static_cast<std::size_t>(in.imm);
  const CallInfo& ci = b.fn->calls[call_index];
  uint32_t selector = kSelectSearch, target = ci.slot_index, extra = 0;
  const Op op = plain_call(in.op);  // a `.try` call selects its callee the same way
  if (op == Op::Call) {
    const FnBody* callee = b.call_target[call_index];
    if (!callee) {
      auto resolved = j.resolve_call(b, call_index);
      if (resolved) callee = *resolved;
    }
    selector = callee ? kSelectDirect : kSelectUnresolved;
    target = callee ? callee->id : 0;
    // `equals` and `hashCode` of an optional struct answer for absent values without the struct's own.
    if (!ci.method.empty() && !ci.args.empty()) {
      const Type t = b.reg_types[ci.args[0]];
      if (t.is_struct() && t.is_opt_value()) extra = ci.method == "equals" ? 1 : 2;
    }
  } else if (op == Op::ClosureCall) {
    selector = kSelectClosure;
  } else if (b.call_gvm[call_index] != kNoGvm) {
    selector = kSelectGeneric;
  } else {
    const JitImpl::UniformAccessor* u =
        in.op == Op::CallIface ? j.uniform_accessor(ci.callee_index, ci.slot_index) : nullptr;
    if (u && ci.args.size() == (u->setter ? 2u : 1u)) {
      if (!j.precompiling) ++j.stats.uniform_accessors;
      selector = kSelectAccessor;
      target = u->offset;
      extra = static_cast<uint32_t>(u->kind) | static_cast<uint32_t>(u->trap) << 8;
    } else {
      if (const FnBody* callee = in.op == Op::CallIface ? j.exact_target(b, call_index) : nullptr) {
        if (!j.precompiling) ++j.stats.exact_calls;
        selector = kSelectExact;
        target = callee->id;
      } else if (ci.color != kNoColor) {
        selector = kSelectColor;
        target = ci.color;
      }
    }
  }
  const bool closure = op == Op::ClosureCall;
  w.u32(selector);
  w.u32(target);
  w.u32(extra);
  w.u32(static_cast<uint32_t>(ci.args.size() + closure));
  if (closure) w.u32(in.a);  // a closure is its own first argument
  for (Reg arg : ci.args) w.u32(arg);
  if (is_try_call(in.op)) {  // where it goes on, and where the error goes
    w.u32(ci.ok_block);
    w.u32(ci.err_block);
    w.u32(ci.err_reg);
  }
}

// What follows `switch`: the default block, then each case's value and block, by value.
void describe_switch(Writer& w, const SwitchInfo& sw) {
  std::vector<SwitchCase> sorted = sw.cases;
  std::ranges::sort(sorted, {}, &SwitchCase::value);
  w.u32(sw.default_block);
  w.u32(static_cast<uint32_t>(sorted.size()));
  for (const SwitchCase& c : sorted) {
    w.u32(static_cast<uint32_t>(c.value));
    w.u32(c.target);
  }
}

// What follows `closure.new`: what it does, the closure's size and capture slots, then each captured register
// with where it goes and whether it is a reference.
void describe_closure(JitImpl& j, Writer& w, const FnBody& b, const Instr& in) {
  auto resolved = j.resolve_closure(b, static_cast<std::size_t>(in.imm));
  const FnBody::ClosureSite* site = resolved ? *resolved : nullptr;
  const bool singleton = !site || site->singleton;  // nothing to make
  const CallInfo& ci = b.fn->calls[static_cast<std::size_t>(in.imm)];
  const uint32_t slots = singleton ? 0 : site->body->capture_slots;
  w.u32(!site ? kClosureUnresolved : singleton ? kClosureSingleton : kClosureMake);
  w.u32(static_cast<uint32_t>(align8(closure_size(slots))));
  w.u32(slots);
  const std::size_t n = singleton ? 0 : ci.args.size();
  w.u32(static_cast<uint32_t>(n));
  for (std::size_t i = 0; i < n; ++i) {
    w.u32(ci.args[i]);
    w.u32(static_cast<uint32_t>(kClosureDataOffset) + site->body->capture_slot[i] * 8);
    w.u32(site->body->capture_is_ref[i]);
  }
}

// Per block: the only block that goes to it, if there is one and only, else -1. The entry, loop headers and
// handler blocks have none: code enters them from elsewhere.
std::vector<int32_t> sole_predecessors(const Function& fn, const std::vector<uint8_t>& is_header) {
  constexpr int32_t kNone = -1, kSeveral = -2;
  std::vector<int32_t> pred(fn.blocks.size(), kNone);
  std::vector<BlockId> succ;
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
    block_successors(fn, fn.blocks[bi], succ);
    for (BlockId s : succ) pred[s] = pred[s] == kNone || pred[s] == static_cast<int32_t>(bi) ? static_cast<int32_t>(bi) : kSeveral;
  }
  for (const ExceptionHandler& h : fn.handlers) pred[h.handler_block] = kSeveral;
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi)
    if (bi == 0 || is_header[bi] || pred[bi] == kSeveral) pred[bi] = kNone;
  return pred;
}

}  // namespace

// Appends `b` to a description if it has code.
bool JitImpl::describe_body(std::vector<uint8_t>& out, const FnBody& b) {
  const Function& fn = *b.fn;
  if (fn.is_extern() || fn.blocks.empty()) return false;
  const bool share = shares(b);
  const BodyAnalysis analysis = analyze_body(*this, b, share, false);
  const bool framed = !analysis.leaf_no_frame;
  Writer w;
  const uint32_t id = b.id;
  w.u32(static_cast<uint32_t>(id));
  w.u32(static_cast<uint32_t>(fn.regs.size()));
  w.u32(fn.num_params);
  w.u32(b.frame_slots);
  w.u32(framed);
  w.u32(share);
  w.u32(fn.fallible);
  // Built programs only so far: code that keeps registers for a whole body counts neither calls nor loops.
  const bool optimize = precompiling && options.aot_opt;
  w.u32(optimize);
  w.u32(static_cast<uint32_t>(fn.handlers.size()));
  for (const ExceptionHandler& h : fn.handlers) w.u32(h.handler_block);
  // The registers the prologue zeroes: those read before they are written, and the references.
  w.u32(static_cast<uint32_t>(analysis.zero_regs.size()));
  for (const Reg r : analysis.zero_regs) w.u32(r);
  describe_wide(vm, w, b);
  if (optimize) describe_references(w, b);
  w.u32(static_cast<uint32_t>(fn.blocks.size()));
  const std::vector<uint8_t> is_header = loop_headers(fn);
  const std::vector<int32_t> pred = sole_predecessors(fn, is_header);
  std::vector<int32_t> last_use;
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
    w.u32(is_header[bi]);
    w.u32(static_cast<uint32_t>(pred[bi]));
    const std::size_t n = fn.blocks[bi].instrs.size();
    w.u32(static_cast<uint32_t>(n));
    compute_block_uses(fn, analysis.live_out[bi], nullptr, b.block_start[bi], n, last_use);
    for (std::size_t i = 0; i < n; ++i) {
      const Instr& in = b.block_start[bi][i];
      const OpInfo& info = op_info(in);
      if (const int bits = bit_op(*this, b, in); bits >= 0) {
        const Reg arg = fn.calls[static_cast<std::size_t>(in.imm)].args[0];
        w.u8(kDescBitOp);
        w.u8(static_cast<uint8_t>(Family::None));
        w.u8(static_cast<uint8_t>(TypeKind::I32));
        w.u8(0);  // flags
        w.u32(in.dst);
        w.u32(arg);
        w.u32(kNoReg);  // b
        w.u32(kNoReg);  // c
        w.i64(0);
        w.u32(static_cast<uint32_t>(bits));
        w.u32(0);
        w.u32(static_cast<uint32_t>(last_use[i]));
        if (optimize) {
          w.u32(1);
          w.u32(arg);
        }
        continue;
      }
      w.u8(static_cast<uint8_t>(in.op));
      w.u8(static_cast<uint8_t>(info.family));
      w.u8(static_cast<uint8_t>(info.type));
      const Access access = access_of(vm, b, in);
      w.u8(static_cast<uint8_t>((in.imm_b() ? kDescImmB : 0) | ((in.flags & kNonNull) ? kDescNonNull : 0) |
                                ((in.flags & kInBounds) ? kDescInBounds : 0) |
                                (access.check_load ? kDescCheckLoad : 0) |
                                (in.op == Op::RefField && b.reg_types[in.a].is_ptr() ? kDescPointer : 0)));
      w.u32(in.dst);
      w.u32(in.a);
      w.u32(in.b);
      w.u32(third_operand(vm, b, in));
      // What `imm` has no other use for: the element shift of `new.inline`, and whether a global or an
      // immortal class still needs its initializer run.
      const Family family = op_family(in.op);
      if (in.op == Op::NewInline)
        w.i64(std::countr_zero(b.reg_mt.at(in.dst)->component_size));
      else if (family == Family::GlobalLoad || family == Family::GlobalStore || in.op == Op::ConstObj ||
               in.op == Op::ConstEntries)
        w.i64(needs_init_check(*this, b, in));
      else
        w.i64(fn.const_value(in));
      w.u32(access.offset);
      w.u32(access.len_off);
      w.u32(static_cast<uint32_t>(last_use[i]));
      const Op plain = plain_call(in.op);
      if (plain == Op::Call || plain == Op::CallIface || plain == Op::ClosureCall || plain == Op::EqVirt ||
          plain == Op::HashVirt) {
        describe_call(*this, w, b, in);
      } else if (in.op == Op::Switch) {
        describe_switch(w, fn.switches[static_cast<std::size_t>(in.imm)]);
      } else if (in.op == Op::ClosureNew) {
        describe_closure(*this, w, b, in);
      }
      if (optimize) {  // what it reads, for register allocation
        std::vector<Reg> reads;
        for_each_read(fn, in, [&](Reg r) { reads.push_back(r); });
        w.u32(static_cast<uint32_t>(reads.size()));
        for (const Reg r : reads) w.u32(r);
      }
    }
  }
  out.insert(out.end(), w.out.begin(), w.out.end());
  return true;
}

std::vector<uint8_t> JitImpl::describe_bodies() {
  const std::vector<uint8_t> scanned = vm.load_reachable();
  precompiling = true;
  Writer w;
  write_layout(w, false);  // precompiled code is not loaded under stress
  for (std::size_t id = 0; id < scanned.size(); ++id)
    if (scanned[id]) describe_body(w.out, *vm.bodies_[id]);
  precompiling = false;
  return std::move(w.out);
}

std::vector<uint8_t> JitImpl::describe_one(const FnBody& b) {
  Writer w;
  write_layout(w, vm.heap().stress());
  if (!describe_body(w.out, b)) return {};
  return std::move(w.out);
}

std::expected<std::unordered_map<uint32_t, Replacement>, std::string> read_replacements(std::span<const uint8_t> bytes) {
  Reader r{bytes};
  std::unordered_map<uint32_t, Replacement> result;
  const uint32_t count = r.u32();
  for (uint32_t i = 0; i < count && !r.failed; ++i) {
    const uint32_t id = r.u32();
    Replacement made;
    CodeBlock& block = made.block;
    const auto code = r.bytes(r.u32());
    block.code.assign(code.begin(), code.end());
    const uint32_t refs = r.u32();
    for (uint32_t k = 0; k < refs && !r.failed; ++k) {
      TableRef ref{};
      ref.offset = r.u32();
      ref.kind = static_cast<ValueKind>(r.u8());
      ref.a = r.u32();
      ref.b = r.u32();
      block.refs.push_back(ref);
    }
    const uint32_t slots = r.u32();
    for (uint32_t k = 0; k < slots && !r.failed; ++k) {
      PoolSlot slot{};
      slot.kind = static_cast<ValueKind>(r.u8());
      slot.a = r.u32();
      slot.b = r.u32();
      made.slots.push_back(slot);
    }
    const uint32_t handlers = r.u32();
    for (uint32_t k = 0; k < handlers && !r.failed; ++k) block.handlers.push_back(r.u32());
    made.extra_slots = r.u32();
    const uint32_t extra_refs = r.u32();
    for (uint32_t k = 0; k < extra_refs && !r.failed; ++k) made.ref_slots.push_back(r.u32());
    // Shared code runs for several bodies: it reads what is of one of them from its pool.
    if (!made.slots.empty() && !block.refs.empty())
      return std::unexpected("shared replacement code with an address of its body");
    result.emplace(id, std::move(made));
  }
  if (r.failed || !r.in.empty() || result.size() != count) return std::unexpected("malformed replacement code");
  return result;
}

}  // namespace kit
