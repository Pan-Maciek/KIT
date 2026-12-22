#pragma once

// IR -> x86-64 code generation for one body. The members are defined by the
// files of this directory: registers, frames, calls, arithmetic, branches,
// heap, wide and dispatch (body_compiler.cpp has the driver).

#include "jit/share/platform.h"
KIT_JIT_REQUIRE_ARCH_X64;

#include <asmjit/x86.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <unordered_map>
#include <vector>

#include "ir/op.h"
#include "ir/printer.h"
#include "jit/cpu/x64/abi_x64.h"
#include "jit/precompiled.h"
#include "jit/share/analysis.h"
#include "jit/share/jit_internal.h"
#include "jit/share/layout_offsets.h"
#include "runtime/heap.h"
#include "runtime/object.h"
#include "vm/vm.h"

namespace kit::x64 {

namespace x86 = asmjit::x86;
using Gp = asmjit::x86::Gp;
using Mem = asmjit::x86::Mem;
using asmjit::AlignMode;
using asmjit::Imm;
using asmjit::InstId;
using asmjit::Label;

class BodyCompiler {
 public:
  BodyCompiler(JitImpl& j, const FnBody& b, asmjit::x86::Assembler& a, std::vector<Reloc>& relocs,
               std::vector<Label>& block_labels, int tier, const std::vector<DeoptPoint>* plan,
               std::vector<Label>* resume_labels, std::vector<PoolSlot>* slots);

  // Emits instructions `from`.. of block `bi`; the register cache is as it is.
  void emit_instrs(std::size_t bi, std::size_t from);
  void run();

 private:
  struct Stub {
    Label label;
    uint32_t kind;
    const Instr* in;
  };
  struct CacheEntry {
    Reg ir_reg = kNoReg;
    bool dirty = false;
    int32_t last_use = -1;
    uint32_t age = 0;
    bool pinned = false;  // a loop's register (see Region): never evicted, flushed or cleared inside the loop
  };

  static Mem slot(uint32_t r) { return x86::qword_ptr(kRegs, static_cast<int32_t>(r) * 8); }
  static Mem slot32(uint32_t r) { return x86::dword_ptr(kRegs, static_cast<int32_t>(r) * 8); }
  Mem callee_slot(std::size_t i) const { return x86::qword_ptr(kRegs, (frame_slots_ + static_cast<int32_t>(i)) * 8); }

  // The one place absolute addresses of runtime objects (Instrs, Functions,
  // RefMaps, bodies, MethodTables, string literals) enter the code; a
  // precompiled image would record a fixup here (docs/internals/jit.md).
  // The only way an address outside the code gets into it, so that precompiled
  // code can be relocated.
  //
  // Shared code (`slots_` set) holds only helper addresses: everything else is
  // read from the activation's pool, so instantiations can run the same bytes.
  // Clobbers `dst` only, and leaves the flags alone.
  void emit_runtime_ptr(const Gp& dst, RelocKind kind, uint32_t a = 0, uint32_t b = 0);
  void emit_site(const Gp& dst, const Instr* in);
  void call_helper(Helper h);
  // Precompiled code allocates inline: a GC stress run does not load it.
  bool always_call_allocator() const { return !j_.precompiling && j_.vm.heap().stress(); }

  // dst (64-bit) = the MethodTable of the object in `obj` (not null): mt_base plus the header's low half. Clobbers
  // the flags.
  void load_mt(const Gp& dst, const Gp& obj) {
    a_.mov(dst.r32(), x86::dword_ptr(obj));
    add_mt_base(dst);
  }

  // Turns the arena offset in `reg` (zero-extended) into an address. Clobbers the flags.
  void add_mt_base(const Gp& reg) { a_.add(reg, x86::qword_ptr(kCtx, kOffCtxMtBase)); }

  // GC barrier hooks (memory.md §5): every inline load / store of a ref from /
  // to a heap object goes through these. The load barrier is a no-op; the store
  // barrier marks the card of an old-generation slot, as Heap::store_ref does.
  // It clobbers rdx and the flags, so neither `slot` nor `value` may use rdx.
  void emit_load_barrier(const Gp& holder, const Mem& slot, const Gp& value) {
    (void)holder;
    (void)slot;
    (void)value;
  }
  void emit_store_barrier(const Gp& holder, const Mem& slot, const Gp& value);

  // The portable analyses (jit/share/analysis.h) of this body.
  template <typename F>
  void for_each_read(const Instr& in, F&& f) const {
    kit::for_each_read(fn_, in, static_cast<F&&>(f));
  }
  void successors(const Block& b, std::vector<BlockId>& out) const { kit::block_successors(fn_, b, out); }

  using Bits = RegBits;
  static void bit_set(Bits& b, std::size_t r) { kit::bit_set(b, r); }
  static bool bit_test(const Bits& b, std::size_t r) { return kit::bit_test(b, r); }

  void analyze();
  void compute_block_uses(std::size_t bi, const Instr* code, std::size_t ninstrs);

  // --- loop registers --------------------------------------------------------
  //
  // Tier 2/3 code keeps the hottest integer registers of an innermost loop without calls or
  // allocations (a Region) in machine registers for the whole loop, not just inside a block.
  // They are cache entries marked `pinned`, in the first entries of kCacheRegs. The slot of a
  // pinned register is current at exits and before possible faults (see after_instr),
  // so nothing that reads slots (error messages, deopt, the GC) can see a stale value, and
  // leaving the loop needs no code. Entering it loads them; the loop's back edges jump past
  // those loads (`target`).

  struct Region {
    uint32_t header = 0;
    std::vector<Reg> pins;         // pins[j] lives in kCacheRegs[j]
    std::vector<uint8_t> written;  // whether pins[j] is defined anywhere inside the region
  };

  static bool int_kind(TypeKind k);
  bool region_op_ok(const Instr& in) const;
  void find_regions();
  void enter_region(std::size_t bi);
  void after_instr(const Instr& in);
  bool leaving_region(BlockId to) const;
  void flush_pinned(int r);
  Label region_exit_stub(BlockId to);

  // --- intra-block GP register cache -----------------------------------------

  void cache_reset();
  int find_cache(Reg r) const;
  void kill_reg(Reg r);
  int alloc_slot(Reg pin1, Reg pin2, int32_t min_live);
  Gp get_reg(Reg r, Reg pin1 = kNoReg, Reg pin2 = kNoReg);
  Gp def_reg(Reg dst, int32_t last_use, Reg pin1 = kNoReg, Reg pin2 = kNoReg);
  Gp def_reg_reuse(Reg dst, int32_t last_use, Reg src_a, Reg pin2 = kNoReg);
  void load_gp_no_alloc(const Gp& dst, Reg r);
  void load_gp32_no_alloc(const Gp& dst32, Reg r);
  void flush_all(int32_t min_live);
  void write_back(const RegBits& regs);  // stores those of `regs` the cache has ahead of their slots
  bool can_fallthrough_cache() const;
  void flush_keep_clean(int32_t min_live, std::size_t target_blk);
  void load_f64(const x86::Vec& xmm, Reg r);
  void store_f64(Reg dst, const x86::Vec& xmm);
  Label raise(uint32_t kind, const Instr* in);
  void prologue();
  void load_entry(const Gp& dst);
  int32_t entry_frame_offset() const;
  int32_t entry_pool_offset() const;
  Label deopt_stub(const DeoptPoint& p);

  const DeoptPoint* receiver_bet() const {
    if (recv_bets_.empty()) return nullptr;
    auto it = recv_bets_.find((static_cast<uint64_t>(cur_block_) << 32) | static_cast<uint32_t>(cur_idx_));
    return it == recv_bets_.end() ? nullptr : it->second;
  }

  void count_call();
  void count_loop(uint32_t block);
  void profile_branch(const Instr& in);
  void profile_receiver(std::size_t call_index);
  void call_hot(uint32_t block);
  void load_b_f64(const x86::Vec& dst, const Instr& in);
  void null_check(const Gp& r, const Instr& in);
  void record_site(const Instr& in);
  void call_body_in_rax();
  void emit_call(const Instr& in);
  void emit_uniform_accessor(const Instr& in, const CallInfo& ci, const JitImpl::UniformAccessor& u);
  void pass_arg(Reg r, std::size_t i);
  void take_result(const Instr& in);
  void emit_closure_call(const Instr& in);
  void finish_try_call(const Instr& in, const CallInfo& ci);
  void emit_return();

  // True if `t` computes in a full 64-bit register.
  static bool is_wide(TypeKind t) { return t != TypeKind::I32 && t != TypeKind::U32; }
  static bool is_unsigned(TypeKind t) { return t == TypeKind::U32 || t == TypeKind::U64; }

  bool emit_div_const(const Instr& in, const Gp& ga, bool wide, bool rem, bool uns);
  void emit_div(const Instr& in);

  enum class Lea { None, Add, Sub };  // a three-operand form through `lea`, which leaves the flags alone

  template <typename F>
  void bin32(const Instr& in, F op, Lea lea = Lea::None, bool commutative = false);

  template <typename F>
  void bin64(const Instr& in, F op, Lea lea = Lea::None, bool commutative = false);
  void shift(const Instr& in, InstId id, bool wide);
  void cmp32_flags(const Instr& in);
  void cmp64_flags(const Instr& in);
  x86::CondCode emit_gp_cmp_flags(const Instr& in);
  void store_cc(x86::CondCode cc, Reg dst);

  template <typename F>
  void binf64(const Instr& in, F op);
  void cmpf64(const Instr& in);
  void f64_to_int(const Instr& in, bool wide);
  void u_to_f64(const Instr& in);
  void f64_to_uint(const Instr& in);
  void emit_subtype_check(const Gp& obj, uint32_t type_op, Label fail_lbl);

  static bool is_gp_cmp(const Instr& in) { return is_compare(op_family(in.op)) && op_info(in).type != TypeKind::F64; }
  static bool is_f64_cmp(const Instr& in) { return is_compare(op_family(in.op)) && op_info(in).type == TypeKind::F64; }

  bool can_fuse_br(const Instr& cmp, const Instr& br, std::size_t bi) const;
  Label target(BlockId to) const;
  void emit_jcc_br(x86::CondCode cc, BlockId then_b, BlockId else_b);
  void emit_switch(const Instr& in);
  void emit_fused_br(const Instr& cmp, const Instr& br, std::size_t ninstrs);
  static uint32_t size_shift(TypeKind t);
  static bool fits_imm_index(const Instr& in, TypeKind t, int32_t data_off);
  // Where an array's length and elements are: an array's 8 and 16, or an inline array class's own offsets
  // (field.array.*, from the MethodTable of the object register).
  struct ArrayShape {
    int32_t len_off;
    int32_t data_off;
  };
  ArrayShape array_shape(const Instr& in) const;
  static Mem elem_ptr(const Gp& arr, TypeKind t, int32_t data_off = kArrayDataOffset);
  static Mem elem_ptr(const Gp& arr, const Instr& in, TypeKind t, int32_t data_off = kArrayDataOffset);
  void load_scalar(const Gp& gd, const Mem& at, TypeKind t);
  void store_scalar(const Gp& holder, const Mem& at, const Gp& val, TypeKind t);
  bool must_check_load(Reg dst) const { return reg_type(dst).is_ref() && !reg_type(dst).is_nullable(); }
  void check_loaded(const Gp& value, const Instr& in);
  void check_loaded(const Mem& at, const Instr& in);
  void field_load(const Instr& in);
  void field_store(const Instr& in);
  Gp array_elem(const Instr& in, int32_t len_off = kOffArrayLength, bool use_imm_disp = false);
  void array_load(const Instr& in);
  void array_store(const Instr& in);
  void emit_new(const Instr& in);
  void emit_closure_new(const Instr& in);
  void emit_closure_cap(const Instr& in);
  void emit_array_new(const Instr& in);
  void emit_new_inline(const Instr& in);
  void field_array_len(const Instr& in);

  uint32_t global_index(const Instr& in) const { return b_.global_index[static_cast<std::size_t>(in.imm)]; }

  bool needs_init_check(const Instr& in) const;
  void init_check(const Instr& in);
  // `const.obj` / `const.entries`, with the check that runs the class's initializer first if need be.
  void const_immortal(const Instr& in);
  void immortal_check(const Instr& in, uint32_t class_index);
  // The class of the singleton that type test `type_op` is for, else kUnresolved: then it is a pointer compare.
  uint32_t singleton_target(uint32_t type_op) const;
  Mem global(const Instr& in);
  bool mul_const(const Instr& in, bool wide);
  void emit_hash(const Instr& in);
  void emit_arithmetic(const Instr& in);
  void global_load(const Instr& in);
  void global_store(const Instr& in);

  // --- structs and byrefs (docs/internals/ir.md "Structs") ------------------------------
  //
  // Their registers live in the frame past the scalar slots (FrameBody::wide_offset)
  // and never enter the register cache. rax, rcx and rdx are free scratch here.

  // The closed type (`fn_`'s is open in a generic body).
  Type reg_type(Reg r) const { return b_.reg_types[r]; }
  bool is_wide_reg(Reg r) const { return r != kNoReg && b_.has_wide() && b_.wide_offset[r] != 0; }
  uint32_t wide_slots(Reg r) const;
  uint32_t struct_size(Type t) const { return j_.vm.types().struct_size(t); }
  Mem wide_mem(Reg r, int32_t slot_index = 0) const;
  void copy_bytes(const Gp& src, const Gp& dst, uint32_t n);
  // After a whole struct of type `t` was copied to [rdx], marks the cards of its reference slots (a no-op for a
  // reference-free struct, or one stored outside the old generation). Clobbers rcx and rdx.
  void struct_store_barrier(Type t);
  void prologue_wide();
  void byref_address(const Gp& dst, Reg r);
  void set_byref(Reg r, const Gp& base, const Gp& offset);
  void element_offset(Type elem);
  void field_address(const Instr& in);
  bool emit_wide(const Instr& in);
  void emit_opt(const Instr& in);
  Mem flag_mem(Reg r);  // the presence byte of an optional value
  void opt_struct_guard(Reg a, Reg b, bool eq, const asmjit::Label& done);
  // Whether `r` holds a `struct<S>?`.
  bool is_opt_struct(Reg r) const { return reg_type(r).is_struct() && reg_type(r).is_opt_value(); }
  void emit(const Instr& in);

  std::vector<Reloc>& relocs_;
  std::vector<PoolSlot>* const slots_;  // set: compile shared code, listing what it reads from the body
  bool in_leaf_stub_ = false;
  std::vector<Label>& blocks_;
  // Tier 3: the bets (a guard for each). Tier 2 with a plan: the baseline entries
  // for them, whose labels go to `resume_labels_`.
  const std::vector<DeoptPoint>* plan_;
  std::unordered_map<uint64_t, const DeoptPoint*> recv_bets_;  // tier 3: by (block, instruction)
  std::unordered_map<uint32_t, const DeoptPoint*> branch_bets_;  // tier 3: by block
  std::vector<Label>* resume_labels_;
  const int tier_;
  const bool counted_;   // counts calls and loop-header entries (tiers 0 and 1)
  const bool profiled_;  // records branches and receivers (tier 1)
  JitImpl& j_;
  const FnBody& b_;
  const Function& fn_;
  asmjit::x86::Assembler& a_;
  const int32_t nregs_;
  const int32_t frame_slots_;  // registers plus the storage of struct and byref registers
  const Instr* cur_ = nullptr;
  std::size_t cur_block_ = 0;
  std::size_t next_block_ = 0;
  int32_t cur_idx_ = 0;
  bool has_safepoint_ = false;
  bool has_helper_ = false;
  bool leaf_no_frame_ = false;
  bool fell_through_ = false;
  std::vector<Reg> zero_regs_;
  std::vector<uint32_t> pred_count_;
  std::vector<Region> regions_;
  std::vector<int32_t> region_of_;  // per block: its loop in regions_, or -1 (empty: no loops)
  std::vector<Label> inner_;        // per loop header: after the loads of its registers
  int active_region_ = -1;
  std::vector<uint8_t> is_header_;  // per block: target of a back edge
  std::vector<Bits> live_in_;
  std::vector<Bits> live_out_;
  std::vector<Bits> handler_live_;   // BodyAnalysis::handler_live
  std::vector<uint8_t> is_handler_;  // per block: a handler block (empty: no handlers)
  std::vector<int32_t> def_last_use_;
  std::vector<uint8_t> non_null_;
  std::array<CacheEntry, 6> cache_{};
  uint32_t age_ = 0;
  std::vector<Stub> stubs_;
  std::vector<std::function<void()>> slow_;
};

}  // namespace kit::x64
