// Generic IR (docs/internals/ir.md "Generics"): type parameters, instantiated types,
// `.t` ops, call type arguments, per-instantiation MethodTables and layouts,
// VM quickening, reified type tests, and the verifier rules.

#include "generic_modules.h"
#include "image/image.h"
#include "support/fixture.h"
#include "runtime/object.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;
using kit::test::kEqHash;
using kit::test::kGenerics;

namespace {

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

TEST(generics_default_and_nullable_params) {
  Module m = kGenerics();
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
  Module m = kGenerics();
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
  CHECK(as->supertype(base) && asn->supertype(base) && as->supertype(base) != asn->supertype(base));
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
  CHECK(ib->supertype(base) == nullptr);
  CHECK_EQ(offsets(ib)[0], 8u);
  CHECK_EQ(offsets(ib)[1], 12u);
  CHECK(!ib->is_subtype_of(bi, base));
  CHECK(!ib->is_subtype_of(bf, base));
  const MethodTable* getter_i32 = t.mt_for(Type::ref_class("Getter", std::vector{Type::i32()}));
  CHECK(ib->is_subtype_of(getter_i32, base));
  CHECK(bi->is_subtype_of(getter_i32, base));
  CHECK(!bf->is_subtype_of(getter_i32, base));
  CHECK(t.mt_for(Type::ref_class("Box", std::vector{Type::param(0)})) == nullptr);  // open
  const MethodTable* opt = t.mt_for(Type::ref_class("Opt", std::vector{Type::i32()}));
  REQUIRE(opt);
  CHECK(opt->ref_runs.empty());
}

TEST(generics_gc_stress_mixed) {
  Module m = kGenerics();
  Vm vm(m, HeapOptions{.initial_size = 4096, .stress = true});
  for (int round = 0; round < 3; ++round) {
    CHECK_EQ(vm.call("sum_nodes", std::vector{Value::of_i32(200)})->as_i32(), 19900 + 400);
    CHECK_EQ(vm.call("sum_i32", std::vector{Value::of_i32(200)})->as_i32(), 19900);
    CHECK_EQ(vm.call("nested", std::vector{Value::of_i32(20)})->as_i32(), 190 + 2);
    CHECK_EQ(vm.call("dispatch", {})->as_i32(), 22211);
  }
  CHECK(vm.heap().stats().collections > 100);
}

TEST(generics_eq_hash) {
  Module m = kEqHash();
  CHECK_EQ(run(m, "prims").as_i32(), 70001 + 300000 + 2000000 + 1231 + 7 * 10000000);
  CHECK_EQ(run(m, "refs").as_i32(), 155 + 8000 + 1);
}
