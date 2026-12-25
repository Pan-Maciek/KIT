#include "jit/cpu/x64/body_compiler.h"
#include "runtime/log.h"

namespace kit::x64 {

// Register classes, allocation and spilling for the body compiler.

bool BodyCompiler::int_kind(TypeKind k) {
  switch (k) {
    case TypeKind::I8: case TypeKind::U8: case TypeKind::I16: case TypeKind::U16: case TypeKind::I32:
    case TypeKind::U32: case TypeKind::I64: case TypeKind::U64: case TypeKind::Char: return true;
    default: return false;
  }
}

// Instructions whose templates only touch registers through the cache (checked by the tests
// with every body compiled as tier 3), and which need no helper call.
bool BodyCompiler::region_op_ok(const Instr& in) const {
  const OpInfo& info = op_info(in);
  switch (in.op) {
    case Op::NonNull:
    case Op::ArrayLen:
    case Op::FieldArrayLen:
    case Op::StringLen:
    case Op::Not:
    case Op::I32ToI64:
    case Op::I64ToI32:
    case Op::I32ToI8:
    case Op::I32ToU8:
    case Op::I32ToI16:
    case Op::I32ToU16:
    case Op::I32ToChar:
    case Op::I32ToU32:
    case Op::U32ToI32:
    case Op::I64ToU64:
    case Op::U64ToI64:
    case Op::U32ToI64:
    case Op::U32ToU64:
    case Op::U64ToU32: return true;
    default: break;
  }
  switch (info.family) {
    case Family::ArrayLoad:
    case Family::ArrayStore:
    case Family::FieldLoad:
    case Family::FieldStore: {
      const TypeKind k = storage_kind(in);
      // The load barrier is inline and cannot collect. Null and bounds faults leave the
      // loop, as do cold calls such as an inlined list getter's out-of-range path.
      if (k == TypeKind::Ref) return info.family == Family::FieldLoad || info.family == Family::ArrayLoad;
      return int_kind(k) || k == TypeKind::Bool;
    }
    default: break;
  }
  switch (info.shape) {
    case Shape::Const: return int_kind(info.result) || info.result == TypeKind::Bool;
    case Shape::Mov: {
      const TypeKind k = fn_.regs[in.dst].type.kind;
      return int_kind(k) || k == TypeKind::Bool || k == TypeKind::Ref;
    }
    case Shape::Binary:
      if (!is_arithmetic(info.family) && !is_compare(info.family)) return false;  // division too: it only needs rax, rcx, rdx
      return int_kind(info.type) || info.type == TypeKind::Bool;
    case Shape::Br:
    case Shape::Switch:
    case Shape::Jmp: return true;
    default: return false;
  }
}

void BodyCompiler::find_regions() {
  regions_.clear();
  region_of_.clear();
  if (!j_.options.pin_loops || tier_ < 2 || (tier_ == 2 && plan_) || b_.has_wide()) return;
  const std::size_t nb = fn_.blocks.size();
  std::vector<std::vector<BlockId>> preds(nb);
  std::vector<BlockId> succ;
  for (std::size_t bi = 0; bi < nb; ++bi) {
    successors(fn_.blocks[bi], succ);
    for (BlockId s : succ) preds[s].push_back(static_cast<BlockId>(bi));
  }
  region_of_.assign(nb, -1);
  for (std::size_t h = 0; h < nb; ++h) {
    if (!is_header_[h]) continue;
    // Find blocks reachable from entry (0) without passing through h.
    // A predecessor t of h is a real back edge iff h dominates t (not reachable without h).
    // Index order (t >= h) misclassifies inlined preheader blocks appended at the end of the function.
    std::vector<uint8_t> reachable_without(nb, 0);
    std::vector<BlockId> walk;
    if (h != 0) {
      reachable_without[0] = 1;
      walk.push_back(0);
    }
    while (!walk.empty()) {
      const BlockId x = walk.back();
      walk.pop_back();
      successors(fn_.blocks[x], succ);
      for (BlockId s : succ) {
        if (s != h && !reachable_without[s]) {
          reachable_without[s] = 1;
          walk.push_back(s);
        }
      }
    }
    std::vector<uint8_t> in(nb, 0);
    std::vector<BlockId> work;
    in[h] = 1;
    bool back_edge = false;
    for (BlockId t : preds[h])
      if (!reachable_without[t]) {
        back_edge = true;
        if (!in[t]) {
          in[t] = 1;
          work.push_back(t);
        }
      }
    auto reject = [&](std::string_view reason) {
      if (j_.options.log) log::write("jit", "pin {} loop {} skipped: {}", j_.body_name(b_), h, reason);
    };
    if (!back_edge) {
      reject("no dominated back edge");
      continue;
    }
    while (!work.empty()) {
      const BlockId x = work.back();
      work.pop_back();
      for (BlockId p : preds[x])
        if (!in[p]) {
          in[p] = 1;
          work.push_back(p);
        }
    }
    // One entry (the header), no loop inside, nothing that is not allowed, no overlap.
    std::string_view reason = h != 0 && in[0] ? "includes entry" : "";
    std::vector<uint32_t> weight(fn_.regs.size(), 0);
    std::vector<uint8_t> written(fn_.regs.size(), 0);
    for (std::size_t x = 0; reason.empty() && x < nb; ++x) {
      if (!in[x]) continue;
      // The unwinder resumes at a handler block without loading the loop's registers.
      if (region_of_[x] >= 0) reason = "overlapping regions";
      else if (x != h && is_header_[x]) reason = "nested loop";
      else if (!is_handler_.empty() && is_handler_[x]) reason = "exception handler";
      if (x != h)
        for (BlockId p : preds[x])
          if (!in[p]) reason = "multiple entries";
      const Instr* code = b_.block_start[x];
      for (std::size_t i = 0; reason.empty() && i < fn_.blocks[x].instrs.size(); ++i) {
        if (!region_op_ok(code[i])) {
          reason = op_name(code[i]);
          break;
        }
        if (code[i].dst != kNoReg) {
          ++weight[code[i].dst];
          written[code[i].dst] = 1;
        }
        for_each_read(code[i], [&](Reg r) { ++weight[r]; });
      }
    }
    if (!reason.empty()) {
      reject(reason);
      continue;
    }
    Region rg;
    rg.header = static_cast<uint32_t>(h);
    // kCacheRegs has 6 registers; every op in region_op_ok needs at most 3 non-pinned cache regs.
    constexpr std::size_t kMaxPins = 3;
    while (rg.pins.size() < kMaxPins) {
      Reg best = kNoReg;
      for (std::size_t r = 0; r < weight.size(); ++r) {
        // Only values that come into the loop (carried around it, or read-only inputs): a
        // temporary of one iteration is better off in the block cache. Regions have no safepoints,
        // so read-only Ref base pointers are safe to pin without reloads.
        const TypeKind tk = fn_.regs[r].type.kind;
        if (weight[r] >= 2 && bit_test(live_in_[h], r) && (int_kind(tk) || (tk == TypeKind::Ref && !written[r])) &&
            (best == kNoReg || weight[r] > weight[best]))
          best = static_cast<Reg>(r);
      }
      if (best == kNoReg) break;
      rg.pins.push_back(best);
      rg.written.push_back(written[best]);
      weight[best] = 0;
    }
    if (rg.pins.empty()) {
      reject("no eligible live inputs");
      continue;
    }
    for (std::size_t x = 0; x < nb; ++x)
      if (in[x]) region_of_[x] = static_cast<int32_t>(regions_.size());
    regions_.push_back(std::move(rg));
  }
  j_.stats.pinned_loops += regions_.size();
  if (regions_.empty()) region_of_.clear();
}

// At the start of block `bi`: make the pinned registers those of its loop (or none), and at
// the loop's header load them (the back edges jump to `inner_`, after the loads).
void BodyCompiler::enter_region(std::size_t bi) {
  const int r = region_of_.empty() ? -1 : region_of_[bi];
  if (r != active_region_) {
    for (CacheEntry& e : cache_)
      if (e.pinned) e = {};
    active_region_ = r;
    if (r >= 0) {
      const Region& rg = regions_[static_cast<std::size_t>(r)];
      for (std::size_t j = 0; j < rg.pins.size(); ++j) cache_[j] = {rg.pins[j], false, -1, ++age_, true};
    }
  }
  if (r >= 0 && regions_[static_cast<std::size_t>(r)].header == bi) {
    const Region& rg = regions_[static_cast<std::size_t>(r)];
    for (std::size_t j = 0; j < rg.pins.size(); ++j) a_.mov(kCacheRegs[j], slot(rg.pins[j]));
    a_.align(AlignMode::kCode, 16);  // the back edge lands here every iteration
    a_.bind(inner_[bi]);
  }
}

bool BodyCompiler::leaving_region(BlockId to) const {
  if (active_region_ < 0 || region_of_.empty()) return false;
  return region_of_[to] != active_region_;
}

void BodyCompiler::flush_pinned(int r) {
  if (r < 0 || !handler_live_.empty()) return;
  const Region& rg = regions_[static_cast<std::size_t>(r)];
  for (std::size_t j = 0; j < rg.pins.size(); ++j)
    if (rg.written[j]) a_.mov(slot(rg.pins[j]), kCacheRegs[j]);
}

Label BodyCompiler::region_exit_stub(BlockId to) {
  Label l = a_.new_label();
  const int r = active_region_;
  slow_.push_back([this, l, r, to_label = target(to)] {
    a_.bind(l);
    flush_pinned(r);
    a_.jmp(to_label);
  });
  return l;
}

// A pinned value stays in its register for the whole region. Without exception handlers,
// mutated pinned registers are flushed on region exits and deopt stubs instead of on every def.
void BodyCompiler::after_instr(const Instr& in) {
  if (in.dst == kNoReg) return;
  const Region& rg = regions_[static_cast<std::size_t>(active_region_)];
  for (std::size_t j = 0; j < rg.pins.size(); ++j) {
    if (rg.pins[j] != in.dst) continue;
    CacheEntry& e = cache_[j];
    assert(e.pinned && e.ir_reg == in.dst);
    if (e.dirty) {
      if (handler_live_.empty()) {
        ++j_.stats.skipped_pin_stores;
        return;
      }
      a_.mov(slot(in.dst), kCacheRegs[j]);
      e.dirty = false;
    } else if (def_last_use_[static_cast<std::size_t>(cur_idx_)] != -1) {
      a_.mov(kCacheRegs[j], slot(in.dst));  // the template wrote only the slot
    }
    return;
  }
}

void BodyCompiler::cache_reset() {
  for (CacheEntry& e : cache_)
    if (!e.pinned) e = {};
}

int BodyCompiler::find_cache(Reg r) const {
  for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k)
    if (cache_[k].ir_reg == r) return k;
  return -1;
}

void BodyCompiler::kill_reg(Reg r) {
  // A pinned register keeps its entry: the definition it stands for is dead, so nobody reads it.
  if (int k = find_cache(r); k >= 0 && !cache_[k].pinned) cache_[k] = {};
}

int BodyCompiler::alloc_slot(Reg pin1, Reg pin2, int32_t min_live) {
  for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k)
    if (cache_[k].ir_reg == kNoReg && !cache_[k].pinned) return k;
  // Dead dirty slots cost zero stores and lose nothing.
  for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
    const CacheEntry& e = cache_[k];
    if (!e.pinned && e.ir_reg != pin1 && e.ir_reg != pin2 && e.dirty && e.last_use < min_live) return k;
  }
  // LRU clean slot costs zero stores.
  int best_clean = -1;
  for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
    const CacheEntry& e = cache_[k];
    if (!e.pinned && e.ir_reg != pin1 && e.ir_reg != pin2 && !e.dirty) {
      if (best_clean < 0 || e.age < cache_[best_clean].age) best_clean = k;
    }
  }
  if (best_clean >= 0) return best_clean;
  // LRU dirty slot.
  int best_dirty = -1;
  for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
    const CacheEntry& e = cache_[k];
    if (!e.pinned && e.ir_reg != pin1 && e.ir_reg != pin2) {
      if (best_dirty < 0 || e.age < cache_[best_dirty].age) best_dirty = k;
    }
  }
  assert(best_dirty >= 0);
  const CacheEntry& victim = cache_[best_dirty];
  if (victim.dirty && victim.last_use >= min_live) a_.mov(slot(victim.ir_reg), kCacheRegs[best_dirty]);
  return best_dirty;
}

Gp BodyCompiler::get_reg(Reg r, Reg pin1, Reg pin2) {
  if (int k = find_cache(r); k >= 0) {
    cache_[k].age = ++age_;
    return kCacheRegs[k];
  }
  int k = alloc_slot(pin1, pin2, cur_idx_);
  Gp phys = kCacheRegs[k];
  a_.mov(phys, slot(r));
  cache_[k] = {r, false, cur_idx_, ++age_};
  return phys;
}

Gp BodyCompiler::def_reg(Reg dst, int32_t last_use, Reg pin1, Reg pin2) {
  if (int k = find_cache(dst); k >= 0) {
    cache_[k].dirty = true;
    cache_[k].last_use = last_use;
    cache_[k].age = ++age_;
    return kCacheRegs[k];
  }
  int k = alloc_slot(pin1, pin2, cur_idx_ + 1);
  Gp phys = kCacheRegs[k];
  cache_[k] = {dst, true, last_use, ++age_};
  return phys;
}

// Reuses `src_a`'s cache slot in-place when `src_a` is dirty and dead after
// this instruction, avoiding an extra mov copy in linear chains.
Gp BodyCompiler::def_reg_reuse(Reg dst, int32_t last_use, Reg src_a, Reg pin2) {
  if (src_a != kNoReg && src_a != pin2) {
    int ks = find_cache(src_a);
    const int kd0 = find_cache(dst);
    if (ks >= 0 && !cache_[ks].pinned && (kd0 < 0 || !cache_[kd0].pinned) && cache_[ks].dirty &&
        cache_[ks].last_use == cur_idx_) {
      if (int kd = find_cache(dst); kd >= 0 && kd != ks) cache_[kd] = {};
      cache_[ks] = {dst, true, last_use, ++age_};
      return kCacheRegs[ks];
    }
  }
  return def_reg(dst, last_use, src_a, pin2);
}

void BodyCompiler::load_gp_no_alloc(const Gp& dst, Reg r) {
  if (int k = find_cache(r); k >= 0) {
    cache_[k].age = ++age_;
    if (dst != kCacheRegs[k]) a_.mov(dst, kCacheRegs[k]);
  } else {
    a_.mov(dst, slot(r));
  }
}

void BodyCompiler::load_gp32_no_alloc(const Gp& dst32, Reg r) {
  if (int k = find_cache(r); k >= 0) {
    cache_[k].age = ++age_;
    if (dst32.r64() != kCacheRegs[k]) a_.mov(dst32, kCacheRegs[k].r32());
  } else {
    a_.mov(dst32, slot32(r));
  }
}

void BodyCompiler::write_back(const RegBits& regs) {
  for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
    CacheEntry& e = cache_[k];
    if (e.pinned || e.ir_reg == kNoReg || !e.dirty || !bit_test(regs, e.ir_reg)) continue;
    a_.mov(slot(e.ir_reg), kCacheRegs[k]);
    e.dirty = false;
  }
}

// Emits ONLY mov instructions — preserves CPU flags across flush_all().
void BodyCompiler::flush_all(int32_t min_live) {
  for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
    const CacheEntry& e = cache_[k];
    if (e.pinned) continue;  // pinned slots are current at block boundaries
    if (e.ir_reg != kNoReg && e.dirty && e.last_use >= min_live) a_.mov(slot(e.ir_reg), kCacheRegs[k]);
    cache_[k] = {};
  }
}

bool BodyCompiler::can_fallthrough_cache() const {
  // Not in baseline code with deopt entries: their copies of a block end jump to blocks, and
  // those must not expect registers inherited from their one predecessor.
  if (tier_ == 2 && plan_) return false;
  return next_block_ < fn_.blocks.size() && pred_count_[next_block_] == 1 && !is_header_[next_block_];
}

// Like flush_all, but keeps clean copies of registers live into `target_blk`
// so a single-predecessor fallthrough block avoids reloading them.
void BodyCompiler::flush_keep_clean(int32_t min_live, std::size_t target_blk) {
  for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
    CacheEntry& e = cache_[k];
    if (e.ir_reg == kNoReg || e.pinned) continue;
    if (e.dirty && e.last_use >= min_live) a_.mov(slot(e.ir_reg), kCacheRegs[k]);
    if (bit_test(live_in_[target_blk], e.ir_reg)) {
      e.dirty = false;
      e.last_use = -1;
    } else {
      e = {};
    }
  }
}

void BodyCompiler::load_f64(const x86::Vec& xmm, Reg r) {
  if (int k = find_cache(r); k >= 0) {
    cache_[k].age = ++age_;
    a_.movq(xmm, kCacheRegs[k]);
  } else {
    a_.movsd(xmm, slot(r));
  }
}

void BodyCompiler::store_f64(Reg dst, const x86::Vec& xmm) {
  kill_reg(dst);
  if (def_last_use_[cur_idx_] != -1) a_.movsd(slot(dst), xmm);
}

}  // namespace kit::x64
