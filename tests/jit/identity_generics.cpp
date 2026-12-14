#include "jit/support.h"

// hash.ref: stays with an object across collections, differs between objects,
// 0 for null; Any's hashCode, reached through call.t, is the same value.
TEST(jit_identity_hash) {
  Module m = load(R"(
class Any
  virtual equals(ref<Any>): bool = Any.equals
  virtual hashCode(): u64 = Any.hashCode
end

fun Any.equals(%a: ref<Any>, %b: ref<Any>): bool
  regs %r: bool
entry:
  %r = eq.ref %a, %b
  ret %r
end

fun Any.hashCode(%a: ref<Any>): u64
  regs %r: u64
entry:
  %r = hash.ref %a
  ret %r
end

class N extends Any
  field x: i32
end

fun hash_of<#T>(%v: #T): i32
  regs %u64: u64, %s64: i64
  regs %h: i32
entry:
  %u64 = call.t Any::hashCode(%v)
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  ret %h
end

fun identity(%n: i32): i32
  regs %u64: u64, %s64: i64
  regs %a: ref<N>, %b: ref<N>, %t: ref<N>, %z: ref<N?>
  regs %h1: i32, %h2: i32, %hb: i32, %hg: i32, %hz: i32, %i: i32, %r: i32, %c: bool
entry:
  %a = new N
  %b = new N
  %u64 = hash.ref %a
  %s64 = u64.to.i64 %u64
  %h1 = i64.to.i32 %s64
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = new N
  %i = add.i32 %i, 1
  jmp loop
done:
  %u64 = hash.ref %a
  %s64 = u64.to.i64 %u64
  %h2 = i64.to.i32 %s64
  %u64 = hash.ref %b
  %s64 = u64.to.i64 %u64
  %hb = i64.to.i32 %s64
  %hg = call hash_of<N>(%a)
  %z = const.null
  %u64 = hash.ref %z
  %s64 = u64.to.i64 %u64
  %hz = i64.to.i32 %s64
  %r = const.i32 0
  %c = eq.i32 %h1, %h2
  br %c, stable, distinct
stable:
  %r = add.i32 %r, 1
  jmp distinct
distinct:
  %c = ne.i32 %h1, %hb
  br %c, differs, generic
differs:
  %r = add.i32 %r, 10
  jmp generic
generic:
  %c = eq.i32 %h1, %hg
  br %c, agrees, null_case
agrees:
  %r = add.i32 %r, 100
  jmp null_case
null_case:
  %c = eq.i32 %hz, 0
  br %c, zero, finish
zero:
  %r = add.i32 %r, 1000
  jmp finish
finish:
  ret %r
end
)");
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  Outcome o = same(m, "identity", {Value::of_i32(500)}, stress);
  CHECK(o.ok);
  CHECK_EQ(o.value.as_i32(), 1111);
}

// Generic code: one compiled body per instantiation (ir-v2.md D1).
TEST(jit_generics) {
  Module m = load(test::kGenerics);
  CHECK_EQ(same(m, "sum_i32", {Value::of_i32(100)}).value.as_i32(), 4950);
  CHECK_EQ(same(m, "sum_f64", {Value::of_i32(10)}).value.as_f64(), 22.5);
  CHECK_EQ(same(m, "count_bools", {Value::of_i32(11)}).value.as_i32(), 6);
  CHECK_EQ(same(m, "sum_nodes", {Value::of_i32(50)}).value.as_i32(), 1225 + 100);
  CHECK_EQ(same(m, "nested", {Value::of_i32(10)}).value.as_i32(), 45 + 2);
  CHECK_EQ(same(m, "dispatch").value.as_i32(), 10 + 1100 + 1100 + 10000 + 10000 + 1);
  CHECK_EQ(same(m, "reified").value.as_i32(), 1 + 4 + 8 + 32 + 256 + 512 + 3000);
  CHECK_EQ(same(m, "bad_cast").error, "cannot cast Box<i32> to Box<f64>\n  at unbox (block 'entry')\n  at bad_cast (block 'entry')");
  CHECK_EQ(same(m, "defaults").out, "");
  CHECK(same(m, "read_cleared").error.starts_with("uninitialized non-null value in 'array.load.ref'"));
  same(m, "opt_ok");
  CHECK(same(m, "opt_bad").error.starts_with("invalid instantiation Opt<i32>: field 'v'"));
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  same(m, "sum_nodes", {Value::of_i32(100)}, stress);
  same(m, "nested", {Value::of_i32(12)}, stress);
  same(m, "dispatch", {}, stress);

  // Several instantiations of one generic function are compiled separately.
  Vm vm(m);
  CHECK_EQ(vm.call("sum_i32", std::vector{Value::of_i32(10)})->as_i32(), 45);
  CHECK_EQ(vm.call("sum_f64", std::vector{Value::of_i32(4)})->as_f64(), 3.0);
  uint64_t before = vm.jit().stats().compiled;
  CHECK_EQ(vm.call("count_bools", std::vector{Value::of_i32(5)})->as_i32(), 3);
  CHECK(vm.jit().stats().compiled > before);  // Vec.push<bool> etc.
}

TEST(jit_eq_hash_t) {
  Module m = load(test::kEqHash);
  CHECK_EQ(same(m, "prims").value.as_i32(), 70001 + 300000 + 2000000 + 1231 + 7 * 10000000);
  CHECK_EQ(same(m, "refs").value.as_i32(), 155 + 8000 + 1);
}
