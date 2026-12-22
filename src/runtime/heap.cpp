// The heap: spaces, allocation, roots, sizing policy and the verifier. The two
// collections are in scavenge.cpp (young) and mark_compact.cpp (full).

#include "runtime/heap.h"

#include <sys/mman.h>

#include <sys/mman.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

#include "runtime/gc.h"
#include "runtime/log.h"

namespace kit {

namespace {

bool env_flag(const char* name) {
  const char* e = std::getenv(name);
  return e && std::string_view(e) == "1";
}

constexpr std::size_t kImageChunkSize = 64 * 1024;
constexpr std::size_t kPageSize = 4096;
constexpr std::size_t kMinHeap = 4096;
constexpr std::size_t kMaxHeap = std::size_t{16} << 30;  // old offsets in words fit in 32 bits
constexpr std::size_t kDefaultMaxYoung = std::size_t{64} << 20;
constexpr unsigned kMaxThreads = 64;
// More buys little wall time for much more CPU time.
constexpr unsigned kDefaultMaxThreads = 4;
constexpr uint64_t kStressFullInterval = 8;

std::size_t page_up(std::size_t n) { return (n + kPageSize - 1) & ~(kPageSize - 1); }

[[noreturn]] void gc_fatal(const char* what) {
  std::fprintf(stderr, "kit: GC: %s\n", what);
  std::abort();
}

unsigned thread_count(unsigned requested) {
  if (requested == 0) {
    if (const char* e = std::getenv("KIT_GC_THREADS")) requested = static_cast<unsigned>(std::strtoul(e, nullptr, 10));
  }
  if (requested == 0) requested = std::min(std::thread::hardware_concurrency(), kDefaultMaxThreads);
  return std::clamp(requested, 1u, kMaxThreads);
}

}  // namespace

Reservation::Reservation(std::size_t size) : size_(page_up(size)) {
  void* p = ::mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) gc_fatal("cannot reserve memory");
  mem_ = static_cast<std::byte*>(p);
}

Reservation::~Reservation() {
  if (mem_) ::munmap(mem_, size_);
}

Reservation& Reservation::operator=(Reservation&& o) noexcept {
  std::swap(mem_, o.mem_);
  std::swap(size_, o.size_);
  return *this;
}

bool Heap::stresses(const HeapOptions& options) {
  return options.stress || (options.stress_from_env && env_flag("KIT_GC_STRESS"));
}

Heap::Heap(const std::byte* mt_base, HeapOptions options) : options_(options), mt_base_(mt_base) {
  options_.stress = stresses(options_);
  if (options_.stress_from_env && log::from_env().gc) options_.log = true;
  if (options_.stress || env_flag("KIT_GC_VERIFY")) options_.verify = true;
  options_.max_size = std::clamp(align8(std::min(options_.max_size, kMaxHeap)), kMinHeap, kMaxHeap);
  options_.initial_size = std::clamp(align8(std::min(options_.initial_size, kMaxHeap)), kMinHeap, options_.max_size);
  max_threads_ = thread_count(options_.threads);

  young_max_ = align8(std::min(options_.max_size / 3, std::max(options_.initial_size, kDefaultMaxYoung)));
  young_initial_ = std::min(options_.initial_size, young_max_);

  const std::size_t survivor_reserve = page_up(young_max_ / 10 + kPageSize);
  const std::size_t eden_reserve = page_up(young_max_);
  // A young collection promotes without a failure path, and a full one slides
  // everything into the old generation: reserve room for both beyond max_size.
  const std::size_t old_reserve = page_up(options_.max_size + 4 * eden_reserve + (std::size_t{4} << 20));
  const int edens = options_.poison ? 2 : 1;
  memory_ = Reservation(old_reserve + 2 * survivor_reserve + static_cast<std::size_t>(edens) * eden_reserve);
  cards_ = Reservation(old_reserve >> kCardShift);
  crossing_ = Reservation((old_reserve >> kCardShift) * sizeof(uint32_t));

  old_begin_ = old_top_ = memory_.begin();
  std::byte* p = old_begin_ + old_reserve;
  young_begin_ = p;
  for (Area& s : survivor_) {
    s = {p, survivor_reserve, 0};
    p += survivor_reserve;
  }
  for (int i = 0; i < edens; ++i) {
    eden_[i] = {p, eden_reserve, 0};
    p += eden_reserve;
  }
  barrier_ = {reinterpret_cast<uintptr_t>(old_begin_), old_reserve, cards_.as<uint8_t>()};

  set_young_size(young_initial_);
  survivor_top_ = survivor_[from_].begin;
  alloc_.top = eden_[0].begin;
  alloc_.limit = alloc_.top + eden_size_;
  old_min_trigger_ = std::max<std::size_t>(16 * young_initial_, std::size_t{64} << 10);
  old_trigger_ = old_min_trigger_;
}

Heap::~Heap() {
  // The shadow must not outlive the mapping. Only what was poisoned: touching
  // the shadow of the whole reservation is far too slow.
  for (Area& a : survivor_) unpoison(a);
  for (Area& a : eden_) unpoison(a);
  KIT_ASAN_UNPOISON(old_begin_, old_poisoned_);
}

void Heap::set_young_size(std::size_t size) {
  young_size_ = size;
  survivor_size_ = (size / 10) & ~std::size_t{7};
  eden_size_ = size - 2 * survivor_size_;
}

void Heap::poison(Area& a, std::size_t bytes) {
  if (!options_.poison || bytes == 0) return;
  std::memset(a.begin, kPoisonByte, bytes);
  KIT_ASAN_POISON(a.begin, bytes);
  a.poisoned = std::max(a.poisoned, bytes);
}

void Heap::unpoison(Area& a) {
  if (a.poisoned == 0) return;
  KIT_ASAN_UNPOISON(a.begin, a.poisoned);
  a.poisoned = 0;
}

// --- allocation --------------------------------------------------------------

std::byte* Heap::allocate(std::size_t size) {
  size = align8(size);
  // Objects that would fill much of eden go straight to the old generation.
  if (size > eden_size_ || size > std::max<std::size_t>(eden_size_ / 2, 2048)) return allocate_old(size);
  if (options_.stress || static_cast<std::size_t>(alloc_.limit - alloc_.top) < size) {
    collect_for_eden();
    if (over_limit() || static_cast<std::size_t>(alloc_.limit - alloc_.top) < size) return nullptr;
  }
  std::byte* p = alloc_.top;
  alloc_.top += size;
  std::memset(p, 0, size);
  ++alloc_.objects_allocated;
  return p;
}

std::byte* Heap::allocate_old(std::size_t size) {
  if (options_.stress || over_limit(size) || old_used() + size > old_trigger_) {
    full_gc();
    if (over_limit(size)) return nullptr;
    // The object counts towards the next trigger.
    old_trigger_ = std::max(old_trigger_, 2 * (old_used() + size));
  }
  std::byte* p = old_top_;
  old_top_ += size;
  KIT_ASAN_UNPOISON(p, size);
  std::memset(p, 0, size);
  record_old_object(p, size);
  stats_.bytes_allocated += size;
  ++alloc_.objects_allocated;
  return p;
}

void Heap::record_old_object(const std::byte* p, std::size_t size) {
  const auto off = static_cast<std::size_t>(p - old_begin_);
  constexpr std::size_t kCard = std::size_t{1} << kCardShift;
  auto* crossing = crossing_.as<uint32_t>();
  for (std::size_t c = (off + kCard - 1) >> kCardShift; (c << kCardShift) < off + size; ++c)
    crossing[c] = static_cast<uint32_t>(off / 8);
}

Object* Heap::alloc_instance(const MethodTable* mt) {
  std::byte* p = allocate(mt->base_size);
  if (!p) return nullptr;
  auto* o = reinterpret_cast<Object*>(p);
  o->header_word = header_for(mt);
  return o;
}

void Heap::NativeDeleter::operator()(uint8_t* p) const {
  if (mapped) munmap(p, mapped);
  else std::free(p);
}

NativeBufferObject* Heap::alloc_native_buffer(const MethodTable* mt, std::size_t size, bool mapped) {
  if (!mt || !mt->is_native_buffer || size > options_.max_size) return nullptr;
  // Allocate the wrapper before reserving native bytes. A retrying full GC
  // must see it, but it does not own anything until registration succeeds.
  HandleScope scope(*this);
  Handle<NativeBufferObject> owner(*this, static_cast<NativeBufferObject*>(alloc_instance(mt)));
  if (!owner.get()) return nullptr;
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (attempt) full_gc();
    if (over_limit(size)) continue;
    const std::size_t bytes = size ? size : 1;
    void* memory = mapped ? mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)
                          : std::calloc(bytes, 1);
    if (!memory || (mapped && memory == MAP_FAILED)) continue;
    native_.push_back({owner.get(), {static_cast<uint8_t*>(memory), NativeDeleter{mapped ? bytes : 0}}, size});
    owner->slot = native_.size();
    stats_.native_bytes += size;
    return owner.get();
  }
  return nullptr;
}

std::span<uint8_t> Heap::native_bytes(const NativeBufferObject* buffer) const {
  if (!buffer->slot) return {};
  const auto& allocation = native_[buffer->slot - 1];
  assert(allocation.owner == buffer);
  return {allocation.data.get(), allocation.size};
}

void Heap::release_native(std::size_t index) {
  stats_.native_bytes -= native_[index].size;
  if (index != native_.size() - 1) {
    native_[index] = std::move(native_.back());
    if (auto* moved = native_[index].owner) moved->slot = index + 1;
  }
  native_.pop_back();
}

void Heap::close_native_buffer(NativeBufferObject* buffer) {
  if (!buffer->slot) return;
  const auto index = buffer->slot - 1;
  assert(native_[index].owner == buffer);
  buffer->slot = 0;
  release_native(index);
}

ArrayObject* Heap::alloc_array(const MethodTable* mt, uint32_t length) {
  std::size_t size = array_size(mt->component_size, length);
  if (size > options_.max_size) return nullptr;
  std::byte* p = allocate(size);
  if (!p) return nullptr;
  auto* a = reinterpret_cast<ArrayObject*>(p);
  a->header_word = header_for(mt);
  a->length = length;
  return a;
}

Object* Heap::alloc_inline(const MethodTable* mt, uint32_t length) {
  const std::size_t size = align8(mt->base_size + std::size_t{mt->component_size} * length);
  if (size > options_.max_size) return nullptr;
  std::byte* p = allocate(size);
  if (!p) return nullptr;
  auto* o = reinterpret_cast<Object*>(p);
  o->header_word = header_for(mt);
  o->store<uint32_t>(mt->inline_len_off, length);
  return o;
}

ClosureObject* Heap::alloc_closure(const MethodTable* mt, uint32_t body_id, uint32_t num_captures) {
  std::size_t size = closure_size(num_captures);
  if (size > options_.max_size) return nullptr;
  std::byte* p = allocate(size);
  if (!p) return nullptr;
  auto* c = reinterpret_cast<ClosureObject*>(p);
  c->header_word = header_for(mt);
  c->body_id = body_id;
  c->num_captures = num_captures;
  return c;
}

StringObject* Heap::alloc_string(const MethodTable* string_mt, std::string_view utf8) {
  // One object: the bytes inline, no NUL, nothing to trace.
  if (utf8.size() >= UINT32_MAX) return nullptr;
  Object* s = alloc_inline(string_mt, static_cast<uint32_t>(utf8.size()));
  if (!s) return nullptr;
  if (!utf8.empty()) std::memcpy(s->bytes() + string_mt->base_size, utf8.data(), utf8.size());
  return reinterpret_cast<StringObject*>(s);
}

std::byte* Heap::alloc_image(std::size_t size) { return bump(image_, size); }

std::byte* Heap::bump(std::vector<ImageChunk>& chunks, std::size_t size) {
  size = align8(size);
  if (chunks.empty() || chunks.back().size - chunks.back().used < size) {
    std::size_t chunk = std::max(size, kImageChunkSize);
    chunks.push_back({std::make_unique<std::byte[]>(chunk), chunk, 0});  // value-initialized: zeroed
  }
  ImageChunk& c = chunks.back();
  std::byte* p = c.mem.get() + c.used;
  c.used += size;
  return p;
}

StringObject* Heap::alloc_image_string(const MethodTable* string_mt, std::string_view utf8) {
  if (utf8.size() >= UINT32_MAX) return nullptr;
  auto* s = reinterpret_cast<Object*>(alloc_image(string_mt->base_size + utf8.size()));
  s->header_word = header_for(string_mt);
  s->store<uint32_t>(string_mt->inline_len_off, static_cast<uint32_t>(utf8.size()));
  if (!utf8.empty()) std::memcpy(s->bytes() + string_mt->base_size, utf8.data(), utf8.size());
  return reinterpret_cast<StringObject*>(s);
}

ClosureObject* Heap::alloc_image_closure(const MethodTable* mt, uint32_t body_id) {
  std::byte* mem = alloc_image(sizeof(ClosureObject));
  auto* c = reinterpret_cast<ClosureObject*>(mem);
  c->header_word = header_for(mt);
  c->body_id = body_id;
  c->num_captures = 0;
  return c;
}

ArrayObject* Heap::alloc_image_array(const MethodTable* mt, uint32_t length) {
  auto* a = reinterpret_cast<ArrayObject*>(alloc_image(array_size(mt->component_size, length)));
  a->header_word = header_for(mt);
  a->length = length;
  return a;
}

std::byte* Heap::alloc_immortal_instances(const MethodTable* mt, uint32_t count) {
  const std::size_t stride = align8(mt->base_size);
  std::byte* base = bump(mt->has_refs() ? immortal_ : image_, stride * count);
  for (uint32_t i = 0; i < count; ++i) reinterpret_cast<Object*>(base + i * stride)->header_word = header_for(mt);
  return base;
}

// --- roots -------------------------------------------------------------------

// Every root slot, once: updating a slot twice would corrupt it in a full
// collection, where old and new addresses share a space.
void Heap::gather_roots(std::vector<uintptr_t*>& out) const {
  static_assert(sizeof(uintptr_t) == sizeof(uint64_t) && sizeof(Object*) == sizeof(uintptr_t));
  RootVisitor visitor(out);
  root_registry_.visit(visitor);
  for (const Object* const& h : handles_) visitor.slot(const_cast<Object**>(&h));
  if (!std::is_sorted(out.begin(), out.end())) std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

// --- queries -----------------------------------------------------------------

bool Heap::in_old(const void* p) const {
  auto* b = static_cast<const std::byte*>(p);
  return b >= old_begin_ && b < old_top_;
}

bool Heap::in_heap(const void* p) const {
  auto* b = static_cast<const std::byte*>(p);
  return in_old(p) || (b >= survivor_[from_].begin && b < survivor_top_) ||
         (b >= eden_[eden_index_].begin && b < alloc_.top);
}

bool Heap::in_image(const void* p) const {
  const auto* b = static_cast<const std::byte*>(p);
  return contains(image_, p) || (b >= external_image_.data() && b < external_image_.data() + external_image_.size());
}

bool Heap::in_immortal(const void* p) const { return contains(immortal_, p); }

bool Heap::contains(const std::vector<ImageChunk>& chunks, const void* p) {
  auto* b = static_cast<const std::byte*>(p);
  for (const ImageChunk& c : chunks)
    if (b >= c.mem.get() && b < c.mem.get() + c.used) return true;
  return false;
}

HeapStats Heap::stats() const {
  HeapStats s = stats_;
  s.old_used = old_used();
  s.used = s.old_used + survivor_used() + eden_used();
  const std::size_t old_room = options_.max_size - young_size_ - stats_.native_bytes;
  s.capacity = young_size_ + std::min(old_trigger_, old_room);
  s.bytes_allocated += eden_used();
  s.objects_allocated = alloc_.objects_allocated;
  return s;
}

// --- collection policy -------------------------------------------------------

unsigned Heap::threads_for(std::size_t bytes) {
  if (bytes < options_.parallel_threshold) return 1;
  // The pool may have fewer threads than asked for if some could not be created.
  return std::min(max_threads_, workers().count());
}

void Heap::stop_workers() { workers_.reset(); }

GcWorkers& Heap::workers() {
  if (!workers_) workers_ = std::make_unique<GcWorkers>(max_threads_);
  return *workers_;
}

void Heap::collect() { full_gc(); }

void Heap::collect_young() { young_gc(); }

void Heap::collect_for_eden() {
  if (options_.stress) {
    if (++stress_count_ % kStressFullInterval == 0 || over_limit()) full_gc();
    else young_gc();
    return;
  }
  // The promotion guarantee: a young collection may promote everything, which
  // must stay within the limit.
  if (over_limit(eden_used() + survivor_used())) {
    full_gc();
    return;
  }
  young_gc();
  if (old_used() > old_trigger_) full_gc();
}

void Heap::after_gc(uint64_t nanos, bool full) {
  // The slide/copy is complete, so swapped entries can fix their owner's
  // slot at its new address. Never call free on a GC worker.
  for (auto i = native_.size(); i > 0; --i)
    if (!native_[i - 1].owner) release_native(i - 1);
  ++stats_.collections;
  ++(full ? stats_.full_collections : stats_.young_collections);
  (full ? stats_.full_nanos : stats_.young_nanos) += nanos;
  stats_.max_pause_nanos = std::max(stats_.max_pause_nanos, nanos);
  if (full) old_trigger_ = std::max(2 * old_used(), old_min_trigger_);
  resize_young();
  stats_.live_after_last_gc = old_used() + survivor_used();
}

// The young generation follows the size of the old one (half of it, within the
// initial and maximum sizes): a bigger live set makes full collections dearer,
// so more objects should get the chance to die young.
void Heap::resize_young() {
  std::size_t size = young_size_;
  const bool empty = survivor_used() == 0 && eden_used() == 0;
  if (empty && over_limit()) {
    size = young_initial_;  // give the room back to the old generation
  } else if (!options_.stress) {
    const std::size_t target = std::min(young_max_, align8(old_used() / 2));
    if (target > size && old_used() + target + stats_.native_bytes <= options_.max_size) size = target;
  }
  if (size == young_size_) return;
  set_young_size(size);
  alloc_.limit = eden_[eden_index_].begin + eden_size_;  // eden is empty after a collection
}

void Heap::young_gc() {
  if (options_.verify) verify();
  const std::size_t before = eden_used() + survivor_used() + old_used();
  const uint64_t promoted = stats_.bytes_promoted;
  const auto start = std::chrono::steady_clock::now();
  scavenge();
  const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start);
  after_gc(static_cast<uint64_t>(nanos.count()), false);
  if (options_.log)
    log::write("gc", "Pause Young: {}->{} (heap {}), promoted {}, survivors {}, {:.3f} ms", log::bytes(before),
               log::bytes(eden_used() + survivor_used() + old_used()), log::bytes(stats().capacity),
               log::bytes(stats_.bytes_promoted - promoted), log::bytes(survivor_used()),
               static_cast<double>(nanos.count()) / 1e6);
}

void Heap::full_gc() {
  if (options_.verify) verify();
  const std::size_t before = eden_used() + survivor_used() + old_used();
  const auto start = std::chrono::steady_clock::now();
  mark_compact();
  const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start);
  after_gc(static_cast<uint64_t>(nanos.count()), true);
  if (options_.log)
    log::write("gc", "Pause Full: {}->{} (heap {}, old {}), {:.3f} ms", log::bytes(before),
               log::bytes(eden_used() + survivor_used() + old_used()), log::bytes(stats().capacity),
               log::bytes(old_used()), static_cast<double>(nanos.count()) / 1e6);
}

// --- verification --------------------------------------------------------------

// Every ref in the heap and in the roots points at an object (or outside the
// heap), and every old slot that points into the young generation is on a
// marked card.
void Heap::verify() {
  if (begin_bits_.size() == 0) begin_bits_ = Reservation(memory_.size() / 64);
  auto* starts = begin_bits_.as<uint64_t>();
  std::byte* const base = memory_.begin();
  const std::pair<std::byte*, std::byte*> spaces[] = {
      {old_begin_, old_top_}, {survivor_[from_].begin, survivor_top_}, {eden_[eden_index_].begin, alloc_.top}};

  for (auto [begin, end] : spaces) {
    for (std::byte* p = begin; p < end;) {
      auto* o = reinterpret_cast<Object*>(p);
      if (o->is_forwarded() || o->mt_off() == 0) gc_fatal("verify: bad object header");
      const std::size_t size = walk_size(o, mt_base_);
      if (size == 0 || size > static_cast<std::size_t>(end - p)) gc_fatal("verify: bad object size");
      if (!is_filler(o)) {
        const auto word = static_cast<std::size_t>(p - base) / 8;
        starts[word / 64] |= uint64_t{1} << (word % 64);
      }
      if (begin == old_begin_) {
        // Card scanning starts at the object that covers a card's first byte.
        constexpr std::size_t kCard = std::size_t{1} << kCardShift;
        const auto off = static_cast<std::size_t>(p - old_begin_);
        for (std::size_t c = (off + kCard - 1) >> kCardShift; (c << kCardShift) < off + size; ++c)
          if (crossing_.as<uint32_t>()[c] != off / 8) gc_fatal("verify: stale card crossing entry");
      }
      p += size;
    }
  }

  auto check = [&](uintptr_t v) {
    const uintptr_t off = v - reinterpret_cast<uintptr_t>(base);
    if (off >= memory_.size()) return;  // null or an image object
    if (off % 8 != 0 || !((starts[off / 8 / 64] >> (off / 8 % 64)) & 1)) gc_fatal("verify: stale or wild reference");
  };
  std::size_t native_total = 0;
  for (std::size_t i = 0; i < native_.size(); ++i) {
    const auto& allocation = native_[i];
    const auto* owner = allocation.owner;
    check(reinterpret_cast<uintptr_t>(owner));
    if (!in_heap(owner) || !owner->mt(mt_base_)->is_native_buffer || owner->slot != i + 1 || !allocation.data)
      gc_fatal("verify: invalid native buffer owner");
    native_total += allocation.size;
  }
  if (native_total != stats_.native_bytes) gc_fatal("verify: incorrect native byte count");
  std::vector<uintptr_t*> roots;
  gather_roots(roots);
  for (uintptr_t* slot : roots) check(*slot);
  const uintptr_t young = reinterpret_cast<uintptr_t>(young_begin_);
  const uintptr_t end_of_heap = reinterpret_cast<uintptr_t>(base + memory_.size());
  for (auto [begin, end] : spaces) {
    for (std::byte* p = begin; p < end;) {
      auto* o = reinterpret_cast<Object*>(p);
      if (!is_filler(o)) {
        for_each_ref_slot(o, o->mt(mt_base_), mt_base_, [&](uintptr_t* slot) {
          check(*slot);
          const uintptr_t off = reinterpret_cast<uintptr_t>(slot) - barrier_.old_begin;
          if (off < barrier_.old_span && *slot >= young && *slot < end_of_heap && !barrier_.cards[off >> kCardShift])
            gc_fatal("verify: old-to-young reference on a clean card (missing store barrier)");
        });
      }
      p += walk_size(o, mt_base_);
    }
  }

  for (auto [begin, end] : spaces) {
    if (end == begin) continue;
    const auto first = static_cast<std::size_t>(begin - base) / 8 / 64;
    const auto last = (static_cast<std::size_t>(end - base) / 8 + 63) / 64;
    std::memset(starts + first, 0, (last - first) * sizeof(uint64_t));
  }
}

}  // namespace kit
