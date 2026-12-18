// The full collection, shaped like the JVM's Parallel Old: mark the whole heap
// in parallel, compute every live object's new address from a bitmap of live
// words, update all refs in parallel, then slide the objects down to the start
// of the old generation. Afterwards the young generation is empty and the old
// one has no gaps. (The slide itself runs on one thread.)

#include <sys/mman.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>

#include "runtime/gc.h"
#include "runtime/heap.h"
#include "runtime/log.h"

namespace kit {

namespace {

constexpr std::size_t kRootChunk = 64;
constexpr std::size_t kBlockChunk = 256;
constexpr std::size_t kReleaseThreshold = std::size_t{64} << 20;

// A block is the 64 words (512 bytes) one bitmap entry covers.
struct Blocks {
  std::size_t first, last;
};

}  // namespace

class MarkCompactor {
 public:
  MarkCompactor(Heap& heap, unsigned n)
      : heap_(heap), mt_base_(heap.mt_base_), n_(n), list_(n), base_(heap.memory_.begin()) {
    if (heap_.begin_bits_.size() == 0) heap_.begin_bits_ = Reservation(heap_.memory_.size() / 64);
    if (heap_.live_bits_.size() == 0) heap_.live_bits_ = Reservation(heap_.memory_.size() / 64);
    if (heap_.block_dest_.size() == 0) heap_.block_dest_ = Reservation(heap_.memory_.size() / 512 * sizeof(uint32_t));
    begin_ = heap_.begin_bits_.as<uint64_t>();
    live_ = heap_.live_bits_.as<uint64_t>();
    dest_ = heap_.block_dest_.as<uint32_t>();
    // The occupied parts of the heap, in address order.
    add_range(heap_.old_begin_, heap_.old_top_);
    add_range(heap_.survivor_[heap_.from_].begin, heap_.survivor_top_);
    add_range(heap_.eden_[heap_.eden_index_].begin, heap_.alloc_.top);
  }

  void run() {
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point from, Clock::time_point to) {
      return std::chrono::duration<double, std::milli>(to - from).count();
    };
    const auto t0 = Clock::now();
    heap_.gather_roots(roots_);
    mark();
    const auto t1 = Clock::now();
    compute_destinations();
    const auto t2 = Clock::now();
    adjust();
    const auto t3 = Clock::now();
    phase_ms_ = {ms(t0, t1), ms(t1, t2), ms(t2, t3), 0};
    // Weak owners do not participate in marking. Read the bitmap before the
    // slide overwrites dead objects and before finish clears the marks.
    for (auto& allocation : heap_.native_) {
      const auto word = static_cast<std::size_t>(allocation.owner->bytes() - base_) / 8;
      allocation.owner = (begin_[word / 64] >> (word % 64)) & 1
                             ? reinterpret_cast<NativeBufferObject*>(new_address(word))
                             : nullptr;
    }
    const auto t4 = Clock::now();
    compact();
    phase_ms_[3] = ms(t4, Clock::now());
    finish();
    if (heap_.options_.log)
      log::write("gc", "Full phases: mark {:.3f} ms, destinations {:.3f} ms, adjust {:.3f} ms, compact {:.3f} ms",
                 phase_ms_[0], phase_ms_[1], phase_ms_[2], phase_ms_[3]);
  }

 private:
  void add_range(const std::byte* begin, const std::byte* end) {
    if (begin == end) return;
    const auto first = static_cast<std::size_t>(begin - base_) / 8;
    const auto last = static_cast<std::size_t>(end - base_) / 8;
    ranges_.push_back({first / 64, (last + 63) / 64});
  }

  template <typename F>
  void parallel(F&& f) {
    if (n_ == 1) f(0u);
    else heap_.workers().run(n_, f);
  }

  // The word index of a heap pointer, or false for null and image objects.
  bool word_of(uintptr_t p, std::size_t& word) const {
    const uintptr_t off = p - reinterpret_cast<uintptr_t>(base_);
    if (off >= heap_.memory_.size()) return false;
    word = off / 8;
    return true;
  }

  // --- mark ------------------------------------------------------------------

  void set_live(std::size_t first, std::size_t words) {
    // Only the end blocks are shared with other objects.
    std::size_t last = first + words - 1;
    std::size_t b0 = first / 64, b1 = last / 64;
    const uint64_t head = ~uint64_t{0} << (first % 64);
    const uint64_t tail = ~uint64_t{0} >> (63 - last % 64);
    if (b0 == b1) {
      std::atomic_ref(live_[b0]).fetch_or(head & tail, std::memory_order_relaxed);
      return;
    }
    std::atomic_ref(live_[b0]).fetch_or(head, std::memory_order_relaxed);
    for (std::size_t b = b0 + 1; b < b1; ++b) live_[b] = ~uint64_t{0};
    std::atomic_ref(live_[b1]).fetch_or(tail, std::memory_order_relaxed);
  }

  void mark_slot(std::vector<ScanItem>& local, uintptr_t* slot) {
    const uintptr_t v = load_slot(slot);
    std::size_t word;
    if (!word_of(v, word)) return;
    const uint64_t bit = uint64_t{1} << (word % 64);
    if (std::atomic_ref(begin_[word / 64]).fetch_or(bit, std::memory_order_relaxed) & bit) return;
    auto* o = reinterpret_cast<Object*>(v);
    set_live(word, align8(object_size(o, mt_base_)) / 8);
    push_object(list_, local, o, o->mt(mt_base_));
  }

  void mark() {
    std::atomic<std::size_t> next{0};
    parallel([&](unsigned) {
      std::vector<ScanItem> local;
      auto scan = [&](const ScanItem& item) {
        for_each_ref_slot(item, item.object->mt(mt_base_), mt_base_, [&](uintptr_t* slot) { mark_slot(local, slot); });
      };
      for (std::size_t i; (i = next.fetch_add(kRootChunk, std::memory_order_relaxed)) < roots_.size();) {
        const std::size_t end = std::min(i + kRootChunk, roots_.size());
        for (std::size_t k = i; k < end; ++k) mark_slot(local, roots_[k]);
        while (!local.empty()) {
          const ScanItem item = local.back();
          local.pop_back();
          scan(item);
        }
      }
      ScanItem item;
      while (list_.pop(local, item)) scan(item);
    });
  }

  // --- new addresses ---------------------------------------------------------

  void compute_destinations() {
    std::size_t words = 0;
    for (const Blocks& r : ranges_) {
      for (std::size_t b = r.first; b < r.last; ++b) {
        dest_[b] = static_cast<uint32_t>(words);
        words += static_cast<std::size_t>(std::popcount(live_[b]));
      }
    }
    live_words_ = words;
  }

  // Where the live object starting at `word` goes: after every live word that
  // precedes it.
  std::byte* new_address(std::size_t word) const {
    const uint64_t below = (uint64_t{1} << (word % 64)) - 1;
    const std::size_t to = dest_[word / 64] + static_cast<std::size_t>(std::popcount(live_[word / 64] & below));
    return heap_.old_begin_ + to * 8;
  }

  void adjust_slot(uintptr_t* slot) const {
    std::size_t word;
    if (word_of(*slot, word)) *slot = reinterpret_cast<uintptr_t>(new_address(word));
  }

  template <typename F>
  void for_each_marked(std::size_t block, F&& f) const {
    for (uint64_t bits = begin_[block]; bits; bits &= bits - 1)
      f(block * 64 + static_cast<std::size_t>(std::countr_zero(bits)));
  }

  void adjust() {
    for (uintptr_t* slot : roots_) adjust_slot(slot);
    std::vector<Blocks> chunks;
    for (const Blocks& r : ranges_)
      for (std::size_t b = r.first; b < r.last; b += kBlockChunk)
        chunks.push_back({b, std::min(b + kBlockChunk, r.last)});
    std::atomic<std::size_t> next{0};
    parallel([&](unsigned) {
      for (std::size_t i; (i = next.fetch_add(1, std::memory_order_relaxed)) < chunks.size();) {
        for (std::size_t b = chunks[i].first; b < chunks[i].last; ++b) {
          for_each_marked(b, [&](std::size_t word) {
            auto* o = reinterpret_cast<Object*>(base_ + word * 8);
            for_each_ref_slot(o, o->mt(mt_base_), mt_base_, [&](uintptr_t* slot) { adjust_slot(slot); });
          });
        }
      }
    });
  }

  // --- compact ---------------------------------------------------------------

  void compact() {
    std::byte* const new_top = heap_.old_begin_ + live_words_ * 8;
    if (new_top > heap_.old_top_) KIT_ASAN_UNPOISON(heap_.old_top_, static_cast<std::size_t>(new_top - heap_.old_top_));
    // The dense prefix: leading blocks of the old generation in which every
    // word is live. Nothing before the first dead word moves, and the card
    // crossing entries recorded for those objects (and for the cards an object
    // starting there reaches into) are still right, so the walk starts after it.
    std::size_t dense = 0;
    if (!ranges_.empty() && ranges_[0].first == 0)
      while (dense < ranges_[0].last && live_[dense] == ~uint64_t{0}) ++dense;
    // In address order every object moves down (or stays), onto memory that
    // holds nothing still to be moved.
    for (const Blocks& r : ranges_) {
      for (std::size_t b = r.first == 0 ? dense : r.first; b < r.last; ++b) {
        for_each_marked(b, [&](std::size_t word) {
          std::byte* from = base_ + word * 8;
          std::byte* to = new_address(word);
          const std::size_t size = align8(object_size(reinterpret_cast<Object*>(from), mt_base_));
          if (to != from) {
            std::memmove(to, from, size);
            heap_.stats_.bytes_copied += size;
            ++heap_.stats_.objects_copied;
          }
          heap_.record_old_object(to, size);
        });
      }
    }
  }

  void finish() {
    for (const Blocks& r : ranges_) {
      std::memset(begin_ + r.first, 0, (r.last - r.first) * sizeof(uint64_t));
      std::memset(live_ + r.first, 0, (r.last - r.first) * sizeof(uint64_t));
    }

    std::byte* const old_top = heap_.old_top_;
    std::byte* const new_top = heap_.old_begin_ + live_words_ * 8;
    heap_.old_top_ = new_top;
    // No young objects left: no card needs to be remembered.
    std::byte* const high = std::max(old_top, new_top);
    std::memset(heap_.barrier_.cards, 0,
                (static_cast<std::size_t>(high - heap_.old_begin_) + (1u << kCardShift) - 1) >> kCardShift);
    if (new_top < old_top) {
      const auto freed = static_cast<std::size_t>(old_top - new_top);
      if (heap_.options_.poison) {
        std::memset(new_top, kPoisonByte, freed);
        KIT_ASAN_POISON(new_top, freed);
        heap_.old_poisoned_ = std::max(heap_.old_poisoned_, static_cast<std::size_t>(old_top - heap_.old_begin_));
      } else if (freed > kReleaseThreshold) {
        // Give the pages back to the OS, keeping some for the next promotions.
        const auto from = (reinterpret_cast<uintptr_t>(new_top) + kReleaseThreshold / 2) & ~uintptr_t{4095};
        const auto to = reinterpret_cast<uintptr_t>(old_top) & ~uintptr_t{4095};
        if (to > from) ::madvise(reinterpret_cast<void*>(from), to - from, MADV_DONTNEED);
      }
    }

    heap_.stats_.bytes_allocated += heap_.eden_used();
    heap_.poison(heap_.survivor_[heap_.from_], heap_.survivor_used());
    heap_.survivor_top_ = heap_.survivor_[heap_.from_].begin;
    heap_.unpoison(heap_.survivor_[heap_.from_]);
    if (heap_.options_.poison) {
      heap_.poison(heap_.eden_[heap_.eden_index_], heap_.eden_used());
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
  std::byte* const base_;
  uint64_t* begin_ = nullptr;  // bit per word: a marked object starts here
  uint64_t* live_ = nullptr;   // bit per word: part of a marked object
  uint32_t* dest_ = nullptr;   // per block: live words before it
  std::vector<Blocks> ranges_;
  std::size_t live_words_ = 0;
  std::vector<uintptr_t*> roots_;
  std::array<double, 4> phase_ms_{};  // mark, destinations, adjust, compact (for the GC log)
};

void Heap::mark_compact() {
  const std::size_t work = old_used() + eden_used() + survivor_used();
  MarkCompactor(*this, threads_for(work)).run();
}

}  // namespace kit
