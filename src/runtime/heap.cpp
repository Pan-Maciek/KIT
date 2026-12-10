#include "runtime/heap.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string_view>

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#define KIT_ASAN_POISON(p, n) ASAN_POISON_MEMORY_REGION((p), (n))
#define KIT_ASAN_UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION((p), (n))
#else
#define KIT_ASAN_POISON(p, n) ((void)(p), (void)(n))
#define KIT_ASAN_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

namespace kit {

namespace {

bool env_stress() {
  const char* e = std::getenv("KIT_GC_STRESS");
  return e && std::string_view(e) == "1";
}

constexpr std::size_t kImageChunkSize = 64 * 1024;

}  // namespace

Heap::Heap(HeapOptions options) : options_(options) {
  if (options_.stress_from_env && env_stress()) options_.stress = true;
  options_.initial_size = std::max<std::size_t>(align8(options_.initial_size), 4096);
  options_.max_size = std::max(options_.max_size, options_.initial_size);
  current_ = make_space(options_.initial_size);
  alloc_.top = current_.begin();
  alloc_.limit = alloc_.top + current_.size;
  alloc_start_ = alloc_.top;
  stats_.capacity = current_.size;
}

Heap::~Heap() {
  release(current_);
  release(spare_);
}

Heap::Space Heap::make_space(std::size_t size) {
  Space s;
  s.mem = std::make_unique_for_overwrite<std::byte[]>(size);
  s.size = size;
  return s;
}

void Heap::release(Space& s) {
  unpoison(s);
  s.mem.reset();
  s.size = 0;
}

void Heap::poison(Space& s, std::size_t bytes) {
  if (!options_.poison || bytes == 0) return;
  std::memset(s.begin(), kPoisonByte, bytes);
  KIT_ASAN_POISON(s.begin(), bytes);
  s.poisoned = std::max(s.poisoned, bytes);
}

void Heap::unpoison(Space& s) {
  if (s.poisoned == 0) return;
  KIT_ASAN_UNPOISON(s.begin(), s.poisoned);
  s.poisoned = 0;
}

// --- allocation --------------------------------------------------------------

std::byte* Heap::allocate(std::size_t size) {
  size = align8(size);
  if (options_.stress || static_cast<std::size_t>(alloc_.limit - alloc_.top) < size) {
    collect_for(size);
    if (static_cast<std::size_t>(alloc_.limit - alloc_.top) < size) return nullptr;
  }
  std::byte* p = alloc_.top;
  alloc_.top += size;
  std::memset(p, 0, size);
  ++alloc_.objects_allocated;
  return p;
}

Object* Heap::alloc_instance(const MethodTable* mt) {
  std::byte* p = allocate(mt->base_size);
  if (!p) return nullptr;
  auto* o = reinterpret_cast<Object*>(p);
  o->mt_word = reinterpret_cast<uintptr_t>(mt);
  return o;
}

ArrayObject* Heap::alloc_array(const MethodTable* mt, uint32_t length) {
  std::size_t size = array_size(mt->component_size, length);
  if (size > options_.max_size) return nullptr;
  std::byte* p = allocate(size);
  if (!p) return nullptr;
  auto* a = reinterpret_cast<ArrayObject*>(p);
  a->mt_word = reinterpret_cast<uintptr_t>(mt);
  a->length = length;
  return a;
}

ClosureObject* Heap::alloc_closure(const MethodTable* mt, uint32_t body_id, uint32_t num_captures) {
  std::size_t size = closure_size(num_captures);
  if (size > options_.max_size) return nullptr;
  std::byte* p = allocate(size);
  if (!p) return nullptr;
  auto* c = reinterpret_cast<ClosureObject*>(p);
  c->mt_word = reinterpret_cast<uintptr_t>(mt);
  c->body_id = body_id;
  c->num_captures = num_captures;
  return c;
}

StringObject* Heap::alloc_string(const MethodTable* string_mt, std::string_view utf8) {
  if (utf8.size() >= UINT32_MAX || array_size(1, utf8.size() + 1) > options_.max_size) return nullptr;
  HandleScope scope(*this);
  ArrayObject* raw_arr = alloc_array(string_mt->element, static_cast<uint32_t>(utf8.size() + 1));
  if (!raw_arr) return nullptr;
  if (!utf8.empty()) std::memcpy(raw_arr->data(), utf8.data(), utf8.size());  // trailing NUL already 0
  Handle<ArrayObject> arr(*this, raw_arr);
  auto* s = static_cast<StringObject*>(alloc_instance(string_mt));
  if (!s) return nullptr;
  store_ref(s, &s->data_array, arr.get());
  s->byte_length = static_cast<uint32_t>(utf8.size());
  return s;
}

std::byte* Heap::alloc_image(std::size_t size) {
  size = align8(size);
  if (image_.empty() || image_.back().size - image_.back().used < size) {
    std::size_t chunk = std::max(size, kImageChunkSize);
    image_.push_back({std::make_unique<std::byte[]>(chunk), chunk, 0});  // value-initialized: zeroed
  }
  ImageChunk& c = image_.back();
  std::byte* p = c.mem.get() + c.used;
  c.used += size;
  return p;
}

StringObject* Heap::alloc_image_string(const MethodTable* string_mt, std::string_view utf8) {
  if (utf8.size() >= UINT32_MAX) return nullptr;
  std::byte* arr_mem = alloc_image(array_size(1, utf8.size() + 1));
  auto* arr = reinterpret_cast<ArrayObject*>(arr_mem);
  arr->mt_word = reinterpret_cast<uintptr_t>(string_mt->element);
  arr->flags = kObjectInImage;
  arr->length = static_cast<uint32_t>(utf8.size() + 1);
  if (!utf8.empty()) std::memcpy(arr->data(), utf8.data(), utf8.size());  // trailing NUL already 0

  std::byte* str_mem = alloc_image(sizeof(StringObject));
  auto* s = reinterpret_cast<StringObject*>(str_mem);
  s->mt_word = reinterpret_cast<uintptr_t>(string_mt);
  s->flags = kObjectInImage;
  s->data_array = arr;
  s->byte_length = static_cast<uint32_t>(utf8.size());
  return s;
}

ClosureObject* Heap::alloc_image_closure(const MethodTable* mt, uint32_t body_id) {
  std::byte* mem = alloc_image(sizeof(ClosureObject));
  auto* c = reinterpret_cast<ClosureObject*>(mem);
  c->mt_word = reinterpret_cast<uintptr_t>(mt);
  c->flags = kObjectInImage;
  c->body_id = body_id;
  c->num_captures = 0;
  return c;
}

// --- roots -------------------------------------------------------------------

void Heap::register_task(Task* t) { tasks_.push_back(t); }

void Heap::unregister_task(Task* t) { std::erase(tasks_, t); }

void Heap::register_roots(uint64_t* slots, const RefMap* ref_map) {
  if (slots && ref_map && !ref_map->empty()) root_blocks_.push_back({slots, ref_map});
}

void Heap::unregister_roots(uint64_t* slots) {
  std::erase_if(root_blocks_, [&](const RootBlock& b) { return b.slots == slots; });
}

bool Heap::in_heap(const void* p) const {
  auto* b = static_cast<const std::byte*>(p);
  return b >= current_.begin() && b < alloc_.top;
}

bool Heap::in_image(const void* p) const {
  auto* b = static_cast<const std::byte*>(p);
  for (const ImageChunk& c : image_)
    if (b >= c.mem.get() && b < c.mem.get() + c.used) return true;
  return false;
}

// --- collection --------------------------------------------------------------

void Heap::collect() { collect_for(0); }

void Heap::collect_for(std::size_t request) {
  std::size_t capacity = current_.size;
  evacuate_all(capacity);
  // Grow when live data + the request would leave less than half the space
  // free; otherwise the next collection would come too soon (or the request
  // would not fit at all).
  std::size_t live = stats_.live_after_last_gc;
  std::size_t need = live + request;
  if (need > capacity / 2 && capacity < options_.max_size) {
    std::size_t grown = std::max(capacity * 2, align8(need * 2));
    grown = std::min(grown, options_.max_size);
    if (grown > capacity) evacuate_all(grown);
  }
}

void Heap::evacuate_all(std::size_t capacity) {
  ++stats_.collections;
  if (spare_.size != capacity) {
    release(spare_);
    spare_ = make_space(capacity);
  }
  unpoison(spare_);

  stats_.bytes_allocated += static_cast<std::size_t>(alloc_.top - alloc_start_);
  from_begin_ = current_.begin();
  from_end_ = alloc_.top;
  copy_top_ = spare_.begin();
  std::byte* scan_ptr = copy_top_;

  // Roots: every frame of every Task, module static roots, then C++ handles.
  for (Task* t : tasks_) {
    for (const Task::Frame& f : t->active_frames()) {
      f.body->ref_map.for_each([&](std::size_t r) { visit_slot(f.regs + r); });
    }
  }
  for (const RootBlock& rb : root_blocks_)
    rb.ref_map->for_each([&](std::size_t i) { visit_slot(rb.slots + i); });
  for (Object*& h : handles_) visit_slot(&h);

  // Cheney scan: everything between scan_ptr and copy_top_ is copied but not
  // yet scanned.
  while (scan_ptr < copy_top_) {
    auto* o = reinterpret_cast<Object*>(scan_ptr);
    scan(o);
    scan_ptr += object_size(o);
  }

  // Flip.
  std::size_t from_used = static_cast<std::size_t>(from_end_ - from_begin_);
  std::swap(current_, spare_);
  alloc_.top = copy_top_;
  alloc_.limit = current_.begin() + current_.size;
  alloc_start_ = alloc_.top;
  poison(spare_, from_used);
  from_begin_ = from_end_ = copy_top_ = nullptr;

  stats_.capacity = current_.size;
  stats_.used = stats_.live_after_last_gc = static_cast<std::size_t>(alloc_.top - current_.begin());
}

void Heap::visit_slot(void* slot) {
  Object* o;
  std::memcpy(&o, slot, sizeof o);
  auto addr = reinterpret_cast<uintptr_t>(o);
  if (addr < reinterpret_cast<uintptr_t>(from_begin_) || addr >= reinterpret_cast<uintptr_t>(from_end_))
    return;  // null, image object, or already in to-space
  o = evacuate(o);
  std::memcpy(slot, &o, sizeof o);
}

Object* Heap::evacuate(Object* o) {
  if (o->is_forwarded()) return o->forwardee();
  std::size_t size = object_size(o);
  auto* copy = reinterpret_cast<Object*>(copy_top_);
  std::memcpy(copy, o, size);
  copy_top_ += size;
  o->mt_word = reinterpret_cast<uintptr_t>(copy) | kForwardedBit;
  stats_.bytes_copied += size;
  ++stats_.objects_copied;
  return copy;
}

void Heap::scan(Object* o) {
  const MethodTable* mt = o->mt();
  switch (mt->kind) {
    case ObjectKind::Class:
    case ObjectKind::Closure:
      for (const GcRun& run : mt->ref_runs)
        for (uint32_t i = 0; i < run.count; ++i) visit_slot(o->bytes() + run.offset + 8 * i);
      break;
    case ObjectKind::Array:
      if (mt->element_kind == TypeKind::Ref) {
        auto* a = static_cast<ArrayObject*>(o);
        for (uint32_t i = 0; i < a->length; ++i) visit_slot(a->data() + 8 * std::size_t{i});
      }
      break;
  }
}

}  // namespace kit
