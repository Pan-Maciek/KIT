#pragma once

// GC v2: a precise, moving, generational, stop-the-world collector with worker
// threads, shaped like the JVM's Parallel GC. See docs/internals/memory.md §5.
//
//   young generation   eden + two survivor spaces; bump allocation in eden;
//                      collected by a parallel copying scavenge (scavenge.cpp)
//   old generation     one contiguous bump-allocated area; collected, together
//                      with the young generation, by a parallel mark and a
//                      sliding compaction (mark_compact.cpp)
//   remembered set     a card table over the old generation, marked by the
//                      store barrier
//
// Roots (runtime/roots.h), and who owns them:
//   - registered sources and blocks: the VM registers each Task (for each frame,
//     the ref slots named by the frame's RefMap) and its globals, and holds the
//     RootRegistration for as long as the storage is live
//   - C++ Handles (see HandleScope / Handle below), owned by the heap
// Image objects (string literals, capture-free closures) live in a separate
// non-moving area that is never scanned (it contains no refs into the GC heap).
//
// Allocation: the heap owns every object; callers only borrow pointers. A
// collection happens only inside an allocation (or collect()), so a raw Object*
// stays valid until the next one. Code that holds a ref across an allocation
// must keep it in a root: a Handle, or a registered slot.
//
// The heap reads MethodTables but does not own them: the TypeTable that made
// them must outlive the heap (declare it first).

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "runtime/object.h"
#include "runtime/reservation.h"
#include "runtime/roots.h"

namespace kit {

#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
inline constexpr bool kPoisonByDefault = true;
#else
inline constexpr bool kPoisonByDefault = false;
#endif

struct HeapOptions {
  // Initial size of the young generation (eden and both survivor spaces),
  // clamped to a third of max_size. It grows with the old generation.
  std::size_t initial_size = std::size_t{4} << 20;
  // Limit on the whole heap, young and old generation together.
  std::size_t max_size = std::size_t{1} << 30;
  // Collect at every allocation (every 8th collection is a full one). Also
  // enabled by the environment variable KIT_GC_STRESS=1.
  bool stress = false;
  // Whether KIT_GC_STRESS=1 and KIT_LOG=gc may turn `stress` and `log` on. Off for
  // heaps that are an implementation detail, such as the one the compiler runs in.
  bool stress_from_env = true;
  // Print a line per collection to stderr (runtime/log.h; KIT_LOG=gc, `kit run --log gc`).
  bool log = false;
  // Overwrite evacuated memory with kPoisonByte (and, under ASan, mark it
  // unaddressable) so stale pointers crash loudly. Eden then alternates between
  // two areas, so that it stays poisoned until the next collection. On by
  // default in debug and sanitizer builds.
  bool poison = kPoisonByDefault;
  // Check the heap and the remembered set before every collection and abort on
  // a broken invariant. Always on in stress mode; also KIT_GC_VERIFY=1.
  bool verify = false;
  // GC worker threads, including the allocating one; 1 is a serial collector.
  // 0: one per hardware thread, at most 4 (or the environment variable
  // KIT_GC_THREADS).
  unsigned threads = 0;
  // A collection of fewer bytes than this runs on one thread.
  std::size_t parallel_threshold = std::size_t{512} << 10;
};

struct HeapStats {
  uint64_t collections = 0;  // young + full
  uint64_t young_collections = 0;
  uint64_t full_collections = 0;
  uint64_t bytes_copied = 0;  // copied or moved, over all collections
  uint64_t objects_copied = 0;
  uint64_t bytes_promoted = 0;  // young to old, by young collections
  uint64_t bytes_allocated = 0;  // GC heap only (not image objects)
  uint64_t objects_allocated = 0;
  uint64_t young_nanos = 0;  // total pause time
  uint64_t full_nanos = 0;
  uint64_t max_pause_nanos = 0;
  std::size_t capacity = 0;  // young generation + old generation, as currently sized
  std::size_t used = 0;      // bytes in use
  std::size_t old_used = 0;
  std::size_t live_after_last_gc = 0;
  std::size_t native_bytes = 0;  // still owned, charged against max_size
};

inline constexpr unsigned char kPoisonByte = 0xDB;
inline constexpr unsigned kCardShift = 9;  // 512-byte cards
inline constexpr unsigned kMaxTenuringThreshold = 7;

class GcWorkers;

class Heap {
 public:
  // `mt_base`: TypeTable::mt_base() of the table whose types get allocated; it
  // must outlive the heap.
  explicit Heap(const std::byte* mt_base, HeapOptions options = {});
  ~Heap();
  Heap(const Heap&) = delete;
  Heap& operator=(const Heap&) = delete;

  // --- allocation (may collect; returns nullptr when out of memory) --------
  // Memory is zeroed: fields and elements start as 0 / 0.0 / false / null.
  Object* alloc_instance(const MethodTable* mt);
  NativeBufferObject* alloc_native_buffer(const MethodTable* mt, std::size_t size, bool mapped = false);
  // Borrow until close or the next collection. A closed buffer has a null
  // data pointer; even an open zero-length buffer has a non-null one.
  std::span<uint8_t> native_bytes(const NativeBufferObject* buffer) const;
  void close_native_buffer(NativeBufferObject* buffer);
  ArrayObject* alloc_array(const MethodTable* mt, uint32_t length);
  // An instance of a class with an inline array (`mt->component_size > 0`): the fixed fields, the count and
  // `length` elements in one object, all zeroed apart from the count. nullptr when it does not fit the heap.
  Object* alloc_inline(const MethodTable* mt, uint32_t length);
  ClosureObject* alloc_closure(const MethodTable* mt, uint32_t body_id, uint32_t num_captures);
  // `utf8` must not point into the GC heap: the allocation may move it.
  StringObject* alloc_string(const MethodTable* string_mt, std::string_view utf8);
  // Non-moving, never collected (stands in for the module image heap): valid as
  // long as the heap, with no rooting. These objects are not scanned, so they
  // must never be made to refer to a GC-heap object.
  StringObject* alloc_image_string(const MethodTable* string_mt, std::string_view utf8);
  ClosureObject* alloc_image_closure(const MethodTable* mt, uint32_t body_id);
  // An image array of `length` zeroed elements (the `entries` of an immortal class). It is never scanned: its
  // elements must not be GC-heap objects.
  ArrayObject* alloc_image_array(const MethodTable* mt, uint32_t length);
  // The `count` instances of an immortal class (docs/internals/ir.md, Immortal classes), align8(mt->base_size) apart, zeroed
  // apart from their headers, non-moving and never collected. A ref-free class goes to the image area; one with ref
  // fields to the immortal arena, and the caller must register those slots with roots().
  std::byte* alloc_immortal_instances(const MethodTable* mt, uint32_t count);

  // Objects made elsewhere, in memory that outlives the heap, count as image objects too.
  void add_image(std::span<const std::byte> objects) { external_image_ = objects; }
  // Whether a heap with these options collects at every allocation.
  static bool stresses(const HeapOptions& options);

  // Forces a full collection: everything live ends up in the old generation.
  void collect();
  // Forces a young collection.
  void collect_young();
  // Ends the GC worker threads; the next collection starts them again. For fork.
  void stop_workers();

  // --- barriers ------------------------------------------------------------
  // Every store of a ref into a heap object goes through here (JIT code emits
  // the same card mark, see BarrierState). Registers, frame slots, statics and
  // Handles are roots and need no barrier.
  void store_ref(Object* holder, void* slot, Object* value) {
    (void)holder;
    const uintptr_t off = reinterpret_cast<uintptr_t>(slot) - barrier_.old_begin;
    if (off < barrier_.old_span) barrier_.cards[off >> kCardShift] = 1;
    std::memcpy(slot, &value, sizeof value);
  }

  // The barrier for a bulk store of refs into `[slots, slots + size)`, which lies inside one object.
  void mark_cards(const void* slots, std::size_t size) {
    const uintptr_t off = reinterpret_cast<uintptr_t>(slots) - barrier_.old_begin;
    if (size == 0 || off >= barrier_.old_span) return;
    std::memset(barrier_.cards + (off >> kCardShift), 1, ((off + size - 1) >> kCardShift) - (off >> kCardShift) + 1);
  }

  // What the store barrier needs; constant for the life of the heap.
  struct BarrierState {
    uintptr_t old_begin = 0;
    uintptr_t old_span = 0;  // bytes reserved for the old generation
    uint8_t* cards = nullptr;
  };
  BarrierState barrier() const { return barrier_; }

  // --- roots -------------------------------------------------------------
  RootRegistry& roots() { return root_registry_; }

  // Inline JIT bump-pointer state (JitImpl reaches this through JitContext):
  // the free part of eden.
  struct AllocState {
    std::byte* top = nullptr;
    std::byte* limit = nullptr;
    uint64_t objects_allocated = 0;
  };

  // --- queries -------------------------------------------------------------
  bool in_heap(const void* p) const;  // inside a used part of the GC heap
  bool in_old(const void* p) const;   // inside the used part of the old generation
  bool in_image(const void* p) const;
  bool in_immortal(const void* p) const;  // inside the arena of ref-bearing immortal instances
  HeapStats stats() const;
  const HeapOptions& options() const { return options_; }
  bool stress() const { return options_.stress; }

 private:
  friend struct JitImpl;
  friend class HandleScope;
  template <typename T>
  friend class Handle;
  friend class Scavenger;
  friend class MarkCompactor;

  // A part of the young generation.
  struct Area {
    std::byte* begin = nullptr;
    std::size_t reserved = 0;
    std::size_t poisoned = 0;  // bytes at the start currently poisoned
  };

  // The header of a new object of type `mt`.
  uint64_t header_for(const MethodTable* mt) const {
    assert(mt_base_ + mt->mt_off == reinterpret_cast<const std::byte*>(mt) && "MethodTable of another TypeTable");
    return Object::make_header(mt->mt_off);
  }
  std::byte* alloc_image(std::size_t size);
  std::byte* allocate(std::size_t size);      // aligned, zeroed; may collect
  std::byte* allocate_old(std::size_t size);  // large objects
  // The collection an allocation that does not fit in eden asks for.
  void collect_for_eden();
  void scavenge();      // scavenge.cpp
  void mark_compact();  // mark_compact.cpp
  void full_gc();
  void young_gc();
  void after_gc(uint64_t nanos, bool full);
  void resize_young();
  void set_young_size(std::size_t size);
  bool over_limit(std::size_t request = 0) const {
    return old_used() + request + young_size_ + stats_.native_bytes > options_.max_size;
  }
  void release_native(std::size_t index);
  void gather_roots(std::vector<uintptr_t*>& out) const;
  // Records where old objects start, for card scanning.
  void record_old_object(const std::byte* p, std::size_t size);
  unsigned threads_for(std::size_t bytes);
  GcWorkers& workers();
  void verify();

  void poison(Area& a, std::size_t bytes);
  void unpoison(Area& a);

  std::size_t old_used() const { return static_cast<std::size_t>(old_top_ - old_begin_); }
  std::size_t eden_used() const { return static_cast<std::size_t>(alloc_.top - eden_[eden_index_].begin); }
  std::size_t survivor_used() const { return static_cast<std::size_t>(survivor_top_ - survivor_[from_].begin); }

  HeapOptions options_;
  const std::byte* const mt_base_;  // decodes object headers
  HeapStats stats_;
  AllocState alloc_;
  BarrierState barrier_;

  // One reservation: [ old generation | survivor 0 | survivor 1 | eden 0 | eden 1 ].
  // The old generation comes first, so that sliding compaction only ever moves
  // objects downwards.
  Reservation memory_;
  Reservation cards_;     // one byte per card of the old generation
  Reservation crossing_;  // per card: offset in words of the object covering its first byte
  // Side tables of the full collection (and the verifier), allocated on first use.
  Reservation begin_bits_, live_bits_, block_dest_;

  std::byte* old_begin_ = nullptr;
  std::byte* old_top_ = nullptr;
  std::size_t old_poisoned_ = 0;  // nothing is poisoned beyond this offset
  std::size_t old_trigger_ = 0;      // run a full collection when old_used() passes this
  std::size_t old_min_trigger_ = 0;

  Area survivor_[2];
  Area eden_[2];  // eden_[1] is only used when poisoning
  std::byte* young_begin_ = nullptr;
  int from_ = 0;  // the survivor space holding objects
  int eden_index_ = 0;
  std::byte* survivor_top_ = nullptr;  // end of the objects in survivor_[from_]

  std::size_t young_size_ = 0, young_initial_ = 0, young_max_ = 0;
  std::size_t eden_size_ = 0, survivor_size_ = 0;
  unsigned tenuring_threshold_ = kMaxTenuringThreshold;
  uint64_t stress_count_ = 0;
  unsigned max_threads_ = 1;
  std::unique_ptr<GcWorkers> workers_;

  // Not roots. After workers join, collectors update live owners and clear
  // dead ones. Null-owner entries are the deferred free queue for after_gc.
  // `calloc`ed bytes, or `mapped` bytes of their own mapping.
  struct NativeDeleter {
    std::size_t mapped = 0;
    void operator()(uint8_t* p) const;
  };
  struct NativeAllocation {
    NativeBufferObject* owner;
    std::unique_ptr<uint8_t, NativeDeleter> data;
    std::size_t size;
  };
  std::vector<NativeAllocation> native_;
  RootRegistry root_registry_;
  std::deque<Object*> handles_;  // stable addresses; truncated by HandleScope
  int scope_depth_ = 0;

  struct ImageChunk {
    std::unique_ptr<std::byte[]> mem;
    std::size_t size = 0, used = 0;
  };
  static std::byte* bump(std::vector<ImageChunk>& chunks, std::size_t size);
  static bool contains(const std::vector<ImageChunk>& chunks, const void* p);
  std::vector<ImageChunk> image_;
  std::span<const std::byte> external_image_;
  std::vector<ImageChunk> immortal_;  // ref-bearing immortal instances: writable, their ref slots are roots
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

// The load barrier hook (docs/internals/memory.md §5): every load of a ref from a heap
// object (field.load.ref, array.load.ref, runtime code) goes through load_ref.
// It is a no-op in this stop-the-world collector; a concurrent one would test
// color bits here. JIT code has the matching hook.
inline Object* load_barrier(Object* holder, void* slot, Object* value) {
  (void)holder;
  (void)slot;
  return value;
}

inline Object* load_ref(Object* holder, void* slot) {
  Object* value;
  std::memcpy(&value, slot, sizeof value);
  return load_barrier(holder, slot, value);
}

}  // namespace kit
