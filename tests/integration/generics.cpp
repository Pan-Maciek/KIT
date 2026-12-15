// Generic IR (docs/internals/ir.md "Generics"): type parameters, instantiated types,
// `.t` ops, call type arguments, per-instantiation MethodTables and layouts,
// VM quickening, reified type tests, and the verifier rules.

#include "generic_modules.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "runtime/object.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;
using kit::test::kEqHash;
using kit::test::kGenerics;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  return std::move(*m);
}

// Runs fn with a normal heap and in GC stress mode; both must agree.
Value run(const Module& m, std::string_view fn, std::vector<Value> args = {}, std::string* out = nullptr) {
  Value result;
  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    std::string captured;
    vm.capture_output = &captured;
    auto r = vm.call(fn, args);
    if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
    REQUIRE(r.has_value());
    if (!stress) {
      result = *r;
      if (out) *out = captured;
    } else {
      if (!r->type.is_ref()) CHECK_EQ(r->bits, result.bits);
      if (out) CHECK_EQ(captured, *out);
    }
  }
  return result;
}

std::string run_error(const Module& m, std::string_view fn) {
  Vm vm(m);
  auto r = vm.call(fn, {});
  REQUIRE(!r.has_value());
  return r.error();
}

void expect_contains(const std::string& haystack, std::string_view needle) {
  if (haystack.find(needle) == std::string::npos) {
    std::println(stderr, "  expected to find: {}\n  in: {}", needle, haystack);
    CHECK(false);
  }
}

}  // namespace

TEST(generics_containers) {
  Module m = load(kGenerics);
  CHECK_EQ(run(m, "sum_i32", {Value::of_i32(100)}).as_i32(), 4950);
  CHECK_EQ(run(m, "sum_f64", {Value::of_i32(10)}).as_f64(), 22.5);
  CHECK_EQ(run(m, "count_bools", {Value::of_i32(11)}).as_i32(), 6);
  CHECK_EQ(run(m, "sum_nodes", {Value::of_i32(50)}).as_i32(), 1225 + 100);
  CHECK_EQ(run(m, "nested", {Value::of_i32(10)}).as_i32(), 45 + 2);
}

TEST(generics_dispatch_and_bounds) {
  Module m = load(kGenerics);
  CHECK_EQ(run(m, "dispatch").as_i32(), 10 + 1100 + 1100 + 10000 + 10000 + 1);
}

TEST(generics_reified) {
  Module m = load(kGenerics);
  // 64 and 128 were Box<String?> counted as Box<String>. 256 and 512 are the nullable tests. 32 would be an IntBox
  // counted as a Box<i32>: it is a class of its own, not a subclass.
  CHECK_EQ(run(m, "reified").as_i32(), 1 + 4 + 8 + 256 + 512 + 3000);
  expect_contains(run_error(m, "bad_cast"), "cannot cast Box<i32> to Box<f64>\n  at unbox (block 'entry')");
}

TEST(generics_default_and_nullable_params) {
  Module m = load(kGenerics);
  CHECK_EQ(run(m, "defaults").as_i32(), 0);
  expect_contains(run_error(m, "read_cleared"), "uninitialized non-null value in 'array.load.ref'");
  CHECK_EQ(run(m, "opt_ok").as_i32(), 3);
  CHECK_EQ(run(m, "opt_prim").as_i32(), 7);
  Vm vm(m);
  expect_contains(vm.call("id", std::vector{Value::of_i32(1)}).error(), "cannot call generic function 'id' from the host");
}

// One MethodTable and layout per exact instantiation. The outer nullable bit
// shares a table; argument nullability does not.
TEST(generics_method_tables) {
  Module m = load(kGenerics);
  TypeTable t(m);
  auto box = [&](Type arg) { return t.mt_for(Type::ref_class("Box", std::vector{arg})); };
  const std::byte* const base = t.mt_base();
  auto refs = [&](const MethodTable* mt) { return mt->ref_runs.span(base); };
  auto offsets = [&](const MethodTable* mt) { return mt->field_offsets.span(base); };
  const MethodTable* bi = box(Type::i32());
  const MethodTable* bs = box(Type::ref_string());
  const MethodTable* bsn = box(Type::ref_string().or_null());
  const MethodTable* bf = box(Type::f64());
  REQUIRE(bi && bs && bsn && bf);
  CHECK(bi != bs && bi != bf && bs != bf && bs != bsn);
  CHECK(t.mt_for(Type::ref_class("Box", std::vector{Type::ref_string()}).or_null()) == bs);
  CHECK(t.mt_for(Type::ref_class("Box", std::vector{Type::ref_string().or_null()}).or_null()) == bsn);
  CHECK(box(Type::i32()) == bi);
  CHECK_EQ(bsn->name_view(base), std::string("Box<String?>"));
  CHECK(bsn->base_size == bs->base_size);
  CHECK(std::ranges::equal(refs(bsn), refs(bs)));
  CHECK(std::ranges::equal(offsets(bsn), offsets(bs)));
  REQUIRE(bs->type_args.size() == 1 && bsn->type_args.size() == 1);
  CHECK(bs->type_args.span(base)[0] == Type::ref_string());
  CHECK(bsn->type_args.span(base)[0] == Type::ref_string().or_null());
  const MethodTable* gs = t.mt_for(Type::ref_class("Getter", std::vector{Type::ref_string()}));
  const MethodTable* gsn = t.mt_for(Type::ref_class("Getter", std::vector{Type::ref_string().or_null()}));
  REQUIRE(gs && gsn && gs != gsn);
  CHECK(bs->is_subtype_of(gs, base));
  CHECK(!bs->is_subtype_of(gsn, base));
  CHECK(bsn->is_subtype_of(gsn, base));
  CHECK(!bsn->is_subtype_of(gs, base));
  const MethodTable* as = t.mt_for(Type::ref_array(Type::ref_string()));
  const MethodTable* asn = t.mt_for(Type::ref_array(Type::ref_string().or_null()));
  REQUIRE(as && asn && as != asn);
  CHECK(as->element_off == asn->element_off);
  CHECK(as->parent(base) && asn->parent(base) && as->parent(base) != asn->parent(base));
  const MethodTable* fns = t.mt_for(Type::ref_func(std::vector{Type::ref_string()}, Type::i32()));
  const MethodTable* fnsn = t.mt_for(Type::ref_func(std::vector{Type::ref_string().or_null()}, Type::i32()));
  REQUIRE(fns && fnsn && fns != fnsn);
  CHECK_EQ(bi->name_view(base), std::string("Box<i32>"));
  CHECK_EQ(bs->name_view(base), std::string("Box<String>"));
  CHECK(bi->ref_runs.empty());
  CHECK_EQ(bi->base_size, 16u);
  CHECK(std::ranges::equal(refs(bs), std::vector<GcRun>{{8, 1}}));
  CHECK_EQ(offsets(bf)[0], 8u);
  // A class has no superclass: IntBox lays out its own fields and is no subtype of any Box.
  const MethodTable* ib = t.mt_for(Type::ref_class("IntBox"));
  REQUIRE(ib);
  CHECK(ib->parent(base) == nullptr);
  CHECK_EQ(offsets(ib)[0], 8u);
  CHECK_EQ(offsets(ib)[1], 12u);
  CHECK(!ib->is_subtype_of(bi, base));
  CHECK(!ib->is_subtype_of(bf, base));
  const MethodTable* getter_i32 = t.mt_for(Type::ref_class("Getter", std::vector{Type::i32()}));
  CHECK(ib->is_subtype_of(getter_i32, base));
  CHECK(bi->is_subtype_of(getter_i32, base));
  CHECK(!bf->is_subtype_of(getter_i32, base));
  CHECK(t.mt_for(Type::ref_class("Box", std::vector{Type::param("T", 0)})) == nullptr);  // open
  const MethodTable* opt = t.mt_for(Type::ref_class("Opt", std::vector{Type::i32()}));
  REQUIRE(opt);
  CHECK(opt->ref_runs.empty());
}

// Two instantiations of one interface on one class. The verifier rejects the
// duplicate listing; the runtime still has to use the instantiation the call
// selected. A class index alone would run both calls as the first entry.
TEST(generics_interface_instantiation_dispatch) {
  auto m = parse_module(R"(
interface I<#T>
  virtual tag(): i32
end

class Box<#T>
end

class C
  iface I<String>
  implement I<String>::tag[] = I.tag
  iface I<String?>
  implement I<String?>::tag[] = I.tag
end

fun I.tag<this #T>(%this: ref<I<#T>>): i32
  regs %b: ref<Box<#T>>, %o: ref?, %t: bool, %r: i32
entry:
  %b = new Box<#T>
  %o = mov %b
  %t = is.type %o, ref<Box<String?>>
  br %t, yes, no
yes:
  %r = const.i32 1
  ret %r
no:
  %r = const.i32 2
  ret %r
end

fun main(): i32
  regs %c: ref<C>, %r: i32, %a: i32
entry:
  %c = new C
  %r = call.iface I<String?>::tag(%c)
  %a = call.iface I<String>::tag(%c)
  %r = mul.i32 %r, 10
  %r = add.i32 %r, %a
  ret %r
end

fun rev(): i32
  regs %c: ref<C>, %r: i32, %a: i32
entry:
  %c = new C
  %r = call.iface I<String>::tag(%c)
  %a = call.iface I<String?>::tag(%c)
  %r = mul.i32 %r, 10
  %r = add.i32 %r, %a
  ret %r
end
)",
                        "amb.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  Vm vm(*m);
  auto main_r = vm.call("main", {});
  if (!main_r) std::println(stderr, "  {}", main_r.error());
  REQUIRE(main_r.has_value());
  CHECK_EQ(main_r->as_i32(), 12);
  auto rev_r = vm.call("rev", {});
  if (!rev_r) std::println(stderr, "  {}", rev_r.error());
  REQUIRE(rev_r.has_value());
  CHECK_EQ(rev_r->as_i32(), 21);
}

TEST(generics_gc_stress_mixed) {
  Module m = load(kGenerics);
  Vm vm(m, HeapOptions{.initial_size = 4096, .stress = true});
  for (int round = 0; round < 3; ++round) {
    CHECK_EQ(vm.call("sum_nodes", std::vector{Value::of_i32(200)})->as_i32(), 19900 + 400);
    CHECK_EQ(vm.call("sum_i32", std::vector{Value::of_i32(200)})->as_i32(), 19900);
    CHECK_EQ(vm.call("nested", std::vector{Value::of_i32(20)})->as_i32(), 190 + 2);
    CHECK_EQ(vm.call("dispatch", {})->as_i32(), 22211);
  }
  CHECK(vm.heap().stats().collections > 100);
}

TEST(generics_text_and_image_round_trip) {
  auto m1 = parse_module(kGenerics, "g.kir");
  REQUIRE(m1.has_value());
  std::string text = print_module(*m1);
  auto m2 = parse_module(text, "g2.kir");
  if (!m2) std::println(stderr, "  {}\n{}", m2.error(), text);
  REQUIRE(m2.has_value());
  CHECK(*m1 == *m2);
  CHECK_EQ(print_module(*m2), text);
  expect_contains(text, "class Pair<#A, #B>\n");
  expect_contains(text, "fun Vec.push<this #T>(%this: ref<Vec<#T>>, %x: #T)\n");
  expect_contains(text, "fun get_iface<#G: ref<Getter<i32>>>(%g: #G): i32\n");
  expect_contains(text, "%v = call.iface Getter<i32>::get(%g)");
  expect_contains(text, "%outer = call Vec.new<Vec<i32>>()");
  expect_contains(text, "%v = field.load.t %this, Box<#T>::value");
  expect_contains(text, "%b = is.type %o, ref<Box<#T>>");
  CHECK_EQ(run(*m1, "dispatch").as_i32(), 22211);
}

TEST(generics_eq_hash) {
  Module m = load(kEqHash);
  CHECK_EQ(run(m, "prims").as_i32(), 70001 + 300000 + 2000000 + 1231 + 7 * 10000000);
  CHECK_EQ(run(m, "refs").as_i32(), 155 + 8000 + 1);
  // Text and image round trips.
  std::string text = print_module(m);
  expect_contains(text, "%r = call.t Any::equals(%a, %b)");
  auto m2 = parse_module(text, "t2.kir");
  REQUIRE(m2.has_value());
  CHECK(*m2 == m);
}

