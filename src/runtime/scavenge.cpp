// The young collection: a parallel copying scavenge, as in the JVM's Parallel
// Scavenge. Live objects of eden and the occupied survivor space are copied to
// the other survivor space, or promoted to the old generation once they are old
// enough (or when the survivor space is full). Roots are the roots proper and
// the old generation's marked cards.
//
// Workers copy into private allocation buffers. The first to install the
// forwarding address in an object's header word wins; a loser takes its copy
// back. Which worker scans what is balanced through a WorkList.

#include <algorithm>
#include <array>

#include "runtime/gc.h"
#include "runtime/heap.h"

namespace kit {

namespace {

constexpr std::size_t kBufferSize = 32 * 1024;
constexpr std::size_t kRootChunk = 64;
constexpr std::size_t kCardChunk = 8;

struct Buffer {
  std::byte* top = nullptr;
  std::byte* end = nullptr;
};

struct Worker {
  Buffer survivor, old;
  std::vector<ScanItem> local;
  std::array<std::size_t, kMaxTenuringThreshold + 1> age_bytes{};
  uint64_t bytes = 0, objects = 0, promoted = 0;
};

}  // namespace

class Scavenger {
 public:
  Scavenger(Heap& heap, unsigned n)
      : heap_(heap),
        mt_base_(heap.mt_base_),
        n_(n),
        list_(n),
        eden_(reinterpret_cast<uintptr_t>(heap.eden_[heap.eden_index_].begin)),
        eden_used_(heap.eden_used()),
        from_(reinterpret_cast<uintptr_t>(heap.survivor_[heap.from_].begin)),
        from_used_(heap.survivor_used()),
        young_(reinterpret_cast<uintptr_t>(heap.young_begin_)),
        young_span_(static_cast<std::size_t>(heap.memory_.begin() + heap.memory_.size() - heap.young_begin_)),
        to_top_(heap.survivor_[1 - heap.from_].begin),
        to_end_(heap.survivor_[1 - heap.from_].begin + heap.survivor_size_),
        old_top_(heap.old_top_),
        old_snapshot_(heap.old_top_),
        buffer_size_(std::clamp<std::size_t>(align8(heap.survivor_size_ / (4 * n)), 256, kBufferSize)) {}

  void run() {
    heap_.unpoison(heap_.survivor_[1 - heap_.from_]);
    // Promotion may write beyond the old top, where a full collection may have
    // left poison.
    KIT_ASAN_UNPOISON(old_snapshot_, std::min<std::size_t>(2 * (eden_used_ + from_used_) + n_ * kBufferSize,
                                                          heap_.old_begin_ + heap_.barrier_.old_span - old_snapshot_));
    heap_.gather_roots(roots_);
    take_dirty_cards();

    std::vector<Worker> workers(n_);
    auto body = [&](unsigned id) { work(workers[id]); };
    if (n_ == 1) body(0);
    else heap_.workers().run(n_, body);

    // Resolve weak owners before poisoning from-space. Old owners are not
    // collected by a scavenge, regardless of reachability.
    for (auto& allocation : heap_.native_) {
      auto* owner = allocation.owner;
      if (!heap_.in_old(owner))
        allocation.owner = owner->is_forwarded() ? static_cast<NativeBufferObject*>(owner->forwardee()) : nullptr;
    }
    finish(workers);
  }

 private:
  // The marked cards of the old generation, which are unmarked here, before
  // any worker marks one again.
  void take_dirty_cards() {
    uint8_t* cards = heap_.barrier_.cards;
    const std::size_t count = (static_cast<std::size_t>(old_snapshot_ - heap_.old_begin_) + (1u << kCardShift) - 1) >>
                              kCardShift;
    std::size_t i = 0;
    while (i < count) {
      if (i + 8 <= count) {
        uint64_t word;
        std::memcpy(&word, cards + i, 8);
        if (word == 0) {
          i += 8;
          continue;
        }
      }
      if (cards[i]) {
        cards[i] = 0;
        dirty_.push_back(i);
      }
      ++i;
    }
  }

  void work(Worker& w) {
    for (std::size_t i; (i = next_root_.fetch_add(kRootChunk, std::memory_order_relaxed)) < roots_.size();) {
      const std::size_t end = std::min(i + kRootChunk, roots_.size());
      for (std::size_t k = i; k < end; ++k) visit(w, roots_[k]);
      drain_local(w);
    }
    for (std::size_t i; (i = next_card_.fetch_add(kCardChunk, std::memory_order_relaxed)) < dirty_.size();) {
      const std::size_t end = std::min(i + kCardChunk, dirty_.size());
      for (std::size_t k = i; k < end; ++k) scan_card(w, dirty_[k]);
      drain_local(w);
    }
    ScanItem item;
    while (list_.pop(w.local, item)) scan(w, item);
  }

  // Keeps the local stack short while there are still roots to hand out.
  void drain_local(Worker& w) {
    while (!w.local.empty()) {
      const ScanItem item = w.local.back();
      w.local.pop_back();
      scan(w, item);
    }
  }

  bool in_young(uintptr_t p) const { return p - young_ < young_span_; }

  // Updates a slot that points at an object being collected; true if the slot
  // points into the young generation afterwards.
  bool visit(Worker& w, uintptr_t* slot) {
    uintptr_t v = load_slot(slot);
    if (v - eden_ < eden_used_ || v - from_ < from_used_) {
      v = reinterpret_cast<uintptr_t>(copy(w, reinterpret_cast<Object*>(v)));
      store_slot(slot, v);
    }
    return in_young(v);
  }

  void mark_card(const uintptr_t* slot) {
    const uintptr_t off = reinterpret_cast<uintptr_t>(slot) - heap_.barrier_.old_begin;
    std::atomic_ref(heap_.barrier_.cards[off >> kCardShift]).store(1, std::memory_order_relaxed);
  }

  void scan(Worker& w, const ScanItem& item) {
    const MethodTable* mt = item.object->mt(mt_base_);
    if (in_young(reinterpret_cast<uintptr_t>(item.object))) {
      for_each_ref_slot(item, mt, mt_base_, [&](uintptr_t* slot) { visit(w, slot); });
    } else {
      for_each_ref_slot(item, mt, mt_base_, [&](uintptr_t* slot) {
        if (visit(w, slot)) mark_card(slot);
      });
    }
  }

  void scan_card(Worker& w, std::size_t card) {
    std::byte* lo = heap_.old_begin_ + (card << kCardShift);
    std::byte* hi = std::min(lo + (1u << kCardShift), old_snapshot_);
    std::byte* p = heap_.old_begin_ + std::size_t{heap_.crossing_.as<uint32_t>()[card]} * 8;
    while (p < hi) {
      auto* o = reinterpret_cast<Object*>(p);
      const std::size_t size = walk_size(o, mt_base_);
      if (!is_filler(o))
        for_each_ref_slot_in(o, mt_base_, lo, hi, [&](uintptr_t* slot) {
          if (visit(w, slot)) mark_card(slot);
        });
      p += size;
    }
  }

  // Space in the survivor space, or null when it is full.
  std::byte* claim_survivor(std::size_t size) {
    std::byte* p = to_top_.load(std::memory_order_relaxed);
    do {
      if (static_cast<std::size_t>(to_end_ - p) < size) return nullptr;
    } while (!to_top_.compare_exchange_weak(p, p + size, std::memory_order_relaxed));
    return p;
  }

  std::byte* claim_old(std::size_t size) { return old_top_.fetch_add(static_cast<std::ptrdiff_t>(size), std::memory_order_relaxed); }

  void retire_survivor(Buffer& b) {
    std::byte* end = b.end;
    if (b.top != b.end && !to_top_.compare_exchange_strong(end, b.top, std::memory_order_relaxed))
      write_filler(b.top, static_cast<std::size_t>(b.end - b.top));
    b = {};
  }

  void retire_old(Buffer& b) {
    std::byte* end = b.end;
    if (b.top != b.end && !old_top_.compare_exchange_strong(end, b.top, std::memory_order_relaxed)) {
      const auto rest = static_cast<std::size_t>(b.end - b.top);
      write_filler(b.top, rest);
      heap_.record_old_object(b.top, rest);
    }
    b = {};
  }

  // `buffered` says whether the space came from the buffer (and so can be
  // handed back to it).
  std::byte* allocate_survivor(Worker& w, std::size_t size, bool& buffered) {
    Buffer& b = w.survivor;
    if (static_cast<std::size_t>(b.end - b.top) < size) {
      if (size > buffer_size_ / 4) {
        buffered = false;
        return claim_survivor(size);
      }
      std::byte* fresh = claim_survivor(buffer_size_);
      if (!fresh) {
        buffered = false;
        return claim_survivor(size);
      }
      retire_survivor(b);
      b = {fresh, fresh + buffer_size_};
    }
    buffered = true;
    std::byte* p = b.top;
    b.top += size;
    return p;
  }

  std::byte* allocate_promoted(Worker& w, std::size_t size, bool& buffered) {
    Buffer& b = w.old;
    if (static_cast<std::size_t>(b.end - b.top) < size) {
      if (size > buffer_size_ / 4) {
        buffered = false;
        return claim_old(size);
      }
      retire_old(b);
      std::byte* fresh = claim_old(buffer_size_);
      b = {fresh, fresh + buffer_size_};
    }
    buffered = true;
    std::byte* p = b.top;
    b.top += size;
    return p;
  }

  Object* copy(Worker& w, Object* o) {
    std::atomic_ref header(o->header_word);
    uint64_t word = header.load(std::memory_order_acquire);
    if (word & kForwardedBit) return reinterpret_cast<Object*>(word & ~kForwardedBit);
    const auto mt_off = static_cast<uint32_t>(word);
    const auto flags = static_cast<uint32_t>(word >> 32);
    const auto* mt = reinterpret_cast<const MethodTable*>(mt_base_ + mt_off);
    const std::size_t size = align8(object_size(o, mt));

    const unsigned age = ((flags & kObjectAgeMask) >> kObjectAgeShift) + 1;
    bool buffered = false;
    std::byte* to = age <= heap_.tenuring_threshold_ ? allocate_survivor(w, size, buffered) : nullptr;
    const bool promote = !to;
    if (promote) to = allocate_promoted(w, size, buffered);

    auto* dst = reinterpret_cast<Object*>(to);
    // Not the header word: a competing worker may be writing it.
    std::memcpy(to + kObjectHeaderSize, o->bytes() + kObjectHeaderSize, size - kObjectHeaderSize);
    dst->header_word = Object::make_header(
        mt_off, (flags & ~kObjectAgeMask) | (std::min<unsigned>(age, kMaxTenuringThreshold) << kObjectAgeShift));

    if (!header.compare_exchange_strong(word, reinterpret_cast<uint64_t>(to) | kForwardedBit,
                                        std::memory_order_acq_rel, std::memory_order_acquire)) {
      if (buffered) {
        (promote ? w.old : w.survivor).top -= size;
      } else {
        write_filler(to, size);
        if (promote) heap_.record_old_object(to, size);
      }
      return reinterpret_cast<Object*>(word & ~kForwardedBit);
    }

    if (promote) {
      heap_.record_old_object(to, size);
      w.promoted += size;
    } else {
      w.age_bytes[age] += size;
    }
    w.bytes += size;
    ++w.objects;
    push_object(list_, w.local, dst, mt);
    return dst;
  }

  void finish(std::vector<Worker>& workers) {
    std::array<std::size_t, kMaxTenuringThreshold + 1> ages{};
    for (Worker& w : workers) {
      retire_survivor(w.survivor);
      retire_old(w.old);
      heap_.stats_.bytes_copied += w.bytes;
      heap_.stats_.objects_copied += w.objects;
      heap_.stats_.bytes_promoted += w.promoted;
      for (std::size_t a = 0; a < ages.size(); ++a) ages[a] += w.age_bytes[a];
    }
    heap_.old_top_ = old_top_.load(std::memory_order_relaxed);

    // Tenure earlier when survivors would fill more than half their space.
    std::size_t total = 0;
    unsigned threshold = kMaxTenuringThreshold;
    for (unsigned a = 1; a <= kMaxTenuringThreshold; ++a) {
      total += ages[a];
      if (total > heap_.survivor_size_ / 2) {
        threshold = a;
        break;
      }
    }
    heap_.tenuring_threshold_ = threshold;

    // Flip the survivor spaces and empty eden.
    heap_.stats_.bytes_allocated += eden_used_;
    heap_.poison(heap_.survivor_[heap_.from_], from_used_);
    heap_.from_ = 1 - heap_.from_;
    heap_.survivor_top_ = to_top_.load(std::memory_order_relaxed);
    if (heap_.options_.poison) {
      heap_.poison(heap_.eden_[heap_.eden_index_], eden_used_);
      heap_.eden_index_ = 1 - heap_.eden_index_;
      heap_.unpoison(heap_.eden_[heap_.eden_index_]);
    }
    heap_.alloc_.top = heap_.eden_[heap_.eden_index_].begin;
    heap_.alloc_.limit = heap_.alloc_.top + heap_.eden_size_;
  }

  Heap& heap_;
  const std::byte* const mt_base_;
  const unsigned n_;
  WorkList<ScanItem> list_;
  const uintptr_t eden_;
  const std::size_t eden_used_;
  const uintptr_t from_;
  const std::size_t from_used_;
  const uintptr_t young_;
  const std::size_t young_span_;
  std::atomic<std::byte*> to_top_;
  std::byte* const to_end_;
  std::atomic<std::byte*> old_top_;
  std::byte* const old_snapshot_;  // cards are scanned up to here
  const std::size_t buffer_size_;
  std::vector<uintptr_t*> roots_;
  std::vector<std::size_t> dirty_;
  std::atomic<std::size_t> next_root_{0}, next_card_{0};
};

void Heap::scavenge() {
  const std::size_t work = eden_used() + survivor_used();
  Scavenger(*this, threads_for(work)).run();
}

}  // namespace kit
