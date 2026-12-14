#pragma once

// Internals shared by the collector's translation units: heap walking, the GC
// worker threads and the work lists they share.

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "runtime/object.h"

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#define KIT_ASAN_POISON(p, n) ASAN_POISON_MEMORY_REGION((p), (n))
#define KIT_ASAN_UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION((p), (n))
#else
#define KIT_ASAN_POISON(p, n) ((void)(p), (void)(n))
#define KIT_ASAN_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

namespace kit {

// --- heap walking ------------------------------------------------------------

// Fillers cover the gaps GC allocation buffers leave behind, so that spaces
// can be walked object by object. A one-word gap is just its header word; a
// longer one keeps its size in the second word. Their `mt_off`s name no
// MethodTable (runtime/object.h).
inline bool is_filler(const Object* o) { return o->mt_off() <= kFillerOff; }

inline void write_filler(std::byte* p, std::size_t size) {
  if (size == 0) return;
  auto* o = reinterpret_cast<Object*>(p);
  if (size == 8) {
    o->header_word = kFillerWordOff;
  } else {
    o->header_word = kFillerOff;
    o->store<uint64_t>(8, size);
  }
}

// Size of an object or filler.
inline std::size_t walk_size(const Object* o, const std::byte* mt_base) {
  if (o->mt_off() == kFillerWordOff) return 8;
  if (o->mt_off() == kFillerOff) return o->load<uint64_t>(8);
  return align8(object_size(o, mt_base));
}

// Calls f for the ref slots of elements [begin, end) of a struct array: the element's runs at its stride.
template <typename F>
void for_each_struct_elem_ref(ArrayObject* a, const MethodTable* mt, const std::byte* mt_base, uint32_t begin,
                              uint32_t end, F&& f) {
  const std::span<const GcRun> runs = mt->ref_runs.span(mt_base);
  for (uint32_t i = begin; i < end; ++i) {
    std::byte* elem = a->data() + static_cast<std::size_t>(i) * mt->component_size;
    for (const GcRun& run : runs) {
      auto* slots = reinterpret_cast<uintptr_t*>(elem + run.offset);
      for (uint32_t k = 0; k < run.count; ++k) f(slots + k);
    }
  }
}

// Calls f(uintptr_t* slot) for every ref slot of `o`.
template <typename F>
void for_each_ref_slot(Object* o, const MethodTable* mt, const std::byte* mt_base, F&& f) {
  if (mt->kind == ObjectKind::Array) {
    auto* a = static_cast<ArrayObject*>(o);
    if (mt->element_kind == TypeKind::Ref) {
      auto* slots = reinterpret_cast<uintptr_t*>(a->data());
      for (uint32_t i = 0; i < a->length; ++i) f(slots + i);
    } else if (!mt->ref_runs.empty()) {
      for_each_struct_elem_ref(a, mt, mt_base, 0, a->length, f);
    }
    return;
  }
  for (const GcRun& run : mt->ref_runs.span(mt_base)) {
    auto* slots = reinterpret_cast<uintptr_t*>(o->bytes() + run.offset);
    for (uint32_t i = 0; i < run.count; ++i) f(slots + i);
  }
}

// Calls f for the ref slots of `o` that lie in [lo, hi).
template <typename F>
void for_each_ref_slot_in(Object* o, const std::byte* mt_base, const std::byte* lo, const std::byte* hi, F&& f) {
  const MethodTable* mt = o->mt(mt_base);
  auto clip = [&](std::byte* first, std::size_t count) {
    auto* begin = reinterpret_cast<uintptr_t*>(first);
    auto* end = begin + count;
    auto* l = reinterpret_cast<uintptr_t*>(const_cast<std::byte*>(lo));
    auto* h = reinterpret_cast<uintptr_t*>(const_cast<std::byte*>(hi));
    if (begin < l) begin = l;
    if (end > h) end = h;
    for (; begin < end; ++begin) f(begin);
  };
  if (mt->kind == ObjectKind::Array) {
    auto* a = static_cast<ArrayObject*>(o);
    if (mt->element_kind == TypeKind::Ref) {
      clip(a->data(), a->length);
    } else if (!mt->ref_runs.empty() && a->length > 0 && hi > a->data()) {
      // The elements that overlap [lo, hi), then each of their slots inside it.
      const std::size_t stride = mt->component_size;
      const std::byte* data = a->data();
      const std::size_t first = lo > data ? static_cast<std::size_t>(lo - data) / stride : 0;
      const std::size_t last = std::min<std::size_t>(a->length, (static_cast<std::size_t>(hi - data) + stride - 1) / stride);
      for_each_struct_elem_ref(a, mt, mt_base, static_cast<uint32_t>(std::min<std::size_t>(first, a->length)),
                               static_cast<uint32_t>(last), [&](uintptr_t* slot) {
                                 if (reinterpret_cast<const std::byte*>(slot) >= lo &&
                                     reinterpret_cast<const std::byte*>(slot) < hi)
                                   f(slot);
                               });
    }
    return;
  }
  for (const GcRun& run : mt->ref_runs.span(mt_base)) clip(o->bytes() + run.offset, run.count);
}

// Ref slots are read and written with relaxed atomics: two workers may reach
// the same slot's object, though never write different values to one slot.
inline uintptr_t load_slot(uintptr_t* slot) { return std::atomic_ref(*slot).load(std::memory_order_relaxed); }
inline void store_slot(uintptr_t* slot, uintptr_t v) { std::atomic_ref(*slot).store(v, std::memory_order_relaxed); }

// --- worker threads ----------------------------------------------------------

// The GC's worker threads. run(n, f) calls f(0) on the calling thread and
// f(1) .. f(n-1) on workers, and returns when all are done.
class GcWorkers {
 public:
  explicit GcWorkers(unsigned count);  // count includes the calling thread
  ~GcWorkers();
  GcWorkers(const GcWorkers&) = delete;
  GcWorkers& operator=(const GcWorkers&) = delete;

  unsigned count() const { return static_cast<unsigned>(threads_.size()) + 1; }
  void run(unsigned n, const std::function<void(unsigned)>& f);

 private:
  void loop(unsigned id);

  std::mutex mutex_;
  std::condition_variable start_, done_;
  const std::function<void(unsigned)>* job_ = nullptr;
  unsigned active_ = 0;   // workers taking part in the current job
  unsigned running_ = 0;  // of which have not finished
  uint64_t generation_ = 0;
  bool stop_ = false;
  std::vector<std::thread> threads_;
};

// Work shared by `n` workers: each pushes to and pops from a local stack, and
// hands part of it over when another worker has run out. pop() returns false
// once every worker is out of work, so all n must keep calling it until then.
template <typename Item>
class WorkList {
 public:
  explicit WorkList(unsigned n) : n_(n) {}

  void push(std::vector<Item>& local, Item item) {
    local.push_back(item);
    if (n_ > 1 && local.size() >= 2 && hungry_.load(std::memory_order_relaxed) > 0) {
      const std::size_t half = local.size() / 2;
      {
        std::lock_guard lock(mutex_);
        shared_.insert(shared_.end(), local.begin(), local.begin() + static_cast<std::ptrdiff_t>(half));
      }
      local.erase(local.begin(), local.begin() + static_cast<std::ptrdiff_t>(half));
      ready_.notify_all();
    }
  }

  bool pop(std::vector<Item>& local, Item& out) {
    if (local.empty() && !refill(local)) return false;
    out = local.back();
    local.pop_back();
    return true;
  }

 private:
  bool refill(std::vector<Item>& local) {
    if (n_ == 1) return false;
    std::unique_lock lock(mutex_);
    ++idle_;
    hungry_.fetch_add(1, std::memory_order_relaxed);
    for (;;) {
      if (done_) return false;
      if (!shared_.empty()) {
        const std::size_t take = std::min<std::size_t>(shared_.size(), 64);
        local.assign(shared_.end() - static_cast<std::ptrdiff_t>(take), shared_.end());
        shared_.resize(shared_.size() - take);
        --idle_;
        hungry_.fetch_sub(1, std::memory_order_relaxed);
        return true;
      }
      if (idle_ == n_) {
        done_ = true;
        ready_.notify_all();
        return false;
      }
      ready_.wait(lock);
    }
  }

  const unsigned n_;
  std::mutex mutex_;
  std::condition_variable ready_;
  std::vector<Item> shared_;
  unsigned idle_ = 0;
  bool done_ = false;
  std::atomic<unsigned> hungry_{0};
};

// An object to scan, from element `begin` for a large ref array.
struct ScanItem {
  Object* object;
  uint32_t begin;
};
inline constexpr uint32_t kArrayChunk = 1024;  // elements per ScanItem

// Pushes the items that cover the refs of `o`.
inline void push_object(WorkList<ScanItem>& list, std::vector<ScanItem>& local, Object* o, const MethodTable* mt) {
  if (!mt->has_refs()) return;
  if (mt->kind == ObjectKind::Array) {
    const uint32_t length = static_cast<ArrayObject*>(o)->length;
    for (uint32_t i = 0; i < length; i += kArrayChunk) list.push(local, {o, i});
    return;
  }
  list.push(local, {o, 0});
}

template <typename F>
void for_each_ref_slot(const ScanItem& item, const MethodTable* mt, const std::byte* mt_base, F&& f) {
  if (mt->kind == ObjectKind::Array) {
    auto* a = static_cast<ArrayObject*>(item.object);
    const uint32_t end = a->length - item.begin > kArrayChunk ? item.begin + kArrayChunk : a->length;
    if (mt->element_kind != TypeKind::Ref) {
      for_each_struct_elem_ref(a, mt, mt_base, item.begin, end, f);
      return;
    }
    auto* slots = reinterpret_cast<uintptr_t*>(a->data());
    for (uint32_t i = item.begin; i < end; ++i) f(slots + i);
    return;
  }
  for_each_ref_slot(item.object, mt, mt_base, f);
}

}  // namespace kit
