#pragma once

// GC v1: a precise, moving, semi-space copying collector (Cheney) with bump
// allocation. See docs/memory.md §5.
//
// Roots:
//   - every registered Task: for each frame, the ref slots named by the
//     frame's RefMap (derived from the function's register types)
//   - C++ Handles (see HandleScope / Handle below)
// Image objects (string literals) live in a separate non-moving area that is
// never scanned (it contains no refs into the GC heap).
//
// A collection happens only inside an allocation, so a raw Object* stays
// valid until the next allocation. Runtime code that holds a ref across an
// allocation must keep it in a Handle.

#include <cassert>
#include <cstddef>
#include <cstring>
#include <cstdint>
#include <deque>
#include <memory>
#include <string_view>
#include <vector>

#include "runtime/object.h"
#include "vm/task.h"

namespace kit {

#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
inline constexpr bool kPoisonByDefault = true;
#else
inline constexpr bool kPoisonByDefault = false;
#endif

struct HeapOptions {
  std::size_t initial_size = std::size_t{1} << 20;  // bytes per semi-space
  std::size_t max_size = std::size_t{1} << 30;      // limit per semi-space (live data must fit)
  // Collect at every allocation. Also enabled by the environment variable
  // KIT_GC_STRESS=1.
  bool stress = false;
  // Whether KIT_GC_STRESS=1 may turn `stress` on. Off for heaps that are an
  // implementation detail, such as the one kitc runs in (src/compile.cpp).
  bool stress_from_env = true;
  // After each collection overwrite from-space with kPoisonByte (and, under
  // ASan, mark it unaddressable) so stale pointers crash loudly. On by
  // default in debug and sanitizer builds.
  bool poison = kPoisonByDefault;
};

struct HeapStats {
  uint64_t collections = 0;
  uint64_t bytes_copied = 0;      // total over all collections
  uint64_t objects_copied = 0;
  uint64_t bytes_allocated = 0;   // GC heap only (not image objects)
  uint64_t objects_allocated = 0;
  std::size_t capacity = 0;       // current semi-space size
  std::size_t used = 0;           // bytes in use in the current semi-space
  std::size_t live_after_last_gc = 0;
};

inline constexpr unsigned char kPoisonByte = 0xDB;

class Heap {
 public:
  explicit Heap(HeapOptions options = {});
  ~Heap();
  Heap(const Heap&) = delete;
  Heap& operator=(const Heap&) = delete;

  // --- allocation (may collect; returns nullptr when out of memory) --------
  // Memory is zeroed: fields and elements start as 0 / 0.0 / false / null.
  Object* alloc_instance(const MethodTable* mt);
  ArrayObject* alloc_array(const MethodTable* mt, uint32_t length);
  ClosureObject* alloc_closure(const MethodTable* mt, uint32_t body_id, uint32_t num_captures);
  StringObject* alloc_string(const MethodTable* string_mt, std::string_view utf8);
  // Non-moving, never collected (stands in for the module image heap).
  StringObject* alloc_image_string(const MethodTable* string_mt, std::string_view utf8);
  ClosureObject* alloc_image_closure(const MethodTable* mt, uint32_t body_id);

  // Forces a full collection.
  void collect();

  // --- roots -------------------------------------------------------------
  void register_task(Task* t);
  void unregister_task(Task* t);
  // Module static-field blocks: `slots` must stay valid until unregistered.
  void register_roots(uint64_t* slots, const RefMap* ref_map);
  void unregister_roots(uint64_t* slots);

  // Inline JIT bump-pointer state (JitImpl reaches this through JitContext).
  struct AllocState {
    std::byte* top = nullptr;
    std::byte* limit = nullptr;
    uint64_t objects_allocated = 0;
  };

  // --- queries -------------------------------------------------------------
  bool in_heap(const void* p) const;   // inside the current semi-space's used part
  bool in_image(const void* p) const;
  HeapStats stats() const {
    HeapStats s = stats_;
    s.used = static_cast<std::size_t>(alloc_.top - current_.begin());
    s.bytes_allocated = stats_.bytes_allocated + static_cast<std::size_t>(alloc_.top - alloc_start_);
    s.objects_allocated = alloc_.objects_allocated;
    return s;
  }
  const HeapOptions& options() const { return options_; }
  bool stress() const { return options_.stress; }

  // The identity hash of `o` (0 for null), assigned on first use and kept in
  // the header, which the collector copies with the object. Values come from a
  // per-heap counter, so a program gets the same ones on every run; 0 marks an
  // object that has none yet.
  uint32_t identity_hash(Object* o) {
    if (!o) return 0;
    if (o->hash == 0) {
      uint32_t h = ++identity_count_ * 0x9E3779B1u;  // odd: spreads consecutive counts
      h ^= h >> 16;
      o->hash = h ? h : 1;
    }
    return o->hash;
  }

 private:
  friend struct JitImpl;
  friend class HandleScope;
  template <typename T>
  friend class Handle;

  struct Space {
    std::unique_ptr<std::byte[]> mem;
    std::size_t size = 0;
    std::size_t poisoned = 0;  // bytes at the start currently poisoned
    std::byte* begin() const { return mem.get(); }
  };

  std::byte* alloc_image(std::size_t size);
  std::byte* allocate(std::size_t size);  // aligned, zeroed; may collect
  // Collects into a semi-space of `capacity` bytes. Afterwards grows if the
  // live data plus `request` does not leave enough headroom.
  void collect_for(std::size_t request);
  void evacuate_all(std::size_t capacity);
  void visit_slot(void* slot);
  Object* evacuate(Object* o);
  void scan(Object* o);
  void poison(Space& s, std::size_t bytes);
  void unpoison(Space& s);
  Space make_space(std::size_t size);
  void release(Space& s);

  HeapOptions options_;
  uint32_t identity_count_ = 0;
  HeapStats stats_;
  Space current_, spare_;
  AllocState alloc_;
  std::byte* alloc_start_ = nullptr;  // alloc_.top right after init or GC flip

  // During a collection.
  std::byte* from_begin_ = nullptr;
  std::byte* from_end_ = nullptr;
  std::byte* copy_top_ = nullptr;

  struct RootBlock {
    uint64_t* slots;
    const RefMap* ref_map;
  };
  std::vector<Task*> tasks_;
  std::vector<RootBlock> root_blocks_;
  std::deque<Object*> handles_;  // stable addresses; truncated by HandleScope
  int scope_depth_ = 0;

  struct ImageChunk {
    std::unique_ptr<std::byte[]> mem;
    std::size_t size = 0, used = 0;
  };
  std::vector<ImageChunk> image_;
};

// A scope for Handles, like V8's HandleScope: handles created while it is
// the innermost scope are released when it ends.
class HandleScope {
 public:
  explicit HandleScope(Heap& heap) : heap_(heap), mark_(heap.handles_.size()) { ++heap_.scope_depth_; }
  ~HandleScope() {
    heap_.handles_.resize(mark_);
    --heap_.scope_depth_;
  }
  HandleScope(const HandleScope&) = delete;
  HandleScope& operator=(const HandleScope&) = delete;

 private:
  Heap& heap_;
  std::size_t mark_;
};

// A GC root held by C++ code. The GC updates the slot when it moves the
// object, so get() is always current. Must be created inside a HandleScope
// and not outlive it.
template <typename T>
class Handle {
 public:
  Handle(Heap& heap, T* obj) {
    assert(heap.scope_depth_ > 0 && "Handle created outside a HandleScope");
    heap.handles_.push_back(obj);
    slot_ = &heap.handles_.back();
  }
  T* get() const { return static_cast<T*>(*slot_); }
  T* operator->() const { return get(); }
  void set(T* obj) { *slot_ = obj; }

 private:
  Object** slot_;
};

// GC barrier hooks (docs/memory.md §5). Every load of a ref from a heap object
// (field.load.ref, array.load.ref, runtime code) goes through load_ref, and
// every store through store_ref; registers, frame slots and Handles hold plain
// addresses and need no barrier. Both hooks are no-ops in GC v1. The planned
// ZGC-style collector uses them for pointer colors: the load barrier checks the
// color bits of the loaded slot, takes a slow path (mark / relocate / remap) if
// they are stale, heals the slot and returns an uncolored address; the store
// barrier colors the value it writes. JIT code must emit the same barriers at
// the same places.
inline Object* load_barrier(Object* holder, void* slot, Object* value) {
  (void)holder;
  (void)slot;
  return value;
}

inline void write_barrier(Object* holder, void* slot, Object* value) {
  (void)holder;
  (void)slot;
  (void)value;
}

inline Object* load_ref(Object* holder, void* slot) {
  Object* value;
  std::memcpy(&value, slot, sizeof value);
  return load_barrier(holder, slot, value);
}

inline void store_ref(Object* holder, void* slot, Object* value) {
  write_barrier(holder, slot, value);
  std::memcpy(slot, &value, sizeof value);
}

}  // namespace kit
