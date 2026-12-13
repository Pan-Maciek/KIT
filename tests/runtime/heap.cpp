// Runtime tests: object layout, MethodTables, the generational GC, roots
// (frames of deep call stacks, handles), image strings, stress mode.

#include <cstdlib>
#include <format>

#include "ir/builder.h"
#include "ir/verifier.h"
#include "runtime/heap.h"
#include "runtime/layout.h"
#include "runtime/log.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module finish(Module m) {
  auto linked = m.link();
  if (!linked) std::println(stderr, "  link: {}", linked.error());
  REQUIRE(linked.has_value());
  auto errs = verify(m);
  for (const auto& e : errs) std::println(stderr, "  verify: {}", e);
  REQUIRE(errs.empty());
  return m;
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
  // refs c, f, h at 16, 24, 32; then 8-byte b, g; then i32 d; then 1-byte a, e.
  CHECK_EQ(l.field_offsets[2], 16u);
  CHECK_EQ(l.field_offsets[5], 24u);
  CHECK_EQ(l.field_offsets[7], 32u);
  CHECK_EQ(l.field_offsets[1], 40u);
  CHECK_EQ(l.field_offsets[6], 48u);
  CHECK_EQ(l.field_offsets[3], 56u);
  CHECK_EQ(l.field_offsets[0], 60u);
  CHECK_EQ(l.field_offsets[4], 61u);
  CHECK_EQ(l.instance_size, 64u);
  REQUIRE(l.ref_runs.size() == 1);
  CHECK(l.ref_runs[0] == (GcRun{16, 3}));
}

TEST(layout_small_classes) {
  ClassLayout empty = compute_class_layout(ClassInfo{"E", {}});
  CHECK_EQ(empty.instance_size, kObjectHeaderSize);
  CHECK(empty.ref_runs.empty());
  ClassLayout one = compute_class_layout(ClassInfo{"I", {{"x", Type::i32()}}});
  CHECK_EQ(one.field_offsets[0], 16u);
  CHECK_EQ(one.instance_size, 24u);
  ClassLayout bytes = compute_class_layout(ClassInfo{"B", {{"x", Type::u8()}, {"y", Type::bool_()}, {"z", Type::i32()}}});
  CHECK_EQ(bytes.field_offsets[2], 16u);
  CHECK_EQ(bytes.field_offsets[0], 20u);
  CHECK_EQ(bytes.field_offsets[1], 21u);
  CHECK_EQ(bytes.instance_size, 24u);
}

TEST(layout_type_table) {
  Module m;
  ClassInfo cls;
  cls.name = "Node";
  cls.fields.push_back({"next", Type::ref_class("Node"), false, {}});
  cls.fields.push_back({"value", Type::i32(), false, {}});
  cls.fields.push_back({"grid", Type::ref_array(Type::ref_array(Type::f64())), false, {}});
  m.classes.push_back(std::move(cls));
  {
    FunctionBuilder fb("f", Type::ref_array(Type::u8()).or_null());
    fb.param("a", Type::ref_array(Type::ref_class("Node")));
    fb.reg("s", Type::ref_string());
    Reg b = fb.reg("b", Type::ref_array(Type::u8()).or_null());
    fb.reg("r", Type::ref());
    fb.reg("x", Type::ref_array(Type::ref_string()));
    fb.at(fb.block("entry"));
    fb.ret(b);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  TypeTable t(m);
  const MethodTable* node = t.class_mt(0);
  CHECK(node->kind == ObjectKind::Class);
  CHECK_EQ(node->name, std::string("Node"));
  CHECK_EQ(node->base_size, 40u);  // header + 2 refs + i32, padded
  CHECK(node->has_refs());
  REQUIRE(node->ref_runs.size() == 1);
  CHECK(node->ref_runs[0] == (GcRun{16, 2}));
  CHECK_EQ(t.field_offset(0, 1), 32u);
  CHECK(t.mt_for(Type::ref_class("Node")) == node);

  const MethodTable* nodes = t.mt_for(Type::ref_array(Type::ref_class("Node")));
  REQUIRE(nodes != nullptr);
  CHECK(nodes->kind == ObjectKind::Array);
  CHECK(nodes->element_kind == TypeKind::Ref);
  CHECK(nodes->element == node);
  CHECK_EQ(nodes->component_size, 8u);
  CHECK(nodes->has_refs());

  const MethodTable* u8s = t.mt_for(Type::ref_array(Type::u8()));
  REQUIRE(u8s != nullptr);
  CHECK_EQ(u8s->component_size, 1u);
  CHECK(!u8s->has_refs());
  CHECK(u8s->element == nullptr);

  // ref<Array<Array<f64>>> (field type) and its element ref<Array<f64>> were both created.
  const MethodTable* grid = t.mt_for(Type::ref_array(Type::ref_array(Type::f64())));
  REQUIRE(grid != nullptr);
  CHECK(grid->element == t.mt_for(Type::ref_array(Type::f64())));
  CHECK(grid->element != nullptr && grid->element->component_size == 8u);

  CHECK(t.mt_for(Type::ref_string()) == t.string_mt());
  CHECK(t.string_mt()->kind == ObjectKind::Class);
  CHECK_EQ(t.string_mt()->base_size, sizeof(StringObject));
  CHECK(t.string_mt()->element == t.mt_for(Type::ref_array(Type::u8(), ArrayKind::Immutable)));
  CHECK(t.mt_for(Type::ref()) == nullptr);
  CHECK(t.mt_for(Type::i32()) == nullptr);
  CHECK_EQ(array_size(4, 3), std::size_t{40});
  CHECK_EQ(array_size(1, 1), std::size_t{32});
  CHECK_EQ(array_size(1, 8), std::size_t{32});
  CHECK_EQ(array_size(1, 9), std::size_t{40});
}

// --- GC with C++-held objects -------------------------------------------------

TEST(heap_handles_survive_and_move) {
  Module m;
  ClassInfo box;
  box.name = "Box";
  box.fields.push_back({"next", Type::ref_class("Box"), false, {}});
  box.fields.push_back({"v", Type::i64(), false, {}});
  m.classes.push_back(std::move(box));
  m = finish(std::move(m));
  TypeTable types(m);
  for (bool stress : {false, true}) {
    Heap heap(small_heap(stress));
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

TEST(heap_handle_scope_releases_roots) {
  Module m;
  ClassInfo box;
  box.name = "Box";
  box.fields.push_back({"v", Type::i64(), false, {}});
  m.classes.push_back(std::move(box));
  m = finish(std::move(m));
  TypeTable types(m);
  Heap heap(small_heap(false));
  {
    HandleScope outer(heap);
    Handle<Object> keep(heap, heap.alloc_instance(types.class_mt(0)));
    {
      HandleScope inner(heap);
      for (int i = 0; i < 10; ++i) Handle<Object> h(heap, heap.alloc_instance(types.class_mt(0)));
      heap.collect();
      CHECK_EQ(heap.stats().live_after_last_gc, std::size_t{11 * 24});
    }
    heap.collect();
    CHECK_EQ(heap.stats().live_after_last_gc, std::size_t{24});
    CHECK(heap.in_heap(keep.get()));
  }
  heap.collect();
  CHECK_EQ(heap.stats().live_after_last_gc, std::size_t{0});
}

TEST(heap_strings_gc_and_image) {
  Module m;
  TypeTable types(m);
  Heap heap(small_heap(true));
  StringObject* lit = heap.alloc_image_string(types.string_mt(), "literal");
  CHECK(heap.in_image(lit));
  CHECK((lit->flags & kObjectInImage) != 0);
  HandleScope scope(heap);
  Handle<StringObject> s(heap, heap.alloc_string(types.string_mt(), "héllo"));
  Handle<StringObject> image(heap, lit);
  for (int i = 0; i < 100; ++i) heap.alloc_string(types.string_mt(), std::format("garbage {}", i));
  CHECK_EQ(s->view(), std::string_view("héllo"));
  CHECK_EQ(s->byte_length, 6u);
  CHECK_EQ(s->c_str()[6], '\0');
  CHECK(image.get() == lit);  // image objects never move
  CHECK_EQ(lit->view(), std::string_view("literal"));
}

TEST(heap_arrays_of_refs_from_cpp) {
  Module m;
  ClassInfo box;
  box.name = "Box";
  box.fields.push_back({"v", Type::i32(), false, {}});
  m.classes.push_back(std::move(box));
  {
    FunctionBuilder fb("f", Type::void_());
    fb.param("a", Type::ref_array(Type::ref_class("Box")));
    fb.at(fb.block("entry"));
    fb.ret();
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  TypeTable types(m);
  const MethodTable* arr_mt = types.mt_for(Type::ref_array(Type::ref_class("Box")));
  REQUIRE(arr_mt != nullptr);
  Heap heap(small_heap(true));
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
  CHECK_EQ(heap.stats().live_after_last_gc, array_size(8, 50) + 25 * 24);
}

TEST(heap_out_of_memory_is_reported) {
  Module m;
  TypeTable types(m);
  Heap heap({.initial_size = 4096, .max_size = 8192});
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
  node.fields.push_back({"next", Type::ref_class("Node").or_null(), false, {}});
  node.fields.push_back({"value", Type::i32(), false, {}});
  m.classes.push_back(std::move(node));

  Type node_ref = Type::ref_class("Node").or_null();
  {
    FunctionBuilder fb("build", node_ref);
    Reg n = fb.param("n", Type::i32());
    Reg head = fb.reg("head", node_ref);
    Reg rnode = fb.reg("node", node_ref);
    Reg i = fb.reg("i", Type::i32());
    Reg c = fb.reg("c", Type::bool_());
    BlockId entry = fb.block("entry"), loop = fb.block("loop"), body = fb.block("body"), done = fb.block("done");
    fb.at(entry);
    fb.jmp(loop);
    fb.at(loop);
    fb.binary(Op::Lt, c, i, n, TypeKind::I32);
    fb.br(c, body, done);
    fb.at(body);
    fb.new_object(rnode, "Node");
    fb.field_store(Op::FieldStore, rnode, "Node", "value", i, TypeKind::I32);
    fb.field_store(Op::FieldStore, rnode, "Node", "next", head, TypeKind::Ref);
    fb.mov(head, rnode);
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.jmp(loop);
    fb.at(done);
    fb.ret(head);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("main", Type::i32());
    Reg n = fb.param("n", Type::i32());
    Reg rounds = fb.param("rounds", Type::i32());
    Reg list = fb.reg("list", node_ref);
    Reg junk = fb.reg("junk", node_ref);
    Reg p = fb.reg("p", node_ref);
    Reg rnull = fb.reg("null", node_ref);
    Reg i = fb.reg("i", Type::i32());
    Reg v = fb.reg("v", Type::i32());
    Reg expect = fb.reg("expect", Type::i32());
    Reg c = fb.reg("c", Type::bool_());
    BlockId entry = fb.block("entry"), churn = fb.block("churn"), churn_body = fb.block("churn_body"),
            check = fb.block("check"), walk = fb.block("walk"), walk_body = fb.block("walk_body"),
            next = fb.block("next"), bad = fb.block("bad"), done = fb.block("done");
    fb.at(entry);
    fb.call(list, "build", {n});
    fb.jmp(churn);
    fb.at(churn);
    fb.binary(Op::Lt, c, i, rounds, TypeKind::I32);
    fb.br(c, churn_body, check);
    fb.at(churn_body);
    fb.call(junk, "build", {n});
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.jmp(churn);
    fb.at(check);
    fb.mov(p, list);
    fb.binary_imm(Op::Sub, expect, n, 1, TypeKind::I32);
    fb.const_i32(i, 0);
    fb.jmp(walk);
    fb.at(walk);
    fb.binary(Op::Eq, c, p, rnull, TypeKind::Ref);
    fb.br(c, done, walk_body);
    fb.at(walk_body);
    fb.field_load(Op::FieldLoad, v, p, "Node", "value", TypeKind::I32);
    fb.binary(Op::Ne, c, v, expect, TypeKind::I32);
    fb.br(c, bad, next);
    fb.at(next);
    fb.binary_imm(Op::Sub, expect, expect, 1, TypeKind::I32);
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.field_load(Op::FieldLoad, p, p, "Node", "next", TypeKind::Ref);
    fb.jmp(walk);
    fb.at(bad);
    fb.const_i32(i, -1);
    fb.ret(i);
    fb.at(done);
    fb.ret(i);
    m.functions.push_back(fb.finish());
  }
  return finish(std::move(m));
}

Module make_trees_module() {
  Module m;
  Type tree_ref = Type::ref_class("Tree");
  ClassInfo tree;
  tree.name = "Tree";
  tree.fields.push_back({"left", tree_ref, false, {}});
  tree.fields.push_back({"right", tree_ref, false, {}});
  tree.fields.push_back({"depth", Type::i32(), false, {}});
  m.classes.push_back(std::move(tree));

  {
    FunctionBuilder fb("make", tree_ref);
    Reg d = fb.param("d", Type::i32());
    Reg t = fb.reg("t", tree_ref);
    Reg c = fb.reg("c", tree_ref);
    Reg b = fb.reg("b", Type::bool_());
    BlockId entry = fb.block("entry"), kids = fb.block("kids"), done = fb.block("done");
    fb.at(entry);
    fb.new_object(t, "Tree");
    fb.field_store(Op::FieldStore, t, "Tree", "depth", d, TypeKind::I32);
    fb.binary_imm(Op::Gt, b, d, 0, TypeKind::I32);
    fb.br(b, kids, done);
    fb.at(kids);
    fb.binary_imm(Op::Sub, d, d, 1, TypeKind::I32);
    fb.call(c, "make", {d});
    fb.field_store(Op::FieldStore, t, "Tree", "left", c, TypeKind::Ref);
    fb.call(c, "make", {d});
    fb.field_store(Op::FieldStore, t, "Tree", "right", c, TypeKind::Ref);
    fb.jmp(done);
    fb.at(done);
    fb.ret(t);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("check", Type::i32());
    Reg t = fb.param("t", tree_ref);
    Reg d = fb.param("d", Type::i32());
    Reg l = fb.reg("l", tree_ref);
    Reg r = fb.reg("r", tree_ref);
    Reg rnull = fb.reg("null", tree_ref.or_null());
    Reg b = fb.reg("b", Type::bool_());
    Reg x = fb.reg("x", Type::i32());
    Reg y = fb.reg("y", Type::i32());
    BlockId entry = fb.block("entry"), bad = fb.block("bad"), ok = fb.block("ok"), leaf = fb.block("leaf"),
            inner = fb.block("inner");
    fb.at(entry);
    fb.field_load(Op::FieldLoad, x, t, "Tree", "depth", TypeKind::I32);
    fb.binary(Op::Ne, b, x, d, TypeKind::I32);
    fb.br(b, bad, ok);
    fb.at(bad);
    fb.const_i32(x, -1000000);
    fb.ret(x);
    fb.at(ok);
    fb.field_load(Op::FieldLoad, l, t, "Tree", "left", TypeKind::Ref);
    fb.binary(Op::Eq, b, l, rnull, TypeKind::Ref);
    fb.br(b, leaf, inner);
    fb.at(leaf);
    fb.const_i32(x, 1);
    fb.ret(x);
    fb.at(inner);
    fb.field_load(Op::FieldLoad, r, t, "Tree", "right", TypeKind::Ref);
    fb.binary_imm(Op::Sub, d, d, 1, TypeKind::I32);
    fb.call(x, "check", {l, d});
    fb.call(y, "check", {r, d});
    fb.binary(Op::Add, x, x, y, TypeKind::I32);
    fb.binary_imm(Op::Add, x, x, 1, TypeKind::I32);
    fb.ret(x);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("main", Type::i32());
    Reg max = fb.param("max", Type::i32());
    Reg rlong = fb.reg("long", tree_ref);
    Reg t = fb.reg("t", tree_ref);
    Reg d = fb.reg("d", Type::i32());
    Reg i = fb.reg("i", Type::i32());
    Reg sum = fb.reg("sum", Type::i32());
    Reg x = fb.reg("x", Type::i32());
    Reg b = fb.reg("b", Type::bool_());
    BlockId entry = fb.block("entry"), outer = fb.block("outer"), inner_init = fb.block("inner_init"),
            inner = fb.block("inner"), inner_body = fb.block("inner_body"), outer_next = fb.block("outer_next"),
            finish_blk = fb.block("finish");
    fb.at(entry);
    fb.call(rlong, "make", {max});
    fb.const_i32(d, 1);
    fb.jmp(outer);
    fb.at(outer);
    fb.binary(Op::Le, b, d, max, TypeKind::I32);
    fb.br(b, inner_init, finish_blk);
    fb.at(inner_init);
    fb.const_i32(i, 0);
    fb.jmp(inner);
    fb.at(inner);
    fb.binary_imm(Op::Lt, b, i, 4, TypeKind::I32);
    fb.br(b, inner_body, outer_next);
    fb.at(inner_body);
    fb.call(t, "make", {d});
    fb.call(x, "check", {t, d});
    fb.binary(Op::Add, sum, sum, x, TypeKind::I32);
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.jmp(inner);
    fb.at(outer_next);
    fb.binary_imm(Op::Add, d, d, 1, TypeKind::I32);
    fb.jmp(outer);
    fb.at(finish_blk);
    fb.call(x, "check", {rlong, max});
    fb.binary(Op::Add, sum, sum, x, TypeKind::I32);
    fb.ret(sum);
    m.functions.push_back(fb.finish());
  }
  return finish(std::move(m));
}

Module make_deep_module() {
  Module m;
  ClassInfo cell;
  cell.name = "Cell";
  cell.fields.push_back({"v", Type::i32(), false, {}});
  m.classes.push_back(std::move(cell));

  FunctionBuilder fb("deep", Type::i32());
  Reg n = fb.param("n", Type::i32());
  Type cell_null = Type::ref_class("Cell").or_null();
  Reg mine = fb.reg("mine", Type::ref_array(cell_null));
  Reg rcell = fb.reg("cell", cell_null);
  Reg junk = fb.reg("junk", Type::ref_array(Type::i64()));
  Reg s = fb.reg("s", Type::ref_string());
  Reg v = fb.reg("v", Type::i32());
  Reg r = fb.reg("r", Type::i32());
  Reg b = fb.reg("b", Type::bool_());
  Reg k = fb.reg("k", Type::i32());
  BlockId entry = fb.block("entry"), recurse = fb.block("recurse"), check = fb.block("check"),
          good = fb.block("good"), bad = fb.block("bad");
  fb.at(entry);
  fb.const_i32(k, 2);
  fb.unary(Op::ArrayNew, mine, k, TypeKind::Ref);
  fb.new_object(rcell, "Cell");
  fb.field_store(Op::FieldStore, rcell, "Cell", "v", n, TypeKind::I32);
  fb.array_store_imm(Op::ArrayStore, mine, 1, rcell, TypeKind::Ref);
  fb.const_null(rcell);
  fb.const_i32(k, 16);
  fb.unary(Op::ArrayNew, junk, k, TypeKind::I64);
  fb.const_str(s, "frame");
  fb.binary_imm(Op::Gt, b, n, 0, TypeKind::I32);
  fb.br(b, recurse, check);
  fb.at(recurse);
  fb.binary_imm(Op::Sub, v, n, 1, TypeKind::I32);
  fb.call(r, "deep", {v});
  fb.jmp(check);
  fb.at(check);
  fb.binary_imm(Op::ArrayLoad, rcell, mine, 1, TypeKind::Ref);
  fb.field_load(Op::FieldLoad, v, rcell, "Cell", "v", TypeKind::I32);
  fb.binary(Op::Eq, b, v, n, TypeKind::I32);
  fb.br(b, good, bad);
  fb.at(good);
  fb.unary(Op::StringLen, v, s);
  fb.binary(Op::Add, r, r, v, TypeKind::I32);
  fb.ret(r);
  fb.at(bad);
  fb.const_i32(r, -1000000);
  fb.ret(r);
  m.functions.push_back(fb.finish());
  return finish(std::move(m));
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
  Module m;
  ClassInfo box;
  box.name = "Box";
  box.fields.push_back({"v", Type::i32(), false, {}});
  m.classes.push_back(std::move(box));
  {
    FunctionBuilder fb("main", Type::i32());
    Reg n = fb.param("n", Type::i32());
    Type box_ref = Type::ref_class("Box");
    Reg a = fb.reg("a", Type::ref_array(box_ref));
    Reg b = fb.reg("b", box_ref);
    Reg junk = fb.reg("junk", Type::ref_array(Type::i32()));
    Reg rnull = fb.reg("null", box_ref.or_null());
    Reg i = fb.reg("i", Type::i32());
    Reg v = fb.reg("v", Type::i32());
    Reg sum = fb.reg("sum", Type::i32());
    Reg c = fb.reg("c", Type::bool_());
    Reg k = fb.reg("k", Type::i32());
    BlockId entry = fb.block("entry"), fill = fb.block("fill"), fill_body = fb.block("fill_body"),
            fill_store = fb.block("fill_store"), fill_next = fb.block("fill_next"), sum_init = fb.block("sum_init"),
            sum_blk = fb.block("sum"), sum_body = fb.block("sum_body"), add = fb.block("add"), done = fb.block("done");
    fb.at(entry);
    fb.unary(Op::ArrayNew, a, n, TypeKind::Ref);
    fb.jmp(fill);
    fb.at(fill);
    fb.binary(Op::Lt, c, i, n, TypeKind::I32);
    fb.br(c, fill_body, sum_init);
    fb.at(fill_body);
    fb.const_i32(k, 8);
    fb.unary(Op::ArrayNew, junk, k, TypeKind::I32);
    fb.binary_imm(Op::Rem, v, i, 3, TypeKind::I32);
    fb.binary_imm(Op::Eq, c, v, 0, TypeKind::I32);
    fb.br(c, fill_next, fill_store);
    fb.at(fill_store);
    fb.new_object(b, "Box");
    fb.field_store(Op::FieldStore, b, "Box", "v", i, TypeKind::I32);
    fb.array_store(Op::ArrayStore, a, i, b, TypeKind::Ref);
    fb.jmp(fill_next);
    fb.at(fill_next);
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.jmp(fill);
    fb.at(sum_init);
    fb.const_i32(i, 0);
    fb.jmp(sum_blk);
    fb.at(sum_blk);
    fb.binary(Op::Lt, c, i, n, TypeKind::I32);
    fb.br(c, sum_body, done);
    fb.at(sum_body);
    fb.binary(Op::ArrayLoad, b, a, i, TypeKind::Ref);
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.binary(Op::Eq, c, b, rnull, TypeKind::Ref);
    fb.br(c, sum_blk, add);
    fb.at(add);
    fb.field_load(Op::FieldLoad, v, b, "Box", "v", TypeKind::I32);
    fb.binary(Op::Add, sum, sum, v, TypeKind::I32);
    fb.jmp(sum_blk);
    fb.at(done);
    fb.ret(sum);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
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
  Module big;
  {
    FunctionBuilder fb("f", Type::void_());
    Reg a = fb.reg("a", Type::ref_array(Type::i64()));
    Reg n = fb.reg("n", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(n, 2147483647);
    fb.unary(Op::ArrayNew, a, n, TypeKind::I64);
    fb.ret();
    big.functions.push_back(fb.finish());
  }
  big = finish(std::move(big));
  Vm vm2(big, HeapOptions{.max_size = 1 << 20});
  auto r2 = vm2.call("f", {});
  REQUIRE(!r2.has_value());
  CHECK(r2.error().find("out of memory") != std::string::npos);
}

// --- generations ---------------------------------------------------------------

namespace {

Module make_pair_module() {
  Module m;
  ClassInfo pair;
  pair.name = "Pair";
  pair.fields.push_back({"left", Type::ref_class("Pair").or_null(), false, {}});
  pair.fields.push_back({"right", Type::ref_class("Pair").or_null(), false, {}});
  pair.fields.push_back({"v", Type::i64(), false, {}});
  m.classes.push_back(std::move(pair));
  FunctionBuilder fb("f", Type::void_());
  fb.param("a", Type::ref_array(Type::ref_class("Pair").or_null()));
  fb.at(fb.block("entry"));
  fb.ret();
  m.functions.push_back(fb.finish());
  return finish(std::move(m));
}

Object* ref_at(Object* o, uint32_t offset) { return o->load<Object*>(offset); }

}  // namespace

TEST(gc_young_collections_age_and_promote) {
  Module m = make_pair_module();
  TypeTable types(m);
  Heap heap({.initial_size = 64 << 10, .stress_from_env = false, .verify = true});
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
  CHECK_EQ(st.bytes_promoted, std::size_t{40});
}

// Young objects reachable only through old ones: the store barrier's cards.
TEST(gc_remembers_old_to_young_references) {
  Module m = make_pair_module();
  TypeTable types(m);
  const uint32_t left = types.field_offset(0, 0), v = types.field_offset(0, 2);
  const MethodTable* arr_mt = types.mt_for(Type::ref_array(Type::ref_class("Pair")));
  REQUIRE(arr_mt != nullptr);
  for (unsigned threads : {1u, 4u}) {
    Heap heap({.initial_size = 64 << 10, .stress_from_env = false, .verify = true, .threads = threads,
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
  Heap heap({.initial_size = 256 << 10, .stress_from_env = false, .verify = true, .threads = 4,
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
  Module m;
  ClassInfo box;
  box.name = "Box";
  box.fields.push_back({"v", Type::i32(), false, {}});
  m.classes.push_back(std::move(box));
  ClassInfo holder;
  holder.name = "Holder";
  holder.fields.push_back({"box", Type::ref_class("Box").or_null(), false, {}});
  m.classes.push_back(std::move(holder));

  Type box_null = Type::ref_class("Box").or_null();
  Type box_arr = Type::ref_array(box_null);
  Type holder_ref = Type::ref_class("Holder");
  {
    FunctionBuilder fb("fill", Type::void_());
    Reg a = fb.param("a", box_arr);
    Reg h = fb.param("h", holder_ref);
    Reg round = fb.param("round", Type::i32());
    Reg b = fb.reg("b", Type::ref_class("Box"));
    Reg junk = fb.reg("junk", Type::ref_array(Type::i32()));
    Reg i = fb.reg("i", Type::i32());
    Reg n = fb.reg("n", Type::i32());
    Reg v = fb.reg("v", Type::i32());
    Reg k = fb.reg("k", Type::i32());
    Reg c = fb.reg("c", Type::bool_());
    BlockId entry = fb.block("entry"), loop = fb.block("loop"), body = fb.block("body"), done = fb.block("done");
    fb.at(entry);
    fb.unary(Op::ArrayLen, n, a);
    fb.jmp(loop);
    fb.at(loop);
    fb.binary(Op::Lt, c, i, n, TypeKind::I32);
    fb.br(c, body, done);
    fb.at(body);
    fb.new_object(b, "Box");
    fb.binary(Op::Add, v, i, round, TypeKind::I32);
    fb.field_store(Op::FieldStore, b, "Box", "v", v, TypeKind::I32);
    fb.array_store(Op::ArrayStore, a, i, b, TypeKind::Ref);
    fb.field_store(Op::FieldStore, h, "Holder", "box", b, TypeKind::Ref);
    fb.const_i32(k, 64);
    fb.unary(Op::ArrayNew, junk, k, TypeKind::I32);
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.jmp(loop);
    fb.at(done);
    fb.ret();
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("main", Type::i32());
    Reg n = fb.param("n", Type::i32());
    Reg rounds = fb.param("rounds", Type::i32());
    Reg a = fb.reg("a", box_arr);
    Reg h = fb.reg("h", holder_ref);
    Reg b = fb.reg("b", box_null);
    Reg r = fb.reg("r", Type::i32());
    Reg i = fb.reg("i", Type::i32());
    Reg v = fb.reg("v", Type::i32());
    Reg sum = fb.reg("sum", Type::i32());
    Reg c = fb.reg("c", Type::bool_());
    BlockId entry = fb.block("entry"), rounds_loop = fb.block("rounds_loop"), round = fb.block("round"),
            sum_loop = fb.block("sum_loop"), sum_body = fb.block("sum_body"), done = fb.block("done");
    fb.at(entry);
    fb.unary(Op::ArrayNew, a, n, TypeKind::Ref);
    fb.new_object(h, "Holder");
    fb.jmp(rounds_loop);
    fb.at(rounds_loop);
    fb.binary(Op::Lt, c, r, rounds, TypeKind::I32);
    fb.br(c, round, sum_loop);
    fb.at(round);
    fb.call(kNoReg, "fill", {a, h, r});
    fb.binary_imm(Op::Add, r, r, 1, TypeKind::I32);
    fb.jmp(rounds_loop);
    fb.at(sum_loop);
    fb.binary(Op::Lt, c, i, n, TypeKind::I32);
    fb.br(c, sum_body, done);
    fb.at(sum_body);
    fb.binary(Op::ArrayLoad, b, a, i, TypeKind::Ref);
    fb.field_load(Op::FieldLoad, v, b, "Box", "v", TypeKind::I32);
    fb.binary(Op::Add, sum, sum, v, TypeKind::I32);
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.jmp(sum_loop);
    fb.at(done);
    fb.field_load(Op::FieldLoad, b, h, "Holder", "box", TypeKind::Ref);
    fb.field_load(Op::FieldLoad, v, b, "Box", "v", TypeKind::I32);
    fb.binary(Op::Add, sum, sum, v, TypeKind::I32);
    fb.ret(sum);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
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
