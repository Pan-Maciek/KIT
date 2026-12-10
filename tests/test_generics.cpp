// Generic IR (docs/ir.md "Generics"): type parameters, instantiated types,
// `.t` ops, call type arguments, per-instantiation MethodTables and layouts,
// interpreter quickening, reified type tests, and the verifier rules.

#include "generic_modules.h"
#include "image/image.h"
#include "ir/builder.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "runtime/object.h"
#include "test.h"
#include "vm/interpreter.h"

using namespace kit;
using kit::test::kGenerics;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  auto errs = verify(*m);
  for (const auto& e : errs) std::println(stderr, "  verify: {}", e);
  REQUIRE(errs.empty());
  return std::move(*m);
}

// Runs fn with a normal heap and in GC stress mode; both must agree.
Value run(const Module& m, std::string_view fn, std::vector<Value> args = {}, std::string* out = nullptr) {
  Value result;
  for (bool stress : {false, true}) {
    Interpreter interp(m, HeapOptions{.stress = stress});
    std::string captured;
    interp.capture_output = &captured;
    auto r = interp.call(fn, args);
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
  Interpreter interp(m);
  auto r = interp.call(fn, {});
  REQUIRE(!r.has_value());
  return r.error();
}

void expect_contains(const std::string& haystack, std::string_view needle) {
  if (haystack.find(needle) == std::string::npos) {
    std::println(stderr, "  expected to find: {}\n  in: {}", needle, haystack);
    CHECK(false);
  }
}

std::string verify_errors(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) return "<parse error> " + m.error();
  std::string all;
  for (const auto& e : verify(*m)) all += e + "\n";
  return all;
}

void expect_rejected(std::string_view src, std::string_view needle) {
  std::string errs = verify_errors(src);
  if (errs.find(needle) == std::string::npos) {
    std::println(stderr, "  expected verifier error containing: {}\n  got: {}", needle,
                 errs.empty() ? "<no errors>" : errs);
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
  CHECK_EQ(run(m, "reified").as_i32(), 1 + 4 + 8 + 32 + 64 + 128 + 3000);
  expect_contains(run_error(m, "bad_cast"), "cannot cast Box<i32> to Box<f64>\n  at unbox (block 'entry')");
}

TEST(generics_default_and_nullable_params) {
  Module m = load(kGenerics);
  std::string out;
  CHECK_EQ(run(m, "defaults", {}, &out).as_i32(), 0);
  CHECK_EQ(out, "null\nnull\n");
  CHECK_EQ(run(m, "opt_ok").as_i32(), 3);
  expect_contains(run_error(m, "opt_bad"), "invalid instantiation Opt<i32>: field 'v'");
  Interpreter interp(m);
  expect_contains(interp.call("id", std::vector{Value::of_i32(1)}).error(), "cannot call generic function 'id' from the host");
}

// One MethodTable and layout per instantiation; nullability of type
// arguments does not make a new one.
TEST(generics_method_tables) {
  Module m = load(kGenerics);
  TypeTable t(m);
  auto box = [&](Type arg) { return t.mt_for(Type::ref_class("Box", std::vector{arg})); };
  const MethodTable* bi = box(Type::i32());
  const MethodTable* bs = box(Type::ref_string().non_null());
  const MethodTable* bf = box(Type::f64());
  REQUIRE(bi && bs && bf);
  CHECK(bi != bs && bi != bf && bs != bf);
  CHECK(box(Type::ref_string()) == bs);  // Box<String?> shares Box<String>'s MT
  CHECK(box(Type::i32()) == bi);
  CHECK_EQ(bi->name, std::string("Box<i32>"));
  CHECK_EQ(bs->name, std::string("Box<String>"));
  CHECK(bi->ref_runs.empty());
  CHECK_EQ(bi->base_size, 24u);
  CHECK((bs->ref_runs == std::vector<GcRun>{{16, 1}}));
  CHECK_EQ(bf->field_offsets[0], 16u);
  // Subclass of an instantiation extends its layout; the parent MT is the instantiation's.
  const MethodTable* ib = t.mt_for(Type::ref_class("IntBox"));
  REQUIRE(ib);
  CHECK(ib->parent == bi);
  CHECK_EQ(ib->field_offsets[0], 24u);  // after Box<i32>'s 24 bytes
  CHECK(ib->is_subtype_of(bi));
  CHECK(!ib->is_subtype_of(bf));
  const MethodTable* getter_i32 = t.mt_for(Type::ref_class("Getter", std::vector{Type::i32()}));
  CHECK(bi->is_subtype_of(getter_i32));
  CHECK(!bf->is_subtype_of(getter_i32));
  CHECK(t.mt_for(Type::ref_class("Box", std::vector{Type::param("T", 0)})) == nullptr);  // open
  CHECK(t.mt_for(Type::ref_class("Opt", std::vector{Type::i32()})) == nullptr);
  expect_contains(t.error(), "invalid instantiation Opt<i32>");
}

TEST(generics_gc_stress_mixed) {
  Module m = load(kGenerics);
  Interpreter interp(m, HeapOptions{.initial_size = 4096, .stress = true});
  for (int round = 0; round < 3; ++round) {
    CHECK_EQ(interp.call("sum_nodes", std::vector{Value::of_i32(200)})->as_i32(), 19900 + 400);
    CHECK_EQ(interp.call("sum_i32", std::vector{Value::of_i32(200)})->as_i32(), 19900);
    CHECK_EQ(interp.call("nested", std::vector{Value::of_i32(20)})->as_i32(), 190 + 2);
    CHECK_EQ(interp.call("dispatch", {})->as_i32(), 22211);
  }
  CHECK(interp.heap().stats().collections > 100);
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
  expect_contains(text, "class Pair<A, B> extends Box<A>\n");
  expect_contains(text, "fun Vec.push<this T>(%this: ref<Vec<T>>, %x: T)\n");
  expect_contains(text, "fun get_iface<G: ref<Getter<i32>>>(%g: G): i32\n");
  expect_contains(text, "%v = call.iface Getter<i32>.get(%g)");
  expect_contains(text, "%outer = call Vec.new<Vec<i32>>()");
  expect_contains(text, "%v = field.load.t %this, Box<T>.value");
  expect_contains(text, "%b = is.type %o, ref<Box<T>>");

  std::vector<uint8_t> bytes = image::save(*m1);
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(*loaded == *m1);
  CHECK(image::save(*loaded) == bytes);
  CHECK_EQ(run(*loaded, "dispatch").as_i32(), 22211);
}

TEST(generics_builder) {
  // fun pick<T>(%c: bool, %a: T, %b: T): T, built in C++.
  Module m;
  FunctionBuilder b("pick", Type::void_());
  Type t = b.type_param("T");
  Reg c = b.param("c", Type::bool_());
  Reg x = b.param("a", t);
  Reg y = b.param("b", t);
  BlockId entry = b.block("entry"), then = b.block("then");
  b.at(entry);
  b.br(c, then, then);
  b.at(then);
  b.ret(x);
  Function pick = b.finish();
  pick.ret = t;
  (void)y;
  m.functions.push_back(std::move(pick));
  FunctionBuilder mb("main", Type::f64());
  Reg cond = mb.reg("c", Type::bool_());
  Reg p = mb.reg("p", Type::f64());
  Reg q = mb.reg("q", Type::f64());
  mb.at(mb.block("entry"));
  mb.const_bool(cond, true);
  mb.const_f64(p, 1.5);
  mb.const_f64(q, 2.5);
  mb.call(p, "pick", {cond, p, q}, {Type::f64()});
  mb.ret(p);
  m.functions.push_back(mb.finish());
  REQUIRE(m.link().has_value());
  auto errs = verify(m);
  for (const auto& e : errs) std::println(stderr, "  verify: {}", e);
  REQUIRE(errs.empty());
  CHECK_EQ(print_module(m).substr(0, 39), std::string("fun pick<T>(%c: bool, %a: T, %b: T): T\n"));
  CHECK_EQ(run(m, "main").as_f64(), 1.5);
}

TEST(generics_verifier_rejects) {
  constexpr std::string_view kDecls = R"(
interface Getter<T>
  vmethod get(): T
end
class Box<T>
  field value: T
end
class Bounded<T: ref<Getter<i32>>>
  field g: T
end
class Plain
  field x: i32
end
)";
  auto with = [&](std::string_view body) { return std::string(kDecls) + std::string(body); };
  expect_rejected(with("fun f(%b: ref<Box>)\nentry:\n  ret\nend\n"),
                  "register %b has type ref<Box>, which names class 'Box' with 0 type argument(s), it takes 1");
  expect_rejected(with("fun f(%b: ref<Box<i32, i32>>)\nentry:\n  ret\nend\n"), "with 2 type argument(s), it takes 1");
  expect_rejected(with("fun f(%b: ref<Bounded<Plain>>)\nentry:\n  ret\nend\n"),
                  "has type argument Plain for 'T', which is not within its bound ref<Getter<i32>>");
  // .t only where the width depends on T; concrete ops elsewhere.
  expect_rejected(with("fun f(%b: ref<Box<i32>>): i32\n  regs %v: i32\nentry:\n  %v = field.load.t %b, Box<i32>.value\n  ret %v\nend\n"),
                  "field Box<i32>.value has type i32, so 'field.load.t' cannot be used");
  expect_rejected(with("fun f<T>(%b: ref<Box<T>>): T\n  regs %v: T\nentry:\n  %v = field.load.i32 %b, Box<T>.value\n  ret %v\nend\n"),
                  "field Box<T>.value has type T, whose kind depends on the instantiation: use '.t'");
  expect_rejected(with("fun f<T>(%a: ref<T[]>): T\n  regs %v: T\nentry:\n  %v = array.load.ref %a, 0\n  ret %v\nend\n"),
                  "use '.t', not 'array.load.ref'");
  expect_rejected(with("fun f<T: ref<Plain>>(%a: ref<T[]>): T\n  regs %v: T\nentry:\n  %v = array.load.t %a, 0\n  ret %v\nend\n"),
                  "'.t' is only for a type parameter of unknown kind; use .ref");
  // T is not a ref unless bounded; T? is.
  expect_rejected(with("fun f<T>(%a: T, %b: T): bool\n  regs %c: bool\nentry:\n  %c = eq.ref %a, %b\n  ret %c\nend\n"),
                  "first operand %a has type T, expected a ref type");
  expect_rejected(with("fun f<T>(): T\n  regs %v: T\nentry:\n  %v = const.null\n  ret %v\nend\n"),
                  "destination %v has type T, expected a ref type");
  expect_rejected(with("fun f<T: ref<Plain>>(): T\n  regs %v: T\nentry:\n  %v = const.null\n  ret %v\nend\n"),
                  "const.null into non-null register %v of type T");
  CHECK_EQ(verify_errors(with("fun f<T>(): T?\n  regs %v: T?\nentry:\n  %v = const.null\n  ret %v\nend\n")), "");
  // A T value does not go where a concrete type, or another parameter, is expected.
  expect_rejected(with("fun f<T, U>(%a: T): U\nentry:\n  ret %a\nend\n"), "return value %a has type T, expected U");
  expect_rejected(with("fun f<T>(%a: T): i32\nentry:\n  ret %a\nend\n"), "return value %a has type T, expected i32");
  expect_rejected(with("fun f<T>(%a: T?): T\nentry:\n  ret %a\nend\n"), "return value %a has type T?, expected T");
  // ... but a bounded one goes where its bound goes; calls on T need a bound.
  CHECK_EQ(verify_errors(with("fun f<G: ref<Getter<i32>>>(%g: G): i32\n  regs %v: i32\nentry:\n"
                              "  %v = call.iface Getter<i32>.get(%g)\n  ret %v\nend\n")),
           "");
  expect_rejected(with("fun f<G>(%g: G): i32\n  regs %v: i32\nentry:\n  %v = call.iface Getter<i32>.get(%g)\n  ret %v\nend\n"),
                  "receiver %g has type G, expected ref<Getter<i32>?>");
  expect_rejected(with("fun f<G: ref<Getter<f64>>>(%g: G): i32\n  regs %v: i32\nentry:\n"
                       "  %v = call.iface Getter<i32>.get(%g)\n  ret %v\nend\n"),
                  "receiver %g has type G, expected ref<Getter<i32>?>");
  // Instantiated types are invariant, nullability of arguments included.
  expect_rejected(with("fun f(%a: ref<Box<String>>): ref<Box<String?>>\nentry:\n  ret %a\nend\n"),
                  "return value %a has type ref<Box<String>>, expected ref<Box<String?>>");
  // Call type arguments: count, bounds, substituted parameter types.
  constexpr std::string_view kId = "fun id<T>(%x: T): T\nentry:\n  ret %x\nend\n";
  expect_rejected(with(std::string(kId) + "fun f(%a: i32): i32\nentry:\n  %a = call id(%a)\n  ret %a\nend\n"),
                  "'id' takes 1 type argument(s), got 0");
  expect_rejected(with(std::string(kId) + "fun f(%a: i32): i32\nentry:\n  %a = call id<f64>(%a)\n  ret %a\nend\n"),
                  "argument 1 %a has type i32, expected f64");
  expect_rejected(with("fun g<T: ref<Getter<i32>>>(%x: T)\nentry:\n  ret\nend\n"
                       "fun f(%a: ref<Plain>)\nentry:\n  call g<Plain>(%a)\n  ret\nend\n"),
                  "type argument Plain for 'T' is not within its bound ref<Getter<i32>>");
  expect_rejected(with("fun f(%a: ref<Plain>)\nentry:\n  call g<Plain>(%a)\n  ret\nend\n"
                       "fun g<T>(%x: U)\nentry:\n  ret\nend\n"),
                  "<parse error>");
  expect_rejected(with("fun f<T>(%x: T)\n  regs %b: ref<Box<U>>\nentry:\n  ret\nend\n"), "<parse error>");
  // `this` type parameters must be the receiver class's.
  expect_rejected(with("fun Box.get<this U>(%this: ref<Box<U>>): U\n  regs %v: U\nentry:\n"
                       "  %v = field.load.t %this, Box<U>.value\n  ret %v\nend\n"),
                  "'this' type parameters need a first parameter of type ref<C<...>>");
  expect_rejected(with("fun Box.get<this T>(%x: i32): i32\nentry:\n  ret %x\nend\n"), "'this' type parameters need");
  expect_rejected(with("extern fun ext<T>(%x: T)\n"), "extern function cannot be generic");
  expect_rejected(with("class Plain2<Plain>\n  field x: i32\nend\n"), "type parameter 'Plain' clashes with a type name");
  expect_rejected(with("fun f<T: i32>()\nentry:\n  ret\nend\n"), "bound of 'T' must be a ref type");
  // Generic virtual methods are not supported (an impl takes its context from the receiver).
  expect_rejected(R"(
class C
  vmethod m() = C.m
end
fun C.m<U>(%this: ref<C>)
entry:
  ret
end
)",
                  "has its own type parameters (generic virtual methods are not supported)");
  // A subclass's slot must match the parent's with the parent's type arguments.
  expect_rejected(R"(
class B<T>
  vmethod get(): T = B.get
end
class D extends B<i32>
  vmethod get(): f64 = D.get
end
fun B.get<this T>(%this: ref<B<T>>): T
  regs %v: T
entry:
  %v = default
  ret %v
end
fun D.get(%this: ref<D>): f64
  regs %v: f64
entry:
  ret %v
end
)",
                  "class 'D' vtable slot 0 ('get') does not match parent 'B' slot ('get')");
  // Definite assignment covers T registers (the argument may be a non-null ref).
  expect_rejected(with("fun f<T>(): T\n  regs %v: T\nentry:\n  ret %v\nend\n"),
                  "register %v may be read before it is written");
}

// eq.t / hash.t (docs/ir.md "Equality and hashing"): by value for primitive
// instantiations, through the class's `equals` / `hash` hooks for classes
// that have them, identity and 0 otherwise.
constexpr std::string_view kEqHash = R"(
class Key
  field id: i32
  equals = Key.same
  hash = Key.hash
end

class Plain
  field id: i32
end

; A generic class whose hook is itself generic code using hash.t.
class Box<T>
  field v: T
  hash = Box.h
end

; Hooks are not inherited: Sub has none (identity, hash 0).
class Sub extends Box<i32>
end

fun Key.make(%id: i32): ref<Key>
  regs %k: ref<Key>
entry:
  %k = new Key
  field.store.i32 %k, Key.id, %id
  ret %k
end

fun Key.same(%a: ref<Key>, %b: ref<Key?>): bool
  regs %x: i32, %y: i32, %r: bool
entry:
  %x = field.load.i32 %a, Key.id
  %y = field.load.i32 %b, Key.id
  %r = eq.i32 %x, %y
  ret %r
end

fun Key.hash(%k: ref<Key>): i32
  regs %x: i32
entry:
  %x = field.load.i32 %k, Key.id
  %x = mul.i32 %x, 31
  ret %x
end

fun Box.h<this T>(%b: ref<Box<T>>): i32
  regs %v: T, %h: i32
entry:
  %v = field.load.t %b, Box<T>.v
  %h = hash.t %v
  %h = add.i32 %h, 1
  ret %h
end

fun eq<T>(%a: T, %b: T): bool
  regs %r: bool
entry:
  %r = eq.t %a, %b
  ret %r
end

fun eq_null<T>(%a: T?, %b: T): bool
  regs %r: bool
entry:
  %r = eq.t %a, %b
  ret %r
end

fun hash<T>(%a: T): i32
  regs %r: i32
entry:
  %r = hash.t %a
  ret %r
end

fun hash_null<T>(%a: T?): i32
  regs %r: i32
entry:
  %r = hash.t %a
  ret %r
end

fun prims(): i32
  regs %r: i32, %h: i32, %b: bool, %x: i32, %l: i64, %d: f64, %t: bool
entry:
  %x = const.i32 70000
  %h = call hash<i32>(%x)
  %r = mov %h                          ; 70000 ^ 1 = 70001
  %l = const.i64 4294967298
  %h = call hash<i64>(%l)              ; 2 ^ 1 = 3
  %h = mul.i32 %h, 100000
  %r = add.i32 %r, %h
  %d = const.f64 2.9
  %h = call hash<f64>(%d)              ; trunc: 2
  %h = mul.i32 %h, 1000000
  %r = add.i32 %r, %h
  %d = const.f64 -1.5
  %h = call hash<f64>(%d)              ; -1 folds to 0
  %r = add.i32 %r, %h
  %t = const.bool true
  %h = call hash<bool>(%t)             ; 1231
  %r = add.i32 %r, %h
  %t = const.bool false
  %h = call hash<bool>(%t)             ; 1237
  %h = sub.i32 %h, 1230
  %h = mul.i32 %h, 10000000
  %r = add.i32 %r, %h
  %b = call eq<i32>(%x, %x)
  br %b, ok1, bad
ok1:
  %d = const.f64 nan
  %b = call eq<f64>(%d, %d)            ; IEEE: nan != nan
  br %b, bad, ok2
ok2:
  %t = const.bool false
  %b = call eq<bool>(%t, %t)
  br %b, done, bad
bad:
  %r = const.i32 -1
  ret %r
done:
  ret %r
end

fun refs(): i32
  regs %r: i32, %h: i32, %b: bool, %k1: ref<Key>, %k2: ref<Key>, %k3: ref<Key>, %kn: ref<Key?>
  regs %p1: ref<Plain>, %p2: ref<Plain>, %bx: ref<Box<i32>>, %sub: ref<Sub>, %x: i32
entry:
  %x = const.i32 5
  %k1 = call Key.make(%x)
  %k2 = call Key.make(%x)
  %x = const.i32 6
  %k3 = call Key.make(%x)
  %b = call eq<Key>(%k1, %k2)          ; hook: equal ids
  br %b, a, bad
a:
  %b = call eq<Key>(%k1, %k3)
  br %b, bad, b
b:
  %kn = const.null
  %b = call eq_null<Key>(%kn, %k1)     ; null vs non-null: false without calling the hook
  br %b, bad, c
c:
  %h = call hash<Key>(%k1)             ; 155
  %r = mov %h
  %h = call hash_null<Key>(%kn)        ; 0
  %r = add.i32 %r, %h
  %p1 = new Plain
  %p2 = new Plain
  %b = call eq<Plain>(%p1, %p2)        ; identity
  br %b, bad, d
d:
  %b = call eq<Plain>(%p1, %p1)
  br %b, e, bad
e:
  %h = call hash<Plain>(%p1)           ; 0
  %r = add.i32 %r, %h
  %bx = new Box<i32>
  %x = const.i32 7
  field.store.i32 %bx, Box<i32>.v, %x
  %h = call hash<Box<i32>>(%bx)        ; Box.h<i32>: hash.i32 7 + 1 = 8
  %h = mul.i32 %h, 1000
  %r = add.i32 %r, %h
  %sub = new Sub
  %h = call hash<Sub>(%sub)            ; no hook on Sub: 0
  %r = add.i32 %r, %h
  ret %r
bad:
  %r = const.i32 -1
  ret %r
end
)";

TEST(generics_eq_hash) {
  Module m = load(kEqHash);
  CHECK_EQ(run(m, "prims").as_i32(), 70001 + 300000 + 2000000 + 1231 + 7 * 10000000);
  CHECK_EQ(run(m, "refs").as_i32(), 155 + 8000);
  // Text and image round trips keep the hooks.
  std::string text = print_module(m);
  expect_contains(text, "class Key\n  field id: i32\n  equals = Key.same\n  hash = Key.hash\nend\n");
  expect_contains(text, "%r = eq.t %a, %b");
  auto m2 = parse_module(text, "t2.kir");
  REQUIRE(m2.has_value());
  CHECK(*m2 == m);
  std::vector<uint8_t> bytes = image::save(m);
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(*loaded == m);
  CHECK_EQ(run(*loaded, "refs").as_i32(), 155 + 8000);
}

TEST(generics_eq_hash_verifier) {
  constexpr std::string_view kDecls = R"(
class K
  field id: i32
end
fun K.h(%k: ref<K>): i32
  regs %r: i32
entry:
  ret %r
end
)";
  auto with = [&](std::string_view s) { return std::string(kDecls) + std::string(s); };
  expect_rejected(with("fun f(%a: i32, %b: i32): bool\n  regs %r: bool\nentry:\n  %r = eq.t %a, %b\n  ret %r\nend\n"),
                  "expected a type parameter (use the concrete op)");
  expect_rejected(with("fun f<T, U>(%a: T, %b: U): bool\n  regs %r: bool\nentry:\n  %r = eq.t %a, %b\n  ret %r\nend\n"),
                  "second operand %b has type U, expected T or T?");
  expect_rejected(with("fun f<T>(%a: T): bool\n  regs %r: bool\nentry:\n  %r = hash.t %a\n  ret %r\nend\n"),
                  "destination %r has type bool, expected i32");
  expect_rejected(with("class C\n  field x: i32\n  hash = nope\nend\n"), "'hash' hook references unknown function 'nope'");
  expect_rejected(with("class C\n  field x: i32\n  hash = K.h\nend\n"),
                  "class 'C' hash hook 'K.h' parameter 1 has type ref<K>, which does not accept ref<C>");
  expect_rejected(with("class C extends K\n  equals = K.h\nend\n"),
                  "class 'C' equals hook 'K.h' expects 1 parameter(s), needs 2");
  expect_rejected(with("class C\n  field x: i32\n  hash = g\nend\nfun g<T>(%c: ref<C>): i32\n  regs %r: i32\nentry:\n  ret %r\nend\n"),
                  "class 'C' hash hook 'g' has its own type parameters");
  // A subclass may use its parent's hook.
  CHECK_EQ(verify_errors(with("class C extends K\n  hash = K.h\nend\n")), std::string());
  // nonnull from T? into an unbounded T (T? is a reference, so T is one too).
  CHECK_EQ(verify_errors("fun f<T>(%a: T?): T\n  regs %b: T\nentry:\n  %b = nonnull %a\n  ret %b\nend\n"),
           std::string());
  expect_rejected("fun f<T, U>(%a: U?): T\n  regs %b: T\nentry:\n  %b = nonnull %a\n  ret %b\nend\n",
                  "expected a ref type");
}
