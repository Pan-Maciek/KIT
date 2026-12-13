// Generic IR (docs/internals/ir.md "Generics"): type parameters, instantiated types,
// `.t` ops, call type arguments, per-instantiation MethodTables and layouts,
// VM quickening, reified type tests, and the verifier rules.

#include "generic_modules.h"
#include "image/image.h"
#include "ir/builder.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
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
  auto errs = verify(*m);
  for (const auto& e : errs) std::println(stderr, "  verify: {}", e);
  REQUIRE(errs.empty());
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
  // 64 and 128 were Box<String?> counted as Box<String>. 256 and 512 are the nullable tests.
  CHECK_EQ(run(m, "reified").as_i32(), 1 + 4 + 8 + 32 + 256 + 512 + 3000);
  expect_contains(run_error(m, "bad_cast"), "cannot cast Box<i32> to Box<f64>\n  at unbox (block 'entry')");
}

TEST(generics_default_and_nullable_params) {
  Module m = load(kGenerics);
  std::string out;
  CHECK_EQ(run(m, "defaults", {}, &out).as_i32(), 0);
  CHECK_EQ(out, "null\nnull\n");
  CHECK_EQ(run(m, "opt_ok").as_i32(), 3);
  expect_contains(run_error(m, "opt_bad"), "invalid instantiation Opt<i32>: field 'v'");
  Vm vm(m);
  expect_contains(vm.call("id", std::vector{Value::of_i32(1)}).error(), "cannot call generic function 'id' from the host");
}

// One MethodTable and layout per exact instantiation. The outer nullable bit
// shares a table; argument nullability does not.
TEST(generics_method_tables) {
  Module m = load(kGenerics);
  TypeTable t(m);
  auto box = [&](Type arg) { return t.mt_for(Type::ref_class("Box", std::vector{arg})); };
  const MethodTable* bi = box(Type::i32());
  const MethodTable* bs = box(Type::ref_string());
  const MethodTable* bsn = box(Type::ref_string().or_null());
  const MethodTable* bf = box(Type::f64());
  REQUIRE(bi && bs && bsn && bf);
  CHECK(bi != bs && bi != bf && bs != bf && bs != bsn);
  CHECK(t.mt_for(Type::ref_class("Box", std::vector{Type::ref_string()}).or_null()) == bs);
  CHECK(t.mt_for(Type::ref_class("Box", std::vector{Type::ref_string().or_null()}).or_null()) == bsn);
  CHECK(box(Type::i32()) == bi);
  CHECK_EQ(bsn->name, std::string("Box<String?>"));
  CHECK(bsn->base_size == bs->base_size);
  CHECK(bsn->ref_runs == bs->ref_runs);
  CHECK(bsn->field_offsets == bs->field_offsets);
  REQUIRE(bs->type_args.size() == 1 && bsn->type_args.size() == 1);
  CHECK(bs->type_args[0] == Type::ref_string());
  CHECK(bsn->type_args[0] == Type::ref_string().or_null());
  const MethodTable* gs = t.mt_for(Type::ref_class("Getter", std::vector{Type::ref_string()}));
  const MethodTable* gsn = t.mt_for(Type::ref_class("Getter", std::vector{Type::ref_string().or_null()}));
  REQUIRE(gs && gsn && gs != gsn);
  CHECK(bs->is_subtype_of(gs));
  CHECK(!bs->is_subtype_of(gsn));
  CHECK(bsn->is_subtype_of(gsn));
  CHECK(!bsn->is_subtype_of(gs));
  const MethodTable* as = t.mt_for(Type::ref_array(Type::ref_string()));
  const MethodTable* asn = t.mt_for(Type::ref_array(Type::ref_string().or_null()));
  REQUIRE(as && asn && as != asn);
  CHECK(as->element == asn->element);
  CHECK(as->parent && asn->parent && as->parent != asn->parent);
  const MethodTable* fns = t.mt_for(Type::ref_func(std::vector{Type::ref_string()}, Type::i32()));
  const MethodTable* fnsn = t.mt_for(Type::ref_func(std::vector{Type::ref_string().or_null()}, Type::i32()));
  REQUIRE(fns && fnsn && fns != fnsn);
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
  expect_contains(text, "class Pair<#A, #B> extends Box<#A>\n");
  expect_contains(text, "fun Vec.push<this #T>(%this: ref<Vec<#T>>, %x: #T)\n");
  expect_contains(text, "fun get_iface<#G: ref<Getter<i32>>>(%g: #G): i32\n");
  expect_contains(text, "%v = call.iface Getter<i32>::get(%g)");
  expect_contains(text, "%outer = call Vec.new<Vec<i32>>()");
  expect_contains(text, "%v = field.load.t %this, Box<#T>::value");
  expect_contains(text, "%b = is.type %o, ref<Box<#T>>");

  std::vector<uint8_t> bytes = image::save(*m1);
  auto loaded = image::load_verified(bytes);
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
  CHECK_EQ(print_module(m).substr(0, 43), std::string("fun pick<#T>(%c: bool, %a: #T, %b: #T): #T\n"));
  CHECK_EQ(run(m, "main").as_f64(), 1.5);
}

TEST(generics_verifier_rejects) {
  constexpr std::string_view kDecls = R"(
interface Getter<#T>
  virtual get(): #T
end
class Box<#T>
  field value: #T
end
class Bounded<#T: ref<Getter<i32>>>
  field g: #T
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
  expect_rejected(with("fun f(%b: ref<Box<i32>>): i32\n  regs %v: i32\nentry:\n  %v = field.load.t %b, Box<i32>::value\n  ret %v\nend\n"),
                  "field Box<i32>.value has type i32, so 'field.load.t' cannot be used");
  expect_rejected(with("fun f<#T>(%b: ref<Box<#T>>): #T\n  regs %v: #T\nentry:\n  %v = field.load.i32 %b, Box<#T>::value\n  ret %v\nend\n"),
                  "field Box<#T>.value has type #T, whose kind depends on the instantiation: use '.t'");
  expect_rejected(with("fun f<#T>(%a: ref<Array<#T>>): #T\n  regs %v: #T\nentry:\n  %v = array.load.ref %a, 0\n  ret %v\nend\n"),
                  "use '.t', not 'array.load.ref'");
  expect_rejected(with("fun f<#T: ref<Plain>>(%a: ref<Array<#T>>): #T\n  regs %v: #T\nentry:\n  %v = array.load.t %a, 0\n  ret %v\nend\n"),
                  "'.t' is only for a type parameter of unknown kind; use .ref");
  // T is not a ref unless bounded; T? is.
  expect_rejected(with("fun f<#T>(%a: #T, %b: #T): bool\n  regs %c: bool\nentry:\n  %c = eq.ref %a, %b\n  ret %c\nend\n"),
                  "first operand %a has type #T, expected a ref type");
  expect_rejected(with("fun f<#T>(): #T\n  regs %v: #T\nentry:\n  %v = const.null\n  ret %v\nend\n"),
                  "destination %v has type #T, expected a ref type");
  expect_rejected(with("fun f<#T: ref<Plain>>(): #T\n  regs %v: #T\nentry:\n  %v = const.null\n  ret %v\nend\n"),
                  "const.null into non-null register %v of type #T");
  CHECK_EQ(verify_errors(with("fun f<#T>(): #T?\n  regs %v: #T?\nentry:\n  %v = const.null\n  ret %v\nend\n")), "");
  // A T value does not go where a concrete type, or another parameter, is expected.
  expect_rejected(with("fun f<#T, #U>(%a: #T): #U\nentry:\n  ret %a\nend\n"), "return value %a has type #T, expected #U");
  expect_rejected(with("fun f<#T>(%a: #T): i32\nentry:\n  ret %a\nend\n"), "return value %a has type #T, expected i32");
  expect_rejected(with("fun f<#T>(%a: #T?): #T\nentry:\n  ret %a\nend\n"), "return value %a has type #T?, expected #T");
  // ... but a bounded one goes where its bound goes; calls on T need a bound.
  CHECK_EQ(verify_errors(with("fun f<#G: ref<Getter<i32>>>(%g: #G): i32\n  regs %v: i32\nentry:\n"
                              "  %v = call.iface Getter<i32>::get(%g)\n  ret %v\nend\n")),
           "");
  expect_rejected(with("fun f<#G>(%g: #G): i32\n  regs %v: i32\nentry:\n  %v = call.iface Getter<i32>::get(%g)\n  ret %v\nend\n"),
                  "receiver %g has type #G, expected ref<Getter<i32>?>");
  expect_rejected(with("fun f<#G: ref<Getter<f64>>>(%g: #G): i32\n  regs %v: i32\nentry:\n"
                       "  %v = call.iface Getter<i32>::get(%g)\n  ret %v\nend\n"),
                  "receiver %g has type #G, expected ref<Getter<i32>?>");
  // Instantiated types are invariant, nullability of arguments included.
  expect_rejected(with("fun f(%a: ref<Box<String>>): ref<Box<String?>>\nentry:\n  ret %a\nend\n"),
                  "return value %a has type ref<Box<String>>, expected ref<Box<String?>>");
  // Call type arguments: count, bounds, substituted parameter types.
  constexpr std::string_view kId = "fun id<#T>(%x: #T): #T\nentry:\n  ret %x\nend\n";
  expect_rejected(with(std::string(kId) + "fun f(%a: i32): i32\nentry:\n  %a = call id(%a)\n  ret %a\nend\n"),
                  "'id' takes 1 type argument(s), got 0");
  expect_rejected(with(std::string(kId) + "fun f(%a: i32): i32\nentry:\n  %a = call id<f64>(%a)\n  ret %a\nend\n"),
                  "argument 1 %a has type i32, expected f64");
  expect_rejected(with(std::string(kId) +
                       "fun f(): ref<String>\n  regs %n: ref<String?>, %s: ref<String>\nentry:\n"
                       "  %n = const.null\n  %s = call id<String>(%n)\n  ret %s\nend\n"),
                  "argument 1 %n has type ref<String?>, expected ref<String>");
  expect_rejected(with("fun g<#T: ref<Getter<i32>>>(%x: #T)\nentry:\n  ret\nend\n"
                       "fun f(%a: ref<Plain>)\nentry:\n  call g<Plain>(%a)\n  ret\nend\n"),
                  "type argument Plain for 'T' is not within its bound ref<Getter<i32>>");
  expect_rejected(with("fun f(%a: ref<Plain>)\nentry:\n  call g<Plain>(%a)\n  ret\nend\n"
                       "fun g<#T>(%x: U)\nentry:\n  ret\nend\n"),
                  "<parse error>");
  expect_rejected(with("fun f<#T>(%x: #T)\n  regs %b: ref<Box<U>>\nentry:\n  ret\nend\n"), "<parse error>");
  // `this` type parameters must be the receiver class's.
  expect_rejected(with("fun Box.get<this #U>(%this: ref<Box<#U>>): #U\n  regs %v: #U\nentry:\n"
                       "  %v = field.load.t %this, Box<#U>::value\n  ret %v\nend\n"),
                  "'this' type parameters need a first parameter of type ref<C<...>>");
  expect_rejected(with("fun Box.get<this #T>(%x: i32): i32\nentry:\n  ret %x\nend\n"), "'this' type parameters need");
  expect_rejected(with("extern fun ext<#T>(%x: #T)\n"), "extern function cannot be generic");
  // A type parameter may share a class's name (std's HashMap<K, V> next to a
  // user's class K); referring to the shadowed class inside is an error.
  CHECK(verify_errors(with("class Plain2<#Plain>\n  field x: i32\nend\n")).empty());
  {
    auto m = parse_module(with("class Plain2<#P>\n  field x: ref<Plain>\nend\n"));
    REQUIRE(m.has_value());
    for (ClassInfo& c : m->classes)
      if (c.name == "Plain2") c.type_params[0].name = "Plain";
    auto errs = verify(*m);
    REQUIRE(!errs.empty());
    CHECK(errs[0].find("names class 'Plain', which type parameter 'Plain' shadows") != std::string::npos);
  }
  expect_rejected(with("fun f<#T: i32>()\nentry:\n  ret\nend\n"), "bound of 'T' must be a ref type");
  // Generic virtual methods are not supported (an impl takes its context from the receiver).
  expect_rejected(R"(
class C
  virtual m() = C.m
end
fun C.m<#U>(%this: ref<C>)
entry:
  ret
end
)",
                  "has its own type parameters (generic virtual methods are not supported)");
  // An override must match the slot's types with the parent's type arguments.
  expect_rejected(R"(
class B<#T>
  virtual get(): #T = B.get
end
class D extends B<i32>
  override B::get[] = D.get
end
fun B.get<this #T>(%this: ref<B<#T>>): #T
  regs %v: #T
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
                  "override D.B::get implementation 'D.get' returns f64, expected i32");
  // Definite assignment covers T registers (the argument may be a non-null ref).
  expect_rejected(with("fun f<#T>(): #T\n  regs %v: #T\nentry:\n  ret %v\nend\n"),
                  "register %v may be read before it is written");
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
  std::vector<uint8_t> bytes = image::save(m);
  auto loaded = image::load_verified(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(*loaded == m);
  CHECK_EQ(run(*loaded, "refs").as_i32(), 155 + 8000 + 1);
}

TEST(generics_eq_hash_verifier) {
  constexpr std::string_view kDecls = R"(
class Any
  virtual equals(ref<Any>): bool = Any.equals
  virtual hashCode(): u64 = Any.hashCode
  virtual other(): u64 = Any.hashCode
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
)";
  auto with = [&](std::string_view s) { return std::string(kDecls) + std::string(s); };
  expect_rejected(with("fun f(%a: ref<Any>, %b: ref<Any>): bool\n  regs %r: bool\nentry:\n  %r = call.t Any::equals(%a, %b)\n  ret %r\nend\n"),
                  "'call.t' arguments must have a type parameter, primitive or struct type");
  expect_rejected(with("fun f<#T, #U>(%a: #T, %b: #U): bool\n  regs %r: bool\nentry:\n  %r = call.t Any::equals(%a, %b)\n  ret %r\nend\n"),
                  "'call.t Any::equals' arguments must have the same type");
  expect_rejected(with("fun f<#T>(%a: #T): bool\n  regs %r: bool\nentry:\n  %r = call.t Any::hashCode(%a)\n  ret %r\nend\n"),
                  "destination %r has type bool, expected u64");
  expect_rejected(with("fun f<#T>(%a: #T): u64\n  regs %r: u64\nentry:\n  %r = call.t Any::other(%a)\n  ret %r\nend\n"),
                  "'call.t' supports only Any::equals and Any::hashCode");
  expect_rejected(with("fun f<#T>(%a: #T): bool\n  regs %r: bool\nentry:\n  %r = call.t Any::equals(%a)\n  ret %r\nend\n"),
                  "'call.t Any::equals' expects 2 argument(s)");
  // nonnull from T? into an unbounded T (T? is a reference, so T is one too).
  CHECK_EQ(verify_errors("fun f<#T>(%a: #T?): #T\n  regs %b: #T\nentry:\n  %b = nonnull %a\n  ret %b\nend\n"),
           std::string());
  expect_rejected("fun f<#T, #U>(%a: #U?): #T\n  regs %b: #T\nentry:\n  %b = nonnull %a\n  ret %b\nend\n",
                  "expected a ref type");
}
