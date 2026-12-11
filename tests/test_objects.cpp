// Interpreter tests for classes, arrays, strings and the print intrinsics.
// Every program runs twice: with a normal heap and in GC stress mode.

#include <bit>
#include <cmath>
#include <filesystem>
#include <limits>
#include <unistd.h>

#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "runtime/object.h"
#include "test.h"
#include "vm/interpreter.h"

using namespace kit;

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

// Runs fn in both heap modes; checks that both agree and returns the result
// of the normal run (refs in it are only valid if `keep` is given).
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

std::string run_error(const Module& m, std::string_view fn, std::vector<Value> args = {}) {
  Interpreter interp(m);
  auto r = interp.call(fn, args);
  REQUIRE(!r.has_value());
  return r.error();
}

void expect_contains(const std::string& haystack, std::string_view needle) {
  if (haystack.find(needle) == std::string::npos) {
    std::println(stderr, "  expected to find: {}\n  in: {}", needle, haystack);
    CHECK(false);
  }
}

constexpr std::string_view kAllFields = R"(
class All
  field b: bool
  field u: u8
  field i: i32
  field l: i64
  field f: f64
  field next: ref<All>
  field s: ref<String>
  field any: ref
end

fun make(): ref<All>
  regs %o: ref<All>, %b: bool, %i: i32, %l: i64, %f: f64, %s: ref<String>
entry:
  %o = new All
  %b = const.bool true
  field.store.bool %o, All::b, %b
  %i = const.i32 513
  field.store.u8 %o, All::u, %i
  %i = const.i32 -7
  field.store.i32 %o, All::i, %i
  %l = const.i64 -9223372036854775808
  field.store.i64 %o, All::l, %l
  %f = const.f64 2.5
  field.store.f64 %o, All::f, %f
  field.store.ref %o, All::next, %o
  %s = const.str "field"
  field.store.ref %o, All::s, %s
  ret %o
end

fun get_bool(): bool
  regs %o: ref<All>, %v: bool
entry:
  %o = call make()
  %v = field.load.bool %o, All::b
  ret %v
end

fun get_u8(): i32
  regs %o: ref<All>, %v: i32
entry:
  %o = call make()
  %v = field.load.u8 %o, All::u
  ret %v
end

fun get_i32(): i32
  regs %o: ref<All>, %v: i32
entry:
  %o = call make()
  %v = field.load.i32 %o, All::i
  ret %v
end

fun get_i64(): i64
  regs %o: ref<All>, %v: i64
entry:
  %o = call make()
  %v = field.load.i64 %o, All::l
  ret %v
end

fun get_f64(): f64
  regs %o: ref<All>, %v: f64
entry:
  %o = call make()
  %v = field.load.f64 %o, All::f
  ret %v
end

; The self-reference survives (and is updated by) collections.
fun self_ref(): bool
  regs %o: ref<All>, %n: ref<All>, %junk: ref<All>, %b: bool
entry:
  %o = call make()
  %junk = new All
  %junk = new All
  %n = field.load.ref %o, All::next
  %b = eq.ref %n, %o
  ret %b
end

fun get_str(): i32
  regs %o: ref<All>, %s: ref<String>, %n: i32
entry:
  %o = call make()
  %s = field.load.ref %o, All::s
  %n = string.len %s
  ret %n
end

; Fresh objects are zeroed.
fun zeroed(): bool
  regs %o: ref<All>, %b: bool, %i: i32, %l: i64, %f: f64, %r: ref<All>, %any: ref, %ok: bool, %t: bool
entry:
  %o = new All
  %b = field.load.bool %o, All::b
  %ok = not %b
  %i = field.load.u8 %o, All::u
  %t = eq.i32 %i, 0
  %ok = and.bool %ok, %t
  %i = field.load.i32 %o, All::i
  %t = eq.i32 %i, 0
  %ok = and.bool %ok, %t
  %l = field.load.i64 %o, All::l
  %t = eq.i64 %l, 0
  %ok = and.bool %ok, %t
  %f = field.load.f64 %o, All::f
  %t = eq.f64 %f, 0.0
  %ok = and.bool %ok, %t
  %r = field.load.ref %o, All::next
  %any = field.load.ref %o, All::any
  %t = eq.ref %r, %any
  %ok = and.bool %ok, %t
  ret %ok
end
)";

}  // namespace

TEST(objects_field_load_store_each_type) {
  Module m = load(kAllFields);
  CHECK(run(m, "get_bool").as_bool());
  CHECK_EQ(run(m, "get_u8").as_i32(), 1);  // 513 & 0xff
  CHECK_EQ(run(m, "get_i32").as_i32(), -7);
  CHECK_EQ(run(m, "get_i64").as_i64(), std::numeric_limits<int64_t>::min());
  CHECK_EQ(run(m, "get_f64").as_f64(), 2.5);
  CHECK(run(m, "self_ref").as_bool());
  CHECK_EQ(run(m, "get_str").as_i32(), 5);
  CHECK(run(m, "zeroed").as_bool());
}

TEST(objects_arrays_each_element_type) {
  Module m = load(R"(
fun ints(): i64
  regs %a: ref<Array<i32>>, %b: ref<Array<i64>>, %v: i32, %w: i64, %sum: i64, %k: i32
entry:
  %k = const.i32 2
  %a = array.new.i32 %k
  %v = const.i32 -2147483648
  array.store.i32 %a, 1, %v
  %v = array.load.i32 %a, 1
  %sum = i32.to.i64 %v
  %v = array.load.i32 %a, 0
  %w = i32.to.i64 %v
  %sum = add.i64 %sum, %w
  %k = const.i32 3
  %b = array.new.i64 %k
  %w = const.i64 9223372036854775807
  array.store.i64 %b, 2, %w
  %w = array.load.i64 %b, 2
  %sum = add.i64 %sum, %w
  ret %sum
end

fun floats(): f64
  regs %a: ref<Array<f64>>, %f: f64, %g: f64, %k: i32
entry:
  %k = const.i32 2
  %a = array.new.f64 %k
  %f = const.f64 -0.25
  array.store.f64 %a, 0, %f
  %f = array.load.f64 %a, 0
  %g = array.load.f64 %a, 1
  %f = add.f64 %f, %g
  ret %f
end

fun bools(): bool
  regs %a: ref<Array<bool>>, %t: bool, %x: bool, %k: i32
entry:
  %k = const.i32 2
  %a = array.new.bool %k
  %t = const.bool true
  array.store.bool %a, 1, %t
  %t = array.load.bool %a, 1
  %x = array.load.bool %a, 0
  %t = xor.bool %t, %x
  ret %t
end

fun bytes(): i32
  regs %a: ref<Array<u8>>, %v: i32, %sum: i32, %k: i32
entry:
  %k = const.i32 3
  %a = array.new.u8 %k
  %v = const.i32 -1
  array.store.u8 %a, 0, %v
  %v = const.i32 128
  array.store.u8 %a, 1, %v
  %v = array.load.u8 %a, 0
  %sum = mov %v
  %v = array.load.u8 %a, 1
  %sum = add.i32 %sum, %v
  %v = array.load.u8 %a, 2
  %sum = add.i32 %sum, %v
  ret %sum
end

fun empty(): i32
  regs %a: ref<Array<f64>>, %n: i32, %k: i32
entry:
  %k = const.i32 0
  %a = array.new.f64 %k
  %n = array.len %a
  ret %n
end

; Strings and nested arrays as elements; untyped refs as elements.
fun refs(): i32
  regs %a: ref<Array<String>>, %s: ref<String>, %m: ref<Array<Array<i32>>>, %row: ref<Array<i32>>, %u: ref<Array<ref>>, %any: ref, %k: i32
  regs %n: i32, %t: i32
entry:
  %k = const.i32 2
  %a = array.new.ref %k
  %s = const.str "four"
  array.store.ref %a, 1, %s
  %s = array.load.ref %a, 1
  %n = string.len %s
  %k = const.i32 2
  %m = array.new.ref %k
  %k = const.i32 5
  %row = array.new.i32 %k
  array.store.ref %m, 0, %row
  %row = array.load.ref %m, 0
  %t = array.len %row
  %n = add.i32 %n, %t
  %k = const.i32 1
  %u = array.new.ref %k
  %any = array.load.ref %u, 0
  ret %n
end
)");
  CHECK_EQ(run(m, "ints").as_i64(), int64_t{9223372036854775807} - 2147483648LL);
  CHECK_EQ(run(m, "floats").as_f64(), -0.25);
  CHECK(run(m, "bools").as_bool());
  CHECK_EQ(run(m, "bytes").as_i32(), 255 + 128);
  CHECK_EQ(run(m, "empty").as_i32(), 0);
  CHECK_EQ(run(m, "refs").as_i32(), 9);
}

TEST(objects_string_literals_and_print) {
  Module m = load(R"(
fun main(): ref<String>
  regs %s: ref<String>, %i: i32, %l: i64, %f: f64, %b: bool, %n: ref<String?>
entry:
  %s = const.str "a\tb\n\"q\" \\ \x41\x00z é"
  print.str %s
  %i = string.len %s
  print.i32 %i
  %l = const.i64 -5000000000
  print.i64 %l
  %f = const.f64 0.1
  print.f64 %f
  %f = const.f64 -inf
  print.f64 %f
  %b = const.bool false
  print.bool %b
  print.str %n
  ret %s
end
)");
  std::string out;
  Interpreter interp(m);
  interp.capture_output = &out;
  auto r = interp.call("main", {});
  REQUIRE(r.has_value());
  auto* s = reinterpret_cast<StringObject*>(r->bits);
  std::string expected_str("a\tb\n\"q\" \\ A\0z \xc3\xa9", 16);
  CHECK_EQ(s->view(), std::string_view(expected_str));
  CHECK_EQ(s->c_str()[s->byte_length], '\0');
  CHECK(interp.heap().in_image(s));
  CHECK(!interp.heap().in_heap(s));
  CHECK(s->mt() == interp.types().string_mt());
  CHECK_EQ(out, expected_str + "\n16\n-5000000000\n0.1\n-inf\nfalse\nnull\n");
  // Same output under stress.
  run(m, "main", {}, &out);
}

TEST(objects_runtime_errors) {
  Module m = load(R"(
class P
  field x: i32
  field p: ref<P?>
end

fun null_field(): i32
  regs %o: ref<P?>, %v: i32
entry:
  %v = field.load.i32 %o, P::x
  ret %v
end

fun null_store()
  regs %o: ref<P?>, %v: i32
entry:
  field.store.i32 %o, P::x, %v
  ret
end

fun null_ref_store()
  regs %o: ref<P?>
entry:
  field.store.ref %o, P::p, %o
  ret
end

fun inner(%a: ref<Array<i32>>, %i: i32): i32
  regs %v: i32
entry:
  %v = array.load.i32 %a, %i
  ret %v
end

fun oob(%i: i32): i32
  regs %a: ref<Array<i32>>, %v: i32, %k: i32
entry:
  %k = const.i32 3
  %a = array.new.i32 %k
  %v = call inner(%a, %i)
  ret %v
end

fun oob_store(%i: i32)
  regs %a: ref<Array<P?>>, %p: ref<P?>, %k: i32
entry:
  %k = const.i32 2
  %a = array.new.ref %k
  array.store.ref %a, %i, %p
  ret
end

fun null_len(): i32
  regs %a: ref<Array<u8>?>, %v: i32
entry:
  %v = array.len %a
  ret %v
end

fun null_strlen(): i32
  regs %s: ref<String?>, %v: i32
entry:
  %v = string.len %s
  ret %v
end

fun neg_len(%n: i32): i32
  regs %a: ref<Array<bool>>
entry:
  %a = array.new.bool %n
  ret %n
end

fun check_nn(%o: ref<P?>): ref<P>
  regs %p: ref<P>
entry:
  %p = nonnull %o
  ret %p
end

fun nonnull_trap(%make: bool): i32
  regs %n: ref<P?>, %p: ref<P>, %v: i32
entry:
  br %make, make, call
make:
  %p = new P
  %v = const.i32 41
  field.store.i32 %p, P::x, %v
  %n = mov %p
  jmp call
call:
  %p = call check_nn(%n)
  %v = field.load.i32 %p, P::x
  ret %v
end
)");
  expect_contains(run_error(m, "null_field"), "null reference in 'field.load.i32'\n  at null_field (block 'entry')");
  expect_contains(run_error(m, "null_store"), "null reference in 'field.store.i32'");
  expect_contains(run_error(m, "null_ref_store"), "null reference in 'field.store.ref'");
  expect_contains(run_error(m, "oob", {Value::of_i32(3)}),
                  "array index 3 out of bounds for length 3\n  at inner (block 'entry')\n  at oob (block 'entry')");
  expect_contains(run_error(m, "oob", {Value::of_i32(-1)}), "array index -1 out of bounds for length 3");
  CHECK_EQ(run(m, "oob", {Value::of_i32(2)}).as_i32(), 0);
  expect_contains(run_error(m, "oob_store", {Value::of_i32(2)}), "array index 2 out of bounds for length 2");
  expect_contains(run_error(m, "null_len"), "null reference in 'array.len'");
  expect_contains(run_error(m, "null_strlen"), "null reference in 'string.len'");
  expect_contains(run_error(m, "neg_len", {Value::of_i32(-1)}), "negative array length -1");
  CHECK_EQ(run(m, "neg_len", {Value::of_i32(0)}).as_i32(), 0);
  // nonnull: the value itself if non-null, else the null-reference trap (as for `!!`).
  CHECK_EQ(run(m, "nonnull_trap", {Value::of_bool(true)}).as_i32(), 41);
  expect_contains(run_error(m, "nonnull_trap", {Value::of_bool(false)}),
                  "null reference in 'nonnull'\n  at check_nn (block 'entry')\n  at nonnull_trap (block 'call')");
}

TEST(objects_null_arguments_from_host) {
  Module m = load(R"(
class P
  field x: i32
end

fun is_null(%p: ref<P?>): bool
  regs %n: ref<P?>, %b: bool
entry:
  %n = const.null
  %b = eq.ref %p, %n
  ret %b
end
)");
  CHECK(run(m, "is_null", {Value::null()}).as_bool());
  auto v = parse_value(Type::ref_class("P"), "null");
  REQUIRE(v.has_value());
  CHECK(run(m, "is_null", {*v}).as_bool());
}

TEST(objects_globals_and_gc_roots) {
  Module m = load(R"(
global g_i32: i32
global g_i64: i64
global g_f64: f64
global g_bool: bool
global g_u8: u8
global g_node: ref<Node>

class Node
  field value: i32
  field next: ref<Node>
end

fun __kit_init()
  regs %n: ref<Node>, %v: i32, %b: bool
entry:
  %n = new Node
  %v = const.i32 77
  field.store.i32 %n, Node::value, %v
  global.store.ref g_node, %n
  %v = const.i32 300
  global.store.u8 g_u8, %v
  %b = const.bool true
  global.store.bool g_bool, %b
  ret
end

fun churn(%n: i32)
  regs %i: i32, %c: bool, %tmp: ref<Node>
entry:
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %tmp = new Node
  %i = add.i32 %i, 1
  jmp loop
done:
  ret
end

fun main(): i32
  regs %n: ref<Node>, %v: i32, %u: i32, %b: bool, %l: i64, %d: f64, %k: i32
entry:
  %k = const.i32 50
  call churn(%k)
  %n = global.load.ref g_node
  %v = field.load.i32 %n, Node::value
  %u = global.load.u8 g_u8
  %b = global.load.bool g_bool
  %l = const.i64 5
  global.store.i64 g_i64, %l
  %l = global.load.i64 g_i64
  %d = const.f64 2.5
  global.store.f64 g_f64, %d
  %d = global.load.f64 g_f64
  %v = add.i32 %v, %u
  br %b, add_more, done
add_more:
  %k = i64.to.i32 %l
  %v = add.i32 %v, %k
  %k = f64.to.i32 %d
  %v = add.i32 %v, %k
  global.store.i32 g_i32, %v
  %v = global.load.i32 g_i32
  jmp done
done:
  ret %v
end
)");
  // Canonical printer round-trip.
  std::string printed = print_module(m);
  auto reparsed = parse_module(printed, "g.kir");
  REQUIRE(reparsed.has_value());
  CHECK(*reparsed == m);
  // 77 + (300 & 0xFF = 44) + 5 + 2 = 128; also runs under --gc-stress in run().
  CHECK_EQ(run(m, "main", {}).as_i32(), 128);
}

TEST(objects_extern_natives_and_exit) {
  namespace fs = std::filesystem;
  fs::path tmp = fs::temp_directory_path() / std::format("kit_native_test_{}.txt", ::getpid());
  std::string path_str = tmp.string();

  Module m = load(R"(
extern fun kit.rt.stdoutWrite(%bytes: ref<ReadOnlyArray<u8>>, %len: i32)
extern fun kit.rt.stderrWrite(%bytes: ref<ReadOnlyArray<u8>>, %len: i32)
extern fun kit.rt.writeFile(%path: ref<ReadOnlyArray<u8>>, %plen: i32, %data: ref<ReadOnlyArray<u8>>, %dlen: i32): bool
extern fun kit.rt.readFile(%path: ref<ReadOnlyArray<u8>>, %plen: i32): ref<Array<u8>>
extern fun kit.rt.doubleToBytes(%d: f64): ref<Array<u8>>
extern fun kit.rt.parseDouble(%bytes: ref<ReadOnlyArray<u8>>, %len: i32): f64
extern fun kit.rt.stringBytes(%s: ref<String>): ref<Array<u8>>
extern fun kit.rt.stringFromBytes(%bytes: ref<ReadOnlyArray<u8>>, %len: i32): ref<String>
extern fun kit.rt.exit(%code: i32)

fun test_io(%path: ref<String>): f64
  regs %pb: ref<Array<u8>>, %plen: i32, %s: ref<String>, %sb: ref<Array<u8>>, %slen: i32, %ok: bool, %rd: ref<Array<u8>>, %rlen: i32, %rs: ref<String>, %db: ref<Array<u8>>, %dlen: i32, %d: f64, %missing: ref<String>, %mb: ref<Array<u8>>, %mres: ref<Array<u8>>
entry:
  %pb = call kit.rt.stringBytes(%path)
  %plen = string.len %path
  %s = const.str "hello io"
  %sb = call kit.rt.stringBytes(%s)
  %slen = string.len %s
  call kit.rt.stdoutWrite(%sb, %slen)
  call kit.rt.stderrWrite(%sb, %slen)
  %ok = call kit.rt.writeFile(%pb, %plen, %sb, %slen)
  %rd = call kit.rt.readFile(%pb, %plen)
  %rlen = array.len %rd
  %rs = call kit.rt.stringFromBytes(%rd, %rlen)
  print.str %rs
  %missing = const.str "/nonexistent/kit/path/definitely_missing_12345"
  %mb = call kit.rt.stringBytes(%missing)
  %slen = string.len %missing
  %mres = call kit.rt.readFile(%mb, %slen)
  %d = const.f64 3.25
  %db = call kit.rt.doubleToBytes(%d)
  %dlen = array.len %db
  %d = call kit.rt.parseDouble(%db, %dlen)
  ret %d
end

fun test_exit(): i32
  regs %c: i32
entry:
  %c = const.i32 42
  call kit.rt.exit(%c)
  %c = const.i32 99
  ret %c
end

; readFile on a directory must return null, not a runtime error.
fun dir_read_is_null(%path: ref<String>): bool
  regs %pb: ref<Array<u8>>, %plen: i32, %res: ref<Array<u8>?>, %null: ref<Array<u8>?>, %same: bool
entry:
  %pb = call kit.rt.stringBytes(%path)
  %plen = string.len %path
  %res = call kit.rt.readFile(%pb, %plen)
  %null = const.null
  %same = eq.ref %res, %null
  ret %same
end
)");

  {
    HeapOptions opts;
    opts.stress = true;
    Interpreter interp(m, opts);
    std::string out, err;
    interp.capture_output = &out;
    interp.capture_stderr = &err;
    HandleScope scope(interp.heap());
    StringObject* ps = interp.heap().alloc_string(interp.types().string_mt(), path_str);
    REQUIRE(ps != nullptr);
    std::vector<Value> args{Value{Type::ref_string(), reinterpret_cast<uint64_t>(ps)}};
    auto r = interp.call("test_io", args);
    if (!r) std::println(stderr, "  {}", r.error());
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_f64(), 3.25);
    CHECK_EQ(out, "hello iohello io\n");
    CHECK_EQ(err, "hello io");

    // A directory opens as an ifstream but is not a readable file.
    fs::path dir = tmp.parent_path();
    StringObject* ds = interp.heap().alloc_string(interp.types().string_mt(), dir.string());
    REQUIRE(ds != nullptr);
    std::vector<Value> dargs{Value{Type::ref_string(), reinterpret_cast<uint64_t>(ds)}};
    auto d = interp.call("dir_read_is_null", dargs);
    if (!d) std::println(stderr, "  {}", d.error());
    REQUIRE(d.has_value());
    CHECK(d->as_bool());
  }
  {
    Interpreter interp(m);
    auto r = interp.call("test_exit", {});
    REQUIRE(r.has_value());
    REQUIRE(interp.exit_code().has_value());
    int32_t code = *interp.exit_code();
    CHECK_EQ(code, 42);
  }
  fs::remove(tmp);

  // Runtime rejects extern with wrong signature; verifier rejects global type mismatch.
  Module bad_sig = load(R"(
extern fun kit.rt.exit(%code: i64)
fun main()
  regs %x: i64
entry:
  call kit.rt.exit(%x)
  ret
end
)");
  expect_contains(run_error(bad_sig, "main"), "does not match runtime binding");

  Module bad_glob = *parse_module("global g: i32\nfun main(): i64\n  regs %x: i64\nentry:\n  %x = global.load.i64 g\n  ret %x\nend\n", "bg");
  auto errs = verify(bad_glob);
  CHECK(!errs.empty());
}

TEST(ir_inheritance_interfaces_vtable_and_casts) {
  const char* src = R"(
interface Named
  vmethod tag(): i32
end

interface Described extends Named
  vmethod score(i32): i32
end

abstract class Base
  field id: i32
  field label: ref<String>
  vmethod kind(): i32
  vmethod bonus(): i32 = Base.bonus
  iface Named = [_]
end

class Sub extends Base
  field extra: i32
  field child: ref<Sub>
  vmethod kind(): i32 = Sub.kind
  vmethod bonus(): i32 = Base.bonus
  iface Named = [Sub.tag]
  iface Described = [Sub.score]
end

fun Base.bonus(%self: ref<Base>): i32
  regs %x: i32
entry:
  %x = field.load.i32 %self, Base::id
  ret %x
end

fun Sub.kind(%self: ref<Sub>): i32
  regs %a: i32, %b: i32, %r: i32
entry:
  %a = field.load.i32 %self, Base::id
  %b = field.load.i32 %self, Sub::extra
  %r = add.i32 %a, %b
  ret %r
end

fun Sub.tag(%self: ref<Sub>): i32
  regs %s: ref<String>, %n: i32
entry:
  %s = field.load.ref %self, Base::label
  %n = string.len %s
  ret %n
end

fun Sub.score(%self: ref<Sub>, %mul: i32): i32
  regs %k: i32, %r: i32
entry:
  %k = call.virt Base::kind(%self)
  %r = mul.i32 %k, %mul
  ret %r
end

fun run_all(): i32
  regs %s: ref<Sub>, %b: ref<Base>, %n: ref<Named>, %d: ref<Described>, %st: ref<String>, %v1: i32, %v2: i32, %v3: i32, %v4: i32, %ok1: bool, %ok2: bool, %ok3: bool, %ok4: bool, %nullb: ref<Base?>, %back: ref<Sub>, %res: i32
entry:
  %s = new Sub
  %v1 = const.i32 7
  field.store.i32 %s, Base::id, %v1
  %st = const.str "hello"
  field.store.ref %s, Base::label, %st
  %v2 = const.i32 3
  field.store.i32 %s, Sub::extra, %v2
  field.store.ref %s, Sub::child, %s
  %b = mov %s
  %n = mov %s
  %d = mov %s
  %v1 = call.virt Base::kind(%b)
  %v2 = call.virt Base::bonus(%b)
  %v3 = call.iface Named::tag(%n)
  %v4 = const.i32 4
  %v4 = call.iface Described::score(%d, %v4)
  %ok1 = is.type %b, ref<Sub>
  %ok2 = is.type %b, ref<Described>
  %ok3 = is.type %nullb, ref<Sub>
  %back = cast %b, ref<Sub>
  %ok4 = eq.ref %back, %s
  %res = add.i32 %v1, %v2
  %res = add.i32 %res, %v3
  %res = add.i32 %res, %v4
  br %ok1, t1, bad
t1:
  br %ok2, t2, bad
t2:
  br %ok3, bad, t3
t3:
  br %ok4, good, bad
good:
  ret %res
bad:
  %res = const.i32 -1
  ret %res
end

fun bad_cast(): ref<String>
  regs %s: ref<Sub>, %b: ref<Base>, %bad: ref<String>
entry:
  %s = new Sub
  %b = mov %s
  %bad = cast %b, ref<String>
  ret %bad
end
)";
  Module m = load(src);
  // Text round-trip.
  std::string printed = print_module(m);
  auto reparsed = parse_module(printed, "rt");
  if (!reparsed) std::println(stderr, "reparse error: {}", reparsed.error());
  REQUIRE(reparsed.has_value());
  CHECK(verify(*reparsed).empty());
  CHECK(*reparsed == m);

  // Image v3 round-trip.
  auto bytes = image::save(m);
  auto loaded = image::load_verified(bytes);
  if (!loaded) std::println(stderr, "image load error: {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(*loaded == m);

  // Execute under GC stress: v1=10, v2=7, v3=5, v4=40 -> 62.
  HeapOptions opts;
  opts.stress = true;
  Interpreter interp(*loaded, opts);
  auto r = interp.call("run_all", {});
  if (!r) std::println(stderr, "run_all error: {}", r.error());
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_i32(), 62);

  // Failed cast traps cleanly.
  expect_contains(run_error(*loaded, "bad_cast"), "cannot cast Sub to String");

  // Verifier rejections: instantiating abstract class or interface.
  auto bad_new_abs = parse_module(
      "abstract class A\nend\nfun f(): ref<A>\n  regs %a: ref<A>\nentry:\n  %a = new A\n  ret %a\nend\n", "ba");
  REQUIRE(bad_new_abs.has_value());
  CHECK(!verify(*bad_new_abs).empty());

  auto bad_cycle = parse_module("class A extends B\nend\nclass B extends A\nend\n", "bc");
  REQUIRE(bad_cycle.has_value());
  CHECK(!verify(*bad_cycle).empty());
}
