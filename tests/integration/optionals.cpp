// Optional values (docs/internals/ir.md "Optional values"): `i32?` and friends stored
// inline, and the `opt.*` ops on them and on references. Every program runs with a
// normal heap and in GC stress mode.

#include "ir/parser.h"
#include "ir/printer.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "o.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  return std::move(*m);
}

int64_t run(const Module& m, std::string_view fn) {
  int64_t result = 0;
  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    auto r = vm.call(fn, {});
    if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
    REQUIRE(r.has_value());
    if (!stress) result = r->as_i64();
    else CHECK_EQ(r->as_i64(), result);
  }
  return result;
}

std::string run_error(const Module& m, std::string_view fn) {
  Vm vm(m);
  auto r = vm.call(fn, {});
  REQUIRE(!r.has_value());
  return r.error();
}

constexpr std::string_view kOptionals = R"(
interface Any
  virtual equals(ref<Any>): bool = Any::equals
  virtual hashCode(): u64 = Any::hashCode
end

fun Any::equals(%this: ref<Any>, %other: ref<Any>): bool
  regs %r: bool
entry:
  %r = eq.ref %this, %other
  ret %r
end

fun Any::hashCode(%this: ref<Any>): u64
  regs %c: i64, %h: u64
entry:
  %c = const.i64 0
  %h = i64.to.u64 %c
  ret %h
end

class Mixed
  field name: ref<String>
  field a: i64?
  field b: ref<String>
  field c: i32?
  field d: bool?
  field e: i16?
end

; 0 when absent, 1 + the value when present.
fun or_zero(%o: i64?): i64
  regs %b: bool, %v: i64, %one: i64
entry:
  %b = opt.is_none %o
  br %b, none, some
none:
  %v = const.i64 0
  ret %v
some:
  %v = opt.unwrap %o
  %one = const.i64 1
  %v = add.i64 %v, %one
  ret %v
end

fun pass(%o: i64?): i64?
entry:
  ret %o
end

fun locals(): i64
  regs %v: i64, %o: i64?, %p: i64?, %s: i64, %t: i64
entry:
  %o = opt.none
  %s = call or_zero(%o)
  %v = const.i64 41
  %o = opt.lift %v
  %p = opt.lift %o
  %o = opt.none
  %t = call or_zero(%p)
  %s = add.i64 %s, %t
  %p = call pass(%p)
  %t = call or_zero(%p)
  %s = add.i64 %s, %t
  ret %s
end

fun fields(): i64
  regs %m: ref<Mixed>, %n: ref<String>, %l: i64?, %i: i32?, %b: bool?, %h: i16?, %v: i64, %w: i32, %x: bool, %y: i16, %s: i64, %t: i64, %len: i32
entry:
  %m = new Mixed
  %n = const.str "name"
  field.store.ref %m, Mixed::name, %n
  field.store.ref %m, Mixed::b, %n
  ; fields start absent
  %l = field.load.t %m, Mixed::a
  %s = call or_zero(%l)
  %v = const.i64 1000
  %l = opt.lift %v
  field.store.t %m, Mixed::a, %l
  %w = const.i32 200
  %i = opt.lift %w
  field.store.t %m, Mixed::c, %i
  %x = const.bool true
  %b = opt.lift %x
  field.store.t %m, Mixed::d, %b
  %w = const.i32 -3
  %y = i32.to.i16 %w
  %h = opt.lift %y
  field.store.t %m, Mixed::e, %h
  %l = field.load.t %m, Mixed::a
  %t = call or_zero(%l)
  %s = add.i64 %s, %t
  %i = field.load.t %m, Mixed::c
  %w = opt.unwrap %i
  %t = i32.to.i64 %w
  %s = add.i64 %s, %t
  %b = field.load.t %m, Mixed::d
  %x = opt.unwrap %b
  br %x, yes, out
yes:
  %h = field.load.t %m, Mixed::e
  %w = opt.unwrap %h
  %t = i32.to.i64 %w
  %s = add.i64 %s, %t
  %n = field.load.ref %m, Mixed::name
  %len = string.len %n
  %t = i32.to.i64 %len
  %s = add.i64 %s, %t
  jmp out
out:
  ret %s
end

fun arrays(): i64
  regs %a: ref<Array<i64?>>, %n: i32, %i: i32, %one: i32, %c: bool, %v: i64, %o: i64?, %s: i64, %t: i64, %odd: i32, %two: i32
entry:
  %n = const.i32 200
  %one = const.i32 1
  %two = const.i32 2
  %a = array.new.t %n
  %i = const.i32 0
  jmp fill
fill:
  %c = lt.i32 %i, %n
  br %c, body, sum_init
body:
  %odd = rem.i32 %i, %two
  %c = eq.i32 %odd, %one
  br %c, store, next
store:
  %v = i32.to.i64 %i
  %o = opt.lift %v
  array.store.t %a, %i, %o
  jmp next
next:
  %i = add.i32 %i, %one
  jmp fill
sum_init:
  %i = const.i32 0
  %s = const.i64 0
  jmp sum
sum:
  %c = lt.i32 %i, %n
  br %c, add, done
add:
  %o = array.load.t %a, %i
  %t = call or_zero(%o)
  %s = add.i64 %s, %t
  %i = add.i32 %i, %one
  jmp sum
done:
  ret %s
end

fun refs(): i64
  regs %s: ref<String?>, %t: ref<String>, %b: bool, %r: i64, %n: i32
entry:
  %s = opt.none
  %b = opt.is_none %s
  br %b, some, bad
some:
  %t = const.str "four"
  %s = opt.lift %t
  %b = opt.is_none %s
  br %b, bad, ok
ok:
  %t = opt.unwrap %s
  %n = string.len %t
  %r = i32.to.i64 %n
  ret %r
bad:
  %r = const.i64 -1
  ret %r
end

class Box<#T>
  field v: #T
end

fun put<#T>(%x: #T): #T
  regs %b: ref<Box<#T>>, %r: #T
entry:
  %b = new Box<#T>
  field.store.t %b, Box<#T>::v, %x
  %r = field.load.t %b, Box<#T>::v
  ret %r
end

fun same<#T>(%x: #T, %y: #T): bool
  regs %r: bool
entry:
  %r = call.t Any::equals[ref<Any>](%x, %y)
  ret %r
end

fun hash_of<#T>(%x: #T): u64
  regs %h: u64
entry:
  %h = call.t Any::hashCode[](%x)
  ret %h
end

fun generic(): i64
  regs %v: i64, %w: i64, %o: i64?, %p: i64?, %n: i64?, %b: bool, %h: u64, %g: u64, %s: i64, %t: i64
entry:
  %v = const.i64 7
  %o = opt.lift %v
  %p = call put<i64?>(%o)
  %s = call or_zero(%p)
  %n = opt.none
  %b = call same<i64?>(%o, %p)
  br %b, a, bad
a:
  %b = call same<i64?>(%o, %n)
  br %b, bad, b
b:
  %b = call same<i64?>(%n, %n)
  br %b, c, bad
c:
  %w = const.i64 8
  %p = opt.lift %w
  %b = call same<i64?>(%o, %p)
  br %b, bad, d
d:
  %h = call hash_of<i64?>(%o)
  %g = call hash_of<i64>(%v)
  %b = eq.u64 %h, %g
  br %b, ok, bad
ok:
  ret %s
bad:
  %s = const.i64 -1
  ret %s
end

fun hot(): i64
  regs %i: i64, %n: i64, %one: i64, %c: bool, %o: i64?, %s: i64, %t: i64
entry:
  %i = const.i64 0
  %n = const.i64 100000
  %one = const.i64 1
  %s = const.i64 0
  jmp loop
loop:
  %c = lt.i64 %i, %n
  br %c, body, done
body:
  %o = opt.lift %i
  %o = call pass(%o)
  %t = call or_zero(%o)
  %s = add.i64 %s, %t
  %i = add.i64 %i, %one
  jmp loop
done:
  ret %s
end

fun unwrap_none(): i64
  regs %o: i64?, %v: i64
entry:
  %o = opt.none
  %v = opt.unwrap %o
  ret %v
end

fun unwrap_null(): i32
  regs %s: ref<String?>, %t: ref<String>, %n: i32
entry:
  %s = opt.none
  %t = opt.unwrap %s
  %n = string.len %t
  ret %n
end
)";

}  // namespace

TEST(optional_values) {
  Module m = load(kOptionals);
  CHECK_EQ(run(m, "locals"), 0 + 42 + 42);
  CHECK_EQ(run(m, "fields"), 0 + 1001 + 200 - 3 + 4);
  CHECK_EQ(run(m, "arrays"), 100 * 100 + 100);  // the odd indices, plus one each
  CHECK_EQ(run(m, "refs"), 4);
  CHECK_EQ(run(m, "generic"), 8);
  CHECK_EQ(run(m, "hot"), 100000LL * 100001 / 2);
  CHECK(run_error(m, "unwrap_none").find("null reference in 'opt.unwrap'\n  at unwrap_none") != std::string::npos);
  CHECK(run_error(m, "unwrap_null").find("null reference in 'opt.unwrap'") != std::string::npos);
}

TEST(optional_values_text_roundtrip) {
  Module m = load(kOptionals);
  const std::string text = print_module(m);
  Module again = load(text);
  CHECK_EQ(print_module(again), text);
}
