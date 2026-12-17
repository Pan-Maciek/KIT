// Runtime tests: object layout, MethodTables, the generational GC, roots
// (frames of deep call stacks, handles), image strings, stress mode.

#include <cstdlib>
#include <format>

#include "ir/link.h"
#include "ir/parser.h"
#include "runtime/heap.h"
#include "runtime/layout.h"
#include "runtime/log.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module load_ir(std::string_view src) {
  auto m = parse_module(src, "heap.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  return std::move(*m);
}

// True when KIT_GC_STRESS=1 forces stress mode on every heap: the "normal"
// runs below then use the small stress-mode sizes too (stress is quadratic).
bool forced_stress() {
  const char* e = std::getenv("KIT_GC_STRESS");
  return e && std::string_view(e) == "1";
}

// A small heap so that even modest programs collect (and grow) many times.
HeapOptions small_heap(bool stress) { return {.initial_size = 4096, .max_size = 64 << 20, .stress = stress}; }

Value run_gc(const Module& m, std::string_view fn, std::vector<Value> args, bool stress, HeapStats* stats = nullptr) {
  Vm vm(m, small_heap(stress));
  auto r = vm.call(fn, args);
  if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
  REQUIRE(r.has_value());
  if (stats) *stats = vm.heap().stats();
  return *r;
}

}  // namespace

// --- layout ------------------------------------------------------------------

TEST(log_tags_parse) {
  log::Tags t;
  std::string bad;
  REQUIRE(log::parse("gc", t, bad));
  CHECK(t.gc && !t.jit);
  REQUIRE(log::parse("jit,,gc", t, bad));
  CHECK(t.gc && t.jit);
  log::Tags all;
  REQUIRE(log::parse("all", all, bad));
  CHECK(all.gc && all.jit);
  CHECK(!log::parse("gc,nope", all, bad));
  CHECK(bad == "nope");
  CHECK(log::bytes(120 << 10) == "120K");
  CHECK(log::bytes(std::size_t{3} << 20) == "3.0M");
}

TEST(layout_refs_first_then_by_alignment) {
  ClassInfo c{"Mixed",
              {{"a", Type::u8()},
               {"b", Type::i64()},
               {"c", Type::ref_class("Mixed")},
               {"d", Type::i32()},
               {"e", Type::bool_()},
               {"f", Type::ref()},
               {"g", Type::f64()},
               {"h", Type::ref_array(Type::i32())}}};
  ClassLayout l = compute_class_layout(c);
  // refs c, f, h at 8, 16, 24; then 8-byte b, g; then i32 d; then 1-byte a, e.
  CHECK_EQ(l.field_offsets[2], 8u);
  CHECK_EQ(l.field_offsets[5], 16u);
  CHECK_EQ(l.field_offsets[7], 24u);
  CHECK_EQ(l.field_offsets[1], 32u);
  CHECK_EQ(l.field_offsets[6], 40u);
  CHECK_EQ(l.field_offsets[3], 48u);
  CHECK_EQ(l.field_offsets[0], 52u);
  CHECK_EQ(l.field_offsets[4], 53u);
  CHECK_EQ(l.instance_size, 56u);
  REQUIRE(l.ref_runs.size() == 1);
  CHECK(l.ref_runs[0] == (GcRun{8, 3}));
}

TEST(layout_rejects_unknown_struct_fields) {  // no guessed size for a struct without a layout
  ClassLayout l = compute_class_layout(ClassInfo{"C", {{"p", Type::struct_("P")}}});
  CHECK(l.error.find("struct 'P' has no known layout") != std::string::npos);
  ClassLayout ok = compute_class_layout(ClassInfo{"I", {{"x", Type::i32()}}});
  CHECK(ok.error.empty());
}

TEST(layout_small_classes) {
  ClassLayout empty = compute_class_layout(ClassInfo{"E", {}});
  CHECK_EQ(empty.instance_size, kObjectHeaderSize);
  CHECK(empty.ref_runs.empty());
  ClassLayout one = compute_class_layout(ClassInfo{"I", {{"x", Type::i32()}}});
  CHECK_EQ(one.field_offsets[0], 8u);
  CHECK_EQ(one.instance_size, 16u);
  ClassLayout bytes = compute_class_layout(ClassInfo{"B", {{"x", Type::u8()}, {"y", Type::bool_()}, {"z", Type::i32()}}});
  CHECK_EQ(bytes.field_offsets[2], 8u);
  CHECK_EQ(bytes.field_offsets[0], 12u);
  CHECK_EQ(bytes.field_offsets[1], 13u);
  CHECK_EQ(bytes.instance_size, 16u);
}

TEST(layout_type_table) {
  Module m = load_ir(R"(
class Node
  field next: ref<Node>
  field value: i32
  field grid: ref<Array<Array<f64>>>
end
fun f(%a: ref<Array<Node>>): ref<Array<u8>?>
  regs %s: ref<String>, %b: ref<Array<u8>?>, %r: ref, %x: ref<Array<String>>
entry:
  ret %b
end
)");
  TypeTable t(m);
  const MethodTable* node = t.class_mt(0);
  CHECK(node->kind == ObjectKind::Class);
  CHECK_EQ(node->name_view(t.mt_base()), std::string("Node"));
  CHECK_EQ(node->base_size, 32u);  // header + 2 refs + i32, padded
  // Object headers name a table by its offset in the TypeTable's arena.
  CHECK(node->mt_off >= kFirstMethodTableOff && node->mt_off % 8 == 0);
  CHECK(t.mt_base() + node->mt_off == reinterpret_cast<const std::byte*>(node));
  CHECK(node->has_refs());
  REQUIRE(node->ref_runs.size() == 1);
  CHECK(node->ref_runs.span(t.mt_base())[0] == (GcRun{8, 2}));
  CHECK_EQ(t.field_offset(0, 1), 24u);
  CHECK(t.mt_for(Type::ref_class("Node")) == node);

  const MethodTable* nodes = t.mt_for(Type::ref_array(Type::ref_class("Node")));
  REQUIRE(nodes != nullptr);
  CHECK(nodes->kind == ObjectKind::Array);
  CHECK(nodes->element_kind == TypeKind::Ref);
  CHECK(nodes->element(t.mt_base()) == node);
  CHECK_EQ(nodes->component_size, 8u);
  CHECK(nodes->has_refs());

  const MethodTable* u8s = t.mt_for(Type::ref_array(Type::u8()));
  REQUIRE(u8s != nullptr);
  CHECK_EQ(u8s->component_size, 1u);
  CHECK(!u8s->has_refs());
  CHECK(u8s->element(t.mt_base()) == nullptr);
  CHECK(u8s->element_off == 0);

  // ref<Array<Array<f64>>> (field type) and its element ref<Array<f64>> were both created.
  const MethodTable* grid = t.mt_for(Type::ref_array(Type::ref_array(Type::f64())));
  REQUIRE(grid != nullptr);
  CHECK(grid->element(t.mt_base()) == t.mt_for(Type::ref_array(Type::f64())));
  CHECK(grid->element(t.mt_base()) != nullptr && grid->element(t.mt_base())->component_size == 8u);

  CHECK(t.mt_for(Type::ref_string()) == t.string_mt());
  CHECK(t.string_mt()->kind == ObjectKind::Class);
  // A module without `class String` gets the inline layout: u32 length at +8, the bytes from +12, no references.
  CHECK_EQ(t.string_mt()->base_size, kStringDataOffset);
  CHECK_EQ(t.string_mt()->inline_len_off, uint32_t{8});
  CHECK_EQ(t.string_mt()->component_size, 1u);
  CHECK(t.string_mt()->element_kind == TypeKind::U8);
  CHECK(t.string_mt()->ref_runs.empty());
  CHECK(!t.string_mt()->has_refs());
  CHECK(t.string_mt()->element(t.mt_base()) == nullptr);
  CHECK(t.mt_for(Type::ref()) == nullptr);
  CHECK(t.mt_for(Type::i32()) == nullptr);
  CHECK_EQ(array_size(4, 3), std::size_t{32});
  CHECK_EQ(array_size(1, 1), std::size_t{24});
  CHECK_EQ(array_size(1, 8), std::size_t{24});
  CHECK_EQ(array_size(1, 9), std::size_t{32});
}

// A class whose last field is an inline array: the array's length and elements follow the fixed fields.
TEST(layout_inline_array_classes) {
  Module m = load_ir(R"(
class Buf
  field tag: i64
  field data: ref<Array<i32>> inline
end
class Wide
  field x: i32
  field d: ref<Array<f64>> inline
end
class Bytes
  field data: ref<ImmutableArray<u8>> readonly inline
end
class Mixed
  field next: ref<Mixed?>
  field flag: bool
  field data: ref<Array<i64>> inline
end
)");
  REQUIRE(link_module(m).has_value());
  TypeTable t(m);
  auto layout = [&](int cls) { return t.class_mt(cls); };

  const MethodTable* buf = layout(0);  // header 8, tag 8: the length at 16, the elements at 20
  CHECK_EQ(buf->inline_len_off, 16u);
  CHECK_EQ(buf->base_size, 20u);
  CHECK_EQ(buf->component_size, 4u);
  CHECK(buf->element_kind == TypeKind::I32);
  CHECK_EQ(t.field_offset(0, 0), 8u);
  CHECK_EQ(t.field_offset(0, 1), 20u);

  const MethodTable* wide = layout(1);  // 8-byte elements start 8-aligned
  CHECK_EQ(wide->inline_len_off, 12u);
  CHECK_EQ(wide->base_size, 16u);
  CHECK_EQ(wide->component_size, 8u);

  const MethodTable* bytes = layout(2);
  CHECK_EQ(bytes->inline_len_off, 8u);
  CHECK_EQ(bytes->base_size, 12u);
  CHECK_EQ(bytes->component_size, 1u);

  const MethodTable* mixed = layout(3);  // the reference stays in the fixed part, found by the GC
  CHECK(mixed->has_refs());
  CHECK_EQ(mixed->component_size, 8u);
  CHECK(mixed->inline_len_off % 4 == 0 && mixed->base_size % 8 == 0);
  CHECK_EQ(t.field_offset(3, 2), mixed->base_size);

  // Arrays keep their length after the header; plain classes have no tail.
  const MethodTable* arr = t.mt_for(Type::ref_array(Type::i32()));
  CHECK_EQ(arr->inline_len_off, 8u);
  CHECK(arr->has_tail());
  CHECK(t.class_mt(0)->has_tail());

  Heap heap(t.mt_base(), small_heap(false));
  HandleScope scope(heap);
  for (uint32_t len : {0u, 1u, 3u, 100u}) {
    Handle<Object> o(heap, heap.alloc_inline(buf, len));
    REQUIRE(o.get() != nullptr);
    CHECK_EQ(o->load<uint32_t>(buf->inline_len_off), len);
    CHECK_EQ(object_size(o.get(), buf), (std::size_t{20} + 4 * len + 7) / 8 * 8);
    for (uint32_t i = 0; i < len; ++i) CHECK_EQ(o->load<int32_t>(20 + 4 * i), 0);  // zeroed
  }
}

// Inline-array objects of many lengths, in the young generation and promoted: both collectors size every
// object by its own length field, and keep its elements and (for `Mixed`) its reference.
TEST(heap_inline_arrays_survive_collections) {
  Module m = load_ir(R"(
class Mixed
  field next: ref<Mixed?>
  field tag: i32
  field data: ref<Array<i32>> inline
end
)");
  REQUIRE(link_module(m).has_value());
  TypeTable t(m);
  const MethodTable* mt = t.class_mt(0);
  const uint32_t data_off = t.field_offset(0, 2);
  const uint32_t next_off = t.field_offset(0, 0);
  for (bool stress : {false, true}) {
    Heap heap(t.mt_base(), small_heap(stress));
    HandleScope scope(heap);
    Handle<Object> head(heap, nullptr);
    const int n = stress || forced_stress() ? 200 : 3000;
    for (int i = 0; i < n; ++i) {
      const uint32_t len = static_cast<uint32_t>(i % 13);
      Object* o = heap.alloc_inline(mt, len);
      REQUIRE(o != nullptr);
      o->store<int32_t>(t.field_offset(0, 1), i);
      for (uint32_t k = 0; k < len; ++k) o->store<int32_t>(data_off + 4 * k, i * 100 + static_cast<int32_t>(k));
      if (i % 3 == 0) {  // a third stays reachable, in a chain
        heap.store_ref(o, o->bytes() + next_off, head.get());
        head.set(o);
      }
      // garbage of the same shape between the survivors
      (void)heap.alloc_inline(mt, static_cast<uint32_t>((i * 7) % 29));
    }
    heap.collect();
    heap.collect();
    int seen = 0;
    int expect = (n - 1) / 3 * 3;
    for (Object* o = head.get(); o; o = o->load<Object*>(next_off), expect -= 3) {
      CHECK_EQ(o->load<int32_t>(t.field_offset(0, 1)), expect);
      const uint32_t len = static_cast<uint32_t>(expect % 13);
      CHECK_EQ(o->load<uint32_t>(mt->inline_len_off), len);
      for (uint32_t k = 0; k < len; ++k) CHECK_EQ(o->load<int32_t>(data_off + 4 * k), expect * 100 + static_cast<int32_t>(k));
      ++seen;
    }
    CHECK_EQ(seen, (n + 2) / 3);
    CHECK(heap.stats().collections > 2u);
  }
}

// --- GC with C++-held objects -------------------------------------------------

TEST(heap_handles_survive_and_move) {
  Module m;
  ClassInfo box;
  box.name = "Box";
  box.fields.push_back({"next", Type::ref_class("Box"), false, {}});
  box.fields.push_back({"v", Type::i64(), false, {}});
  m.classes.push_back(std::move(box));
  REQUIRE(link_module(m).has_value());
  TypeTable types(m);
  for (bool stress : {false, true}) {
    Heap heap(types.mt_base(), small_heap(stress));
    HandleScope scope(heap);
    Handle<Object> first(heap, heap.alloc_instance(types.class_mt(0)));
    first->store<int64_t>(types.field_offset(0, 1), 42);
    Object* before = first.get();
    // A chain hanging off the handle, plus lots of garbage.
    for (int i = 0; i < 1000; ++i) {
      Object* box = heap.alloc_instance(types.class_mt(0));
      REQUIRE(box != nullptr);
      box->store<int64_t>(types.field_offset(0, 1), i);
      if (i % 10 == 0) {
        heap.store_ref(box, box->bytes() + types.field_offset(0, 0), first->load<Object*>(types.field_offset(0, 0)));
        heap.store_ref(first.get(), first->bytes() + types.field_offset(0, 0), box);
      }
    }
    heap.collect();
    CHECK(first.get() != before);  // moved
    CHECK(heap.in_heap(first.get()));
    CHECK_EQ(first->load<int64_t>(types.field_offset(0, 1)), 42);
    int count = 0;
    int64_t expect = 990;
    for (Object* o = first->load<Object*>(types.field_offset(0, 0)); o;
         o = o->load<Object*>(types.field_offset(0, 0)), expect -= 10) {
      CHECK(heap.in_heap(o));
      CHECK_EQ(o->load<int64_t>(types.field_offset(0, 1)), expect);
      ++count;
    }
    CHECK_EQ(count, 100);
    CHECK(heap.stats().collections > (stress ? 1000u : 1u));
  }
}

// An object without fields is its header alone: nothing but the header word to copy or mark.
TEST(heap_header_only_objects_move) {
  Module m = load_ir(R"(
class Empty
end
fun f(%a: ref<Array<Empty?>>)
entry:
  ret
end
)");
  TypeTable types(m);
  const MethodTable* empty = types.class_mt(0);
  CHECK_EQ(empty->base_size, 8u);
  const MethodTable* arr_mt = types.mt_for(Type::ref_array(Type::ref_class("Empty")));
  REQUIRE(arr_mt != nullptr);
  Heap heap(types.mt_base(), {.initial_size = 64 << 10, .stress_from_env = false, .verify = true});
  HandleScope scope(heap);
  constexpr uint32_t n = 64;
  Handle<ArrayObject> arr(heap, heap.alloc_array(arr_mt, n));
  for (uint32_t i = 0; i < n; ++i) {
    Object* o = heap.alloc_instance(empty);
    REQUIRE(o != nullptr);
    heap.store_ref(arr.get(), arr->data() + 8 * std::size_t{i}, o);
  }
  auto check = [&] {
    for (uint32_t i = 0; i < n; ++i) {
      Object* o = arr.get()->load<Object*>(kArrayDataOffset + 8 * i);
      REQUIRE(o != nullptr);
      CHECK(o->mt(types.mt_base()) == empty);
      if (i) CHECK(o != arr.get()->load<Object*>(kArrayDataOffset + 8 * (i - 1)));
    }
  };
  heap.collect_young();
  check();
  heap.collect();
  check();
  CHECK_EQ(heap.stats().live_after_last_gc, array_size(8, n) + n * 8);
}

TEST(heap_handle_scope_releases_roots) {
  Module m;
  ClassInfo box;
  box.name = "Box";
  box.fields.push_back({"v", Type::i64(), false, {}});
  m.classes.push_back(std::move(box));
  REQUIRE(link_module(m).has_value());
  TypeTable types(m);
  Heap heap(types.mt_base(), small_heap(false));
  {
    HandleScope outer(heap);
    Handle<Object> keep(heap, heap.alloc_instance(types.class_mt(0)));
    {
      HandleScope inner(heap);
      for (int i = 0; i < 10; ++i) Handle<Object> h(heap, heap.alloc_instance(types.class_mt(0)));
      heap.collect();
      CHECK_EQ(heap.stats().live_after_last_gc, std::size_t{11 * 16});
    }
    heap.collect();
    CHECK_EQ(heap.stats().live_after_last_gc, std::size_t{16});
    CHECK(heap.in_heap(keep.get()));
  }
  heap.collect();
  CHECK_EQ(heap.stats().live_after_last_gc, std::size_t{0});
}

TEST(heap_strings_gc_and_image) {
  Module m;
  TypeTable types(m);
  Heap heap(types.mt_base(), small_heap(true));
  StringObject* lit = heap.alloc_image_string(types.string_mt(), "literal");
  CHECK(heap.in_image(lit));
  CHECK_EQ(lit->flags(), 0u);
  HandleScope scope(heap);
  Handle<StringObject> s(heap, heap.alloc_string(types.string_mt(), "héllo"));
  Handle<StringObject> image(heap, lit);
  for (int i = 0; i < 100; ++i) heap.alloc_string(types.string_mt(), std::format("garbage {}", i));
  CHECK_EQ(s->view(), std::string_view("héllo"));
  CHECK_EQ(s->byte_length, 6u);
  CHECK_EQ(types.string_view(s.get()), std::string_view("héllo"));
  // One object: header, u32 length, the bytes at +12 (no NUL), padded to 8.
  CHECK_EQ(object_size(s.get(), types.mt_base()), std::size_t{24});
  CHECK(s->data() == s->bytes() + 12);
  CHECK(image.get() == lit);  // image objects never move
  CHECK_EQ(lit->view(), std::string_view("literal"));
  CHECK_EQ(object_size(lit, types.mt_base()), std::size_t{24});
  Handle<StringObject> empty(heap, heap.alloc_string(types.string_mt(), ""));
  heap.collect();
  CHECK_EQ(empty->byte_length, 0u);
  CHECK_EQ(object_size(empty.get(), types.mt_base()), std::size_t{16});
  CHECK_EQ(s->view(), std::string_view("héllo"));
}

TEST(heap_arrays_of_refs_from_cpp) {
  Module m = load_ir(R"(
class Box
  field v: i32
end
fun f(%a: ref<Array<Box>>)
entry:
  ret
end
)");
  TypeTable types(m);
  const MethodTable* arr_mt = types.mt_for(Type::ref_array(Type::ref_class("Box")));
  REQUIRE(arr_mt != nullptr);
  Heap heap(types.mt_base(), small_heap(true));
  HandleScope scope(heap);
  Handle<ArrayObject> arr(heap, heap.alloc_array(arr_mt, 50));
  for (uint32_t i = 0; i < 50; ++i) {
    Object* box = heap.alloc_instance(types.class_mt(0));  // may move arr
    box->store<int32_t>(types.field_offset(0, 0), static_cast<int32_t>(i * 3));
    if (i % 2) heap.store_ref(arr.get(), arr->data() + 8 * i, box);
  }
  heap.collect();
  for (uint32_t i = 0; i < 50; ++i) {
    Object* box;
    std::memcpy(&box, arr->data() + 8 * i, 8);
    if (i % 2 == 0) {
      CHECK(box == nullptr);
    } else {
      REQUIRE(box != nullptr);
      CHECK_EQ(box->load<int32_t>(types.field_offset(0, 0)), static_cast<int32_t>(i * 3));
    }
  }
  CHECK_EQ(heap.stats().live_after_last_gc, array_size(8, 50) + 25 * 16);
}

TEST(heap_out_of_memory_is_reported) {
  Module m;
  TypeTable types(m);
  Heap heap(types.mt_base(), {.initial_size = 4096, .max_size = 8192});
  HandleScope scope(heap);
  bool failed = false;
  for (int i = 0; i < 1000 && !failed; ++i) {
    StringObject* s = heap.alloc_string(types.string_mt(), "0123456789012345678901234567890123456789");
    if (!s) failed = true;
    else Handle<StringObject> keep(heap, s);
  }
  CHECK(failed);
  CHECK_EQ(heap.stats().capacity, std::size_t{8192});
}

// --- GC driven by kit programs --------------------------------------------------

namespace {

Module make_list_module() {
  Module m;
  ClassInfo node;
  node.name = "Node";
  return load_ir(R"(
class Node
  field next: ref<Node?>
  field value: i32
end
fun build(%n: i32): ref<Node?>
  regs %head: ref<Node?>, %node: ref<Node?>, %i: i32, %c: bool
entry:
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %node = new Node
  field.store.i32 %node, Node::value, %i
  field.store.ref %node, Node::next, %head
  %head = mov %node
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %head
end
fun main(%n: i32, %rounds: i32): i32
  regs %list: ref<Node?>, %junk: ref<Node?>, %p: ref<Node?>, %null: ref<Node?>, %i: i32, %v: i32, %expect: i32, %c: bool
entry:
  %list = call build(%n)
  jmp churn
churn:
  %c = lt.i32 %i, %rounds
  br %c, churn_body, check
churn_body:
  %junk = call build(%n)
  %i = add.i32 %i, 1
  jmp churn
check:
  %p = mov %list
  %expect = sub.i32 %n, 1
  %i = const.i32 0
  jmp walk
walk:
  %c = eq.ref %p, %null
  br %c, done, walk_body
walk_body:
  %v = field.load.i32 %p, Node::value
  %c = ne.i32 %v, %expect
  br %c, bad, next
next:
  %expect = sub.i32 %expect, 1
  %i = add.i32 %i, 1
  %p = field.load.ref %p, Node::next
  jmp walk
bad:
  %i = const.i32 -1
  ret %i
done:
  ret %i
end
)");
}

Module make_trees_module() {
  return load_ir(R"(
class Tree
  field left: ref<Tree?>
  field right: ref<Tree?>
  field depth: i32
end
fun make(%d: i32): ref<Tree>
  regs %t: ref<Tree>, %c: ref<Tree>, %b: bool
entry:
  %t = new Tree
  field.store.i32 %t, Tree::depth, %d
  %b = gt.i32 %d, 0
  br %b, kids, done
kids:
  %d = sub.i32 %d, 1
  %c = call make(%d)
  field.store.ref %t, Tree::left, %c
  %c = call make(%d)
  field.store.ref %t, Tree::right, %c
  jmp done
done:
  ret %t
end
fun check(%t: ref<Tree?>, %d: i32): i32
  regs %l: ref<Tree?>, %r: ref<Tree?>, %null: ref<Tree?>, %b: bool, %x: i32, %y: i32
entry:
  %x = field.load.i32 %t, Tree::depth
  %b = ne.i32 %x, %d
  br %b, bad, ok
bad:
  %x = const.i32 -1000000
  ret %x
ok:
  %l = field.load.ref %t, Tree::left
  %b = eq.ref %l, %null
  br %b, leaf, inner
leaf:
  %x = const.i32 1
  ret %x
inner:
  %r = field.load.ref %t, Tree::right
  %d = sub.i32 %d, 1
  %x = call check(%l, %d)
  %y = call check(%r, %d)
  %x = add.i32 %x, %y
  %x = add.i32 %x, 1
  ret %x
end
fun main(%max: i32): i32
  regs %long: ref<Tree>, %t: ref<Tree>, %d: i32, %i: i32, %sum: i32, %x: i32, %b: bool
entry:
  %long = call make(%max)
  %d = const.i32 1
  jmp outer
outer:
  %b = le.i32 %d, %max
  br %b, inner_init, finish
inner_init:
  %i = const.i32 0
  jmp inner
inner:
  %b = lt.i32 %i, 4
  br %b, inner_body, outer_next
inner_body:
  %t = call make(%d)
  %x = call check(%t, %d)
  %sum = add.i32 %sum, %x
  %i = add.i32 %i, 1
  jmp inner
outer_next:
  %d = add.i32 %d, 1
  jmp outer
finish:
  %x = call check(%long, %max)
  %sum = add.i32 %sum, %x
  ret %sum
end
)");
}

Module make_deep_module() {
  return load_ir(R"(
class Cell
  field v: i32
end
fun deep(%n: i32): i32
  regs %mine: ref<Array<Cell?>>, %cell: ref<Cell?>, %junk: ref<Array<i64>>, %s: ref<String>, %v: i32, %r: i32, %b: bool, %k: i32
entry:
  %k = const.i32 2
  %mine = array.new.ref %k
  %cell = new Cell
  field.store.i32 %cell, Cell::v, %n
  array.store.ref %mine, 1, %cell
  %cell = const.null
  %k = const.i32 16
  %junk = array.new.i64 %k
  %s = const.str "frame"
  %b = gt.i32 %n, 0
  br %b, recurse, check
recurse:
  %v = sub.i32 %n, 1
  %r = call deep(%v)
  jmp check
check:
  %cell = array.load.ref %mine, 1
  %v = field.load.i32 %cell, Cell::v
  %b = eq.i32 %v, %n
  br %b, good, bad
good:
  %v = string.len %s
  %r = add.i32 %r, %v
  ret %r
bad:
  %r = const.i32 -1000000
  ret %r
end
)");
}

}  // namespace

TEST(gc_linked_list_survives_many_collections) {
  Module m = make_list_module();
  for (bool stress : {false, true}) {
    bool small = stress || forced_stress();
    int n = small ? 200 : 20000;
    HeapStats st;
    Value v = run_gc(m, "main", {Value::of_i32(n), Value::of_i32(5)}, stress, &st);
    CHECK_EQ(v.as_i32(), n);
    CHECK(st.collections >= (stress ? 1200u : 10u));
    CHECK(st.bytes_copied > 0);
    if (!stress) CHECK(st.capacity > 4096u);  // grew to fit the live list
  }
}

TEST(gc_binary_trees_checksum) {
  Module m = make_trees_module();
  for (bool stress : {false, true}) {
    int max = stress || forced_stress() ? 6 : 12;
    // Trees of depth d have 2^(d+1)-1 nodes; 4 per depth plus the long-lived one.
    int expect = (1 << (max + 1)) - 1;
    for (int d = 1; d <= max; ++d) expect += 4 * ((1 << (d + 1)) - 1);
    HeapStats st;
    CHECK_EQ(run_gc(m, "main", {Value::of_i32(max)}, stress, &st).as_i32(), expect);
    CHECK(st.collections > 1u);
  }
}

TEST(gc_refs_in_registers_of_deep_call_stacks) {
  Module m = make_deep_module();
  for (bool stress : {false, true}) {
    int depth = stress || forced_stress() ? 200 : 3000;
    HeapStats st;
    CHECK_EQ(run_gc(m, "deep", {Value::of_i32(depth)}, stress, &st).as_i32(), 5 * (depth + 1));
    CHECK(st.collections > 1u);
  }
}

TEST(gc_arrays_of_refs) {
  Module m = load_ir(R"(
class Box
  field v: i32
end
fun main(%n: i32): i32
  regs %a: ref<Array<Box?>>, %b: ref<Box?>, %junk: ref<Array<i32>>, %null: ref<Box?>, %i: i32, %v: i32, %sum: i32, %c: bool, %k: i32
entry:
  %a = array.new.ref %n
  jmp fill
fill:
  %c = lt.i32 %i, %n
  br %c, fill_body, sum_init
fill_body:
  %k = const.i32 8
  %junk = array.new.i32 %k
  %v = rem.i32 %i, 3
  %c = eq.i32 %v, 0
  br %c, fill_next, fill_store
fill_store:
  %b = new Box
  field.store.i32 %b, Box::v, %i
  array.store.ref %a, %i, %b
  jmp fill_next
fill_next:
  %i = add.i32 %i, 1
  jmp fill
sum_init:
  %i = const.i32 0
  jmp sum
sum:
  %c = lt.i32 %i, %n
  br %c, sum_body, done
sum_body:
  %b = array.load.ref %a, %i
  %i = add.i32 %i, 1
  %c = eq.ref %b, %null
  br %c, sum, add
add:
  %v = field.load.i32 %b, Box::v
  %sum = add.i32 %sum, %v
  jmp sum
done:
  ret %sum
end
)");
  for (bool stress : {false, true}) {
    int n = stress || forced_stress() ? 300 : 5000;
    int expect = 0;
    for (int i = 0; i < n; ++i)
      if (i % 3) expect += i;
    CHECK_EQ(run_gc(m, "main", {Value::of_i32(n)}, stress).as_i32(), expect);
  }
}

TEST(gc_stress_collects_at_every_allocation) {
  Module m = make_list_module();
  HeapStats st;
  run_gc(m, "main", {Value::of_i32(10), Value::of_i32(2)}, true, &st);
  CHECK_EQ(st.collections, st.objects_allocated);
  CHECK_EQ(st.objects_allocated, 30u);
}

TEST(gc_out_of_memory_from_kit) {
  Module m = make_list_module();
  Vm vm(m, HeapOptions{.initial_size = 4096, .max_size = 16384});
  auto r = vm.call("main", std::vector{Value::of_i32(100000), Value::of_i32(0)});
  REQUIRE(!r.has_value());
  CHECK(r.error().find("out of memory") != std::string::npos);
  CHECK(r.error().find("at build (block 'body')\n  at main (block 'entry')") != std::string::npos);
  // Huge arrays fail cleanly too.
  Module big = load_ir(R"(
fun f()
  regs %a: ref<Array<i64>>, %n: i32
entry:
  %n = const.i32 2147483647
  %a = array.new.i64 %n
  ret
end
)");
  Vm vm2(big, HeapOptions{.max_size = 1 << 20});
  auto r2 = vm2.call("f", {});
  REQUIRE(!r2.has_value());
  CHECK(r2.error().find("out of memory") != std::string::npos);
}

// --- generations ---------------------------------------------------------------

namespace {

Module make_pair_module() {
  return load_ir(R"(
class Pair
  field left: ref<Pair?>
  field right: ref<Pair?>
  field v: i64
end
fun f(%a: ref<Array<Pair?>>)
entry:
  ret
end
)");
}

Object* ref_at(Object* o, uint32_t offset) { return o->load<Object*>(offset); }

}  // namespace

TEST(gc_young_collections_age_and_promote) {
  Module m = make_pair_module();
  TypeTable types(m);
  Heap heap(types.mt_base(), {.initial_size = 64 << 10, .stress_from_env = false, .verify = true});
  HandleScope scope(heap);
  Handle<Object> o(heap, heap.alloc_instance(types.class_mt(0)));
  CHECK(heap.in_heap(o.get()));
  CHECK(!heap.in_old(o.get()));
  for (unsigned i = 0; i < kMaxTenuringThreshold; ++i) {
    Object* before = o.get();
    heap.collect_young();
    CHECK(o.get() != before);  // copied between the survivor spaces
    CHECK(!heap.in_old(o.get()));
  }
  heap.collect_young();
  CHECK(heap.in_old(o.get()));
  Object* promoted = o.get();
  heap.collect_young();
  CHECK(o.get() == promoted);  // young collections leave the old generation alone
  HeapStats st = heap.stats();
  CHECK_EQ(st.young_collections, uint64_t{kMaxTenuringThreshold} + 2);
  CHECK_EQ(st.full_collections, 0u);
  CHECK_EQ(st.bytes_promoted, std::size_t{32});
}

// Young objects reachable only through old ones: the store barrier's cards.
TEST(gc_remembers_old_to_young_references) {
  Module m = make_pair_module();
  TypeTable types(m);
  const uint32_t left = types.field_offset(0, 0), v = types.field_offset(0, 2);
  const MethodTable* arr_mt = types.mt_for(Type::ref_array(Type::ref_class("Pair")));
  REQUIRE(arr_mt != nullptr);
  for (unsigned threads : {1u, 4u}) {
    Heap heap(types.mt_base(), {.initial_size = 64 << 10, .stress_from_env = false, .verify = true, .threads = threads,
               .parallel_threshold = 0});
    HandleScope scope(heap);
    // Large enough to be allocated in the old generation, and to span many cards.
    constexpr uint32_t n = 6000;
    Handle<ArrayObject> arr(heap, heap.alloc_array(arr_mt, n));
    CHECK(heap.in_old(arr.get()));
    Handle<Object> old(heap, heap.alloc_instance(types.class_mt(0)));
    heap.collect();
    CHECK(heap.in_old(old.get()));
    for (int round = 0; round < 3; ++round) {
      for (uint32_t i = 0; i < n; i += 7) {
        Object* p = heap.alloc_instance(types.class_mt(0));
        REQUIRE(p != nullptr);
        p->store<int64_t>(v, i + round);
        heap.store_ref(arr.get(), arr->data() + 8 * std::size_t{i}, p);
      }
      Object* p = heap.alloc_instance(types.class_mt(0));
      p->store<int64_t>(v, 1000 + round);
      heap.store_ref(old.get(), old->bytes() + left, p);
      heap.collect_young();
      for (uint32_t i = 0; i < n; i += 7) {
        Object* q = ref_at(arr.get(), kArrayDataOffset + 8 * i);
        REQUIRE(q != nullptr);
        CHECK(heap.in_heap(q));
        CHECK_EQ(q->load<int64_t>(v), static_cast<int64_t>(i) + round);
      }
      CHECK_EQ(ref_at(old.get(), left)->load<int64_t>(v), 1000 + round);
    }
    CHECK(heap.stats().young_collections >= 3u);
  }
}

// A shared, cyclic object graph churned through young and full collections on
// several threads.
TEST(gc_parallel_graph_survives) {
  Module m = make_pair_module();
  TypeTable types(m);
  const uint32_t left = types.field_offset(0, 0), right = types.field_offset(0, 1), v = types.field_offset(0, 2);
  const MethodTable* arr_mt = types.mt_for(Type::ref_array(Type::ref_class("Pair")));
  REQUIRE(arr_mt != nullptr);
  Heap heap(types.mt_base(), {.initial_size = 256 << 10, .stress_from_env = false, .verify = true, .threads = 4,
             .parallel_threshold = 0});
  HandleScope scope(heap);
  constexpr uint32_t n = 3000;
  Handle<ArrayObject> nodes(heap, heap.alloc_array(arr_mt, n));
  auto node = [&](uint32_t i) { return ref_at(nodes.get(), kArrayDataOffset + 8 * i); };
  std::vector<int64_t> value(n);
  uint32_t seed = 1;
  auto random = [&] { return (seed = seed * 48271 % 2147483647) % n; };
  for (uint32_t step = 0; step < 60000; ++step) {
    Object* p = heap.alloc_instance(types.class_mt(0));
    REQUIRE(p != nullptr);
    const uint32_t i = step < n ? step : random(), a = random(), b = random();
    p->store<int64_t>(v, step);
    heap.store_ref(p, p->bytes() + left, node(a));
    heap.store_ref(p, p->bytes() + right, node(b));
    heap.store_ref(nodes.get(), nodes->data() + 8 * std::size_t{i}, p);
    value[i] = step;
    if (step % 20000 == 19999) heap.collect();
  }
  for (uint32_t i = 0; i < n; ++i) {
    Object* p = node(i);
    REQUIRE(p != nullptr);
    CHECK_EQ(p->load<int64_t>(v), value[i]);
    // Whatever it points to is older and intact.
    for (uint32_t off : {left, right})
      if (Object* q = ref_at(p, off)) CHECK(q->load<int64_t>(v) < value[i]);
  }
  HeapStats st = heap.stats();
  CHECK(st.young_collections > 5u);
  CHECK(st.full_collections >= 3u);
}

// Compiled stores mark cards too: an old array is filled with young boxes.
TEST(gc_compiled_stores_mark_cards) {
  Module m = load_ir(R"(
class Box
  field v: i32
end
class Holder
  field box: ref<Box?>
end
fun fill(%a: ref<Array<Box?>>, %h: ref<Holder>, %round: i32)
  regs %b: ref<Box>, %junk: ref<Array<i32>>, %i: i32, %n: i32, %v: i32, %k: i32, %c: bool
entry:
  %n = array.len %a
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %b = new Box
  %v = add.i32 %i, %round
  field.store.i32 %b, Box::v, %v
  array.store.ref %a, %i, %b
  field.store.ref %h, Holder::box, %b
  %k = const.i32 64
  %junk = array.new.i32 %k
  %i = add.i32 %i, 1
  jmp loop
done:
  ret
end
fun main(%n: i32, %rounds: i32): i32
  regs %a: ref<Array<Box?>>, %h: ref<Holder>, %b: ref<Box?>, %r: i32, %i: i32, %v: i32, %sum: i32, %c: bool
entry:
  %a = array.new.ref %n
  %h = new Holder
  jmp rounds_loop
rounds_loop:
  %c = lt.i32 %r, %rounds
  br %c, round, sum_loop
round:
  call fill(%a, %h, %r)
  %r = add.i32 %r, 1
  jmp rounds_loop
sum_loop:
  %c = lt.i32 %i, %n
  br %c, sum_body, done
sum_body:
  %b = array.load.ref %a, %i
  %v = field.load.i32 %b, Box::v
  %sum = add.i32 %sum, %v
  %i = add.i32 %i, 1
  jmp sum_loop
done:
  %b = field.load.ref %h, Holder::box
  %v = field.load.i32 %b, Box::v
  %sum = add.i32 %sum, %v
  ret %sum
end
)");
  constexpr int n = 4000, rounds = 20;
  const int expect = n * (n - 1) / 2 + n * (rounds - 1) + (n - 1) + (rounds - 1);
  {
    Vm vm(m, HeapOptions{.initial_size = 64 << 10, .stress_from_env = false, .verify = true});
    auto r = vm.call("main", std::vector{Value::of_i32(n), Value::of_i32(rounds)});
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i32(), expect);
    CHECK(vm.heap().stats().young_collections > 10u);
  }
}

TEST(native_buffer_weak_owners_move_and_release) {
  Module m;
  m.classes.push_back(ClassInfo{std::string(kNativeBufferName), {}});
  m.classes.push_back(ClassInfo{"NativeBuffer", {}});
  TypeTable types(m);
  const auto* mt = types.class_mt(0);
  REQUIRE(mt && mt->is_native_buffer && !mt->has_refs());
  Heap heap(types.mt_base(), {.initial_size = 4096, .max_size = 65536, .stress_from_env = false,
                              .verify = true, .threads = 4, .parallel_threshold = 0});
  CHECK(heap.alloc_native_buffer(types.class_mt(1), 8) == nullptr);
  HandleScope scope(heap);
  Handle<NativeBufferObject> first(heap, heap.alloc_native_buffer(mt, 32));
  REQUIRE(first.get());
  REQUIRE(heap.alloc_native_buffer(mt, 64));  // unrooted, leaves a hole in the owner table
  Handle<NativeBufferObject> last(heap, heap.alloc_native_buffer(mt, 128));
  REQUIRE(last.get());
  auto* data = heap.native_bytes(last.get()).data();
  data[127] = 42;
  CHECK_EQ(heap.stats().native_bytes, 224u);
  heap.collect_young();
  CHECK_EQ(heap.stats().native_bytes, 160u);
  CHECK(heap.native_bytes(last.get()).data() == data);
  heap.collect();
  CHECK(heap.in_old(last.get()));
  first.set(nullptr);
  heap.collect_young();  // old owners survive young collections
  CHECK_EQ(heap.stats().native_bytes, 160u);
  heap.collect();
  CHECK_EQ(heap.stats().native_bytes, 128u);
  REQUIRE(heap.native_bytes(last.get()).data() == data);
  CHECK_EQ(data[127], 42);
  heap.close_native_buffer(last.get());
  heap.close_native_buffer(last.get());
  CHECK(heap.native_bytes(last.get()).data() == nullptr);
  heap.collect();
  CHECK_EQ(heap.stats().native_bytes, 0u);
}

TEST(native_buffer_pressure_reclaims_before_retry) {
  Module m;
  m.classes.push_back(ClassInfo{std::string(kNativeBufferName), {}});
  TypeTable types(m);
  const auto* mt = types.class_mt(0);
  Heap heap(types.mt_base(), {.initial_size = 4096, .max_size = 65536, .stress_from_env = false});
  REQUIRE(heap.alloc_native_buffer(mt, 40000));
  HandleScope scope(heap);
  Handle<NativeBufferObject> live(heap, heap.alloc_native_buffer(mt, 40000));
  REQUIRE(live.get());
  CHECK_EQ(heap.stats().full_collections, 1u);
  CHECK_EQ(heap.stats().native_bytes, 40000u);
  CHECK(heap.alloc_native_buffer(mt, 40000) == nullptr);
  CHECK(heap.alloc_native_buffer(mt, SIZE_MAX) == nullptr);
  CHECK_EQ(heap.native_bytes(live.get()).size(), 40000u);
  CHECK(heap.alloc_array(types.u8_array_mt(), 30000) == nullptr);
  live.set(nullptr);
  heap.collect();
  CHECK_EQ(heap.stats().native_bytes, 0u);
  REQUIRE(heap.alloc_array(types.u8_array_mt(), 30000));
}
