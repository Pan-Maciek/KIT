// Cross-checks Kit's IR verifier (`kitc --verify FILE.kimg`) against C++
// `kit::verify` across valid programs (`examples/*.k`, generics, closures,
// structs, arrays, strings, nullability, multi-module linked images,
// `kitc.kimg`) and invalid modules covering every major verifier category.

#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "support/compile_helper.h"
#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"
#include "ir/builder.h"
#include "ir/parser.h"
#include "ir/verifier.h"
#include "runtime/heap.h"
#include "vm/vm.h"

namespace fs = std::filesystem;

namespace {

struct VerifyRun {
  int exit_code = 0;
  std::string err;
};

Vm& shared_kitc_vm() {
  static auto* vm = [] {
    HeapOptions heap_options;
    heap_options.initial_size = std::size_t{64} << 20;
    heap_options.stress_from_env = false;
    JitOptions jit_options = JitOptions::from_env();
    jit_options.log = false;
    return new Vm(kitc_module(), heap_options, std::move(jit_options));
  }();
  return *vm;
}

VerifyRun run_kit_verify(std::span<const uint8_t> kimg_bytes) {
  static std::size_t counter = 0;
  fs::path tmp = fs::temp_directory_path() /
                 ("kit_verify_test_" + std::to_string(getpid()) + "_" + std::to_string(counter++) + ".kimg");
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    REQUIRE(out.good());
    out.write(reinterpret_cast<const char*>(kimg_bytes.data()), static_cast<std::streamsize>(kimg_bytes.size()));
    REQUIRE(out.good());
  }

  Vm& vm = shared_kitc_vm();
  vm.clear_exit_code();
  const Module& kitc = kitc_module();
  const Function* fn = kitc.find("main");
  REQUIRE(fn != nullptr);

  std::string out_buf;
  std::string err_buf;
  vm.capture_output = &out_buf;
  vm.capture_stderr = &err_buf;

  std::expected<Value, std::string> result;
  {
    HandleScope scope(vm.heap());
    ArrayObject* raw = vm.heap().alloc_array(vm.types().string_array_mt(), 2);
    REQUIRE(raw != nullptr);
    Handle<ArrayObject> arr(vm.heap(), raw);
    std::string flag = "--verify";
    std::string path_str = tmp.string();
    StringObject* raw_s0 = vm.heap().alloc_string(vm.types().string_mt(), flag);
    REQUIRE(raw_s0 != nullptr);
    Handle<StringObject> s0(vm.heap(), raw_s0);
    StringObject* s1 = vm.heap().alloc_string(vm.types().string_mt(), path_str);
    REQUIRE(s1 != nullptr);
    vm.heap().store_ref(arr.get(), arr->data(), s0.get());
    vm.heap().store_ref(arr.get(), arr->data() + 8, s1);
    Value v{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())};
    result = vm.call("main", std::span(&v, 1));
  }
  vm.capture_output = nullptr;
  vm.capture_stderr = nullptr;

  std::error_code ec;
  fs::remove(tmp, ec);

  int rc = 0;
  if (auto code = vm.exit_code()) rc = *code;
  else if (!result) {
    err_buf += result.error();
    rc = 1;
  }
  return VerifyRun{rc, std::move(err_buf)};
}

void expect_valid_kimg(std::span<const uint8_t> bytes, std::string_view label) {
  auto loaded = image::load_verified(bytes);
  if (!loaded) std::println(stderr, "  C++ load_verified failed on {}: {}", label, loaded.error());
  REQUIRE(loaded.has_value());

  VerifyRun r = run_kit_verify(bytes);
  if (r.exit_code != 0 || !r.err.empty()) {
    std::println(stderr, "  Kit --verify failed on {} (exit {}): {}", label, r.exit_code, r.err);
  }
  CHECK_EQ(r.exit_code, 0);
  CHECK(r.err.empty());
}

void expect_both_reject(Module& m, std::string_view label, bool link_first = false) {
  if (link_first) {
    auto lr = m.link();
    (void)lr;
  }
  auto cpp_errs = kit::verify(m);
  auto bytes = image::save(m, image::SaveOptions{.part = false});
  auto loaded = image::load_verified(bytes);
  bool cpp_rejected = !cpp_errs.empty() || !loaded.has_value();
  if (!cpp_rejected) {
    std::println(stderr, "  C++ verifier unexpectedly accepted: {}", label);
  }
  CHECK(cpp_rejected);

  VerifyRun r = run_kit_verify(bytes);
  if (r.exit_code == 0 || r.err.empty()) {
    std::println(stderr, "  Kit --verify unexpectedly accepted: {}", label);
  }
  CHECK(r.exit_code != 0);
  CHECK(!r.err.empty());
}

void expect_both_reject_kir(std::string_view kir, std::string_view label) {
  auto m = parse_module(kir, "t.kir");
  if (!m) std::println(stderr, "  parse_module failed for {}: {}", label, m.error());
  REQUIRE(m.has_value());
  expect_both_reject(*m, label, true);
}

}  // namespace

TEST(image_verifier_valid_programs_and_kitc) {
  // 1. kitc.kimg itself
  expect_valid_kimg(image::save(kitc_module()), "kitc.kimg");

  // 2. Examples
  for (const char* ex : {"fib.k", "binary_trees.k", "mandelbrot.k"}) {
    std::string rel = std::string("examples/") + ex;
    auto kimg = compile_kimg(std::vector<SourceFile>{{rel, image_test::read_source(rel)}});
    REQUIRE(kimg.has_value());
    expect_valid_kimg(*kimg, rel);
  }

  // 3. Generics, closures, structs, arrays, strings, nullability
  auto rich = compile_kimg(std::vector<SourceFile>{{"rich.k", R"(
struct Vec2(val x: Int, val y: Int) {
  fun sum(): Int = x + y
}
interface Mapper<A, B> {
  fun apply(a: A): B
}
class Box<T>(var v: T) : Mapper<T, T> {
  override fun apply(a: T): T = a
}
fun <T> makeAdder(base: T, f: (T) -> Int): () -> Int = { f(base) }
fun main(): Int {
  val v = Vec2(3, 4)
  val b = Box<Int>(v.sum())
  val s: String? = "hello"
  val len = if (s != null) s.length else 0
  val arr = Array<Int>(2)
  arr[0] = b.apply(len)
  val fn = makeAdder<Int>(arr[0], { x: Int -> x + 1 })
  return fn()
}
)"}});
  REQUIRE(rich.has_value());
  expect_valid_kimg(*rich, "rich.k");

  // 4. Multi-module linked image
  auto std_part = compile_module({}, {}, "std");
  REQUIRE(std_part.has_value());
  std::vector<ModuleSpec> specs = {{"core", {}}, {"app2", {"core"}}};
  SourceFile core{"core.k", "package core\nclass Pair<A, B>(val a: A, val b: B)\nfun add1(x: Int): Int = x + 1\n",
                  "core"};
  SourceFile app{"app.k", "package app\nimport core.*\nfun main(): Int = add1(Pair<Int, Int>(40, 1).a)\n", "app2"};
  auto core_part = compile_module(std::array{core}, std::span(specs).first(1), "core");
  auto app_part = compile_module(std::array{core, app}, specs, "app2");
  REQUIRE(core_part.has_value());
  REQUIRE(app_part.has_value());
  auto linked = link_parts({*std_part, *core_part, *app_part});
  REQUIRE(linked.ok());
  expect_valid_kimg(image::save(*linked.module), "multi_module_linked");
}

TEST(image_verifier_rejects_module_and_type_errors) {
  // Unknown entry
  {
    Module m;
    m.entry = "missing_entry";
    expect_both_reject(m, "unknown entry");
  }

  // Duplicate global & invalid global type & unknown global init
  {
    Module m;
    m.globals.push_back({"g", Type::i32(), ""});
    m.globals.push_back({"g", Type::i32(), ""});
    expect_both_reject(m, "duplicate global");
  }
  {
    Module m;
    m.globals.push_back({"g", Type::struct_("S"), ""});
    expect_both_reject(m, "wide global type");
  }
  {
    Module m;
    m.globals.push_back({"g", Type::i32(), "nope"});
    expect_both_reject(m, "unknown global init");
  }

  // Duplicate struct, struct cycle, bad size/align/offset, bad equals/hash
  {
    Module m;
    m.structs.push_back({"S", 4, 4, {{"x", Type::i32(), 0}}, "", ""});
    m.structs.push_back({"S", 4, 4, {{"x", Type::i32(), 0}}, "", ""});
    expect_both_reject(m, "duplicate struct");
  }
  {
    Module m;
    m.structs.push_back({"A", 4, 4, {{"b", Type::struct_("B"), 0}}, "", ""});
    m.structs.push_back({"B", 4, 4, {{"a", Type::struct_("A"), 0}}, "", ""});
    expect_both_reject(m, "struct cycle");
  }
  {
    Module m;
    m.structs.push_back({"S", 6, 4, {{"x", Type::i32(), 0}}, "", ""});
    expect_both_reject(m, "struct size not multiple of align");
  }
  {
    Module m;
    m.structs.push_back({"S", 4, 4, {{"x", Type::i64(), 0}}, "", ""});
    expect_both_reject(m, "struct field past size");
  }
  {
    Module m;
    FunctionBuilder b("bad_eq", Type::bool_());
    b.param("a", Type::i32());
    b.at(b.block("entry"));
    Reg r = b.reg("r", Type::bool_());
    b.const_bool(r, true);
    b.ret(r);
    m.functions.push_back(b.finish());
    m.structs.push_back({"S", 4, 4, {{"x", Type::i32(), 0}}, "bad_eq", ""});
    expect_both_reject(m, "struct bad equals signature", true);
  }

  // Duplicate class, inheritance cycle, missing interface method, bad override, abstract instantiation
  {
    Module m;
    m.classes.push_back({"C", {}});
    m.classes.push_back({"C", {}});
    expect_both_reject(m, "duplicate class");
  }
  {
    Module m;
    ClassInfo a;
    a.name = "A";
    a.parent = "B";
    ClassInfo b;
    b.name = "B";
    b.parent = "A";
    m.classes.push_back(a);
    m.classes.push_back(b);
    expect_both_reject(m, "class inheritance cycle");
  }
  {
    expect_both_reject_kir(R"(
interface I
  virtual foo(): void
end
class C
  iface I
end
)",
                           "concrete class missing interface method");
  }
  {
    expect_both_reject_kir(R"(
class P
  virtual foo(): i32 = P.foo
end
class C extends P
  override P::foo[] = C.foo
end
fun P.foo(%self: ref<P>): i32
  regs %r: i32
entry:
  %r = const.i32 1
  ret %r
end
fun C.foo(%self: ref<C>): i64
  regs %r: i64
entry:
  %r = const.i64 2
  ret %r
end
)",
                           "bad override return type");
  }
  {
    expect_both_reject_kir(R"(
abstract class A
end
fun f()
  regs %a: ref<A>
entry:
  %a = new A
  ret
end
)",
                           "abstract class instantiation");
  }

  // Bad type args & bounds
  {
    expect_both_reject_kir(R"(
class Base
end
class Box<#T: ref<Base>>
end
fun f()
  regs %b: ref<Box<String>>
entry:
  ret
end
)",
                           "type arg violates bound");
  }
}

TEST(image_verifier_rejects_function_and_instr_errors) {
  // Duplicate function
  {
    FunctionBuilder b("f", Type::void_());
    b.at(b.block("entry"));
    b.ret();
    Module m;
    m.functions.push_back(b.finish());
    m.functions.push_back(m.functions[0]);
    expect_both_reject(m, "duplicate function");
  }

  // Nullability mismatch
  expect_both_reject_kir(R"(
class A
end
fun f()
  regs %a: ref<A>
entry:
  %a = const.null
  ret
end
)",
                         "const.null into non-null register");

  // Definite assignment
  expect_both_reject_kir(R"(
class A
end
fun f(): ref<A>
  regs %a: ref<A>
entry:
  ret %a
end
)",
                         "read before written");

  // Unterminated block & invalid branch target & switch duplicate / non-int
  expect_both_reject_kir(R"(
fun f(%a: i32)
entry:
  %a = add.i32 %a, 1
end
)",
                         "unterminated block");

  {
    FunctionBuilder b("f", Type::void_());
    b.at(b.block("entry"));
    b.jmp(99);
    Module m;
    m.functions.push_back(b.finish());
    expect_both_reject(m, "invalid jmp target");
  }

  expect_both_reject_kir(R"(
fun f(%a: i32)
entry:
  switch %a, default, [1 -> a, 1 -> a]
a:
  ret
default:
  ret
end
)",
                         "duplicate switch key");

  expect_both_reject_kir(R"(
fun f(%a: f64)
entry:
  switch %a, default, [1 -> default]
default:
  ret
end
)",
                         "non-int switch scrutinee");

  // Arithmetic, cmp, conv, call, virtual/iface call, field, array, byref, struct, closure, cast, global ops
  expect_both_reject_kir(R"(
fun f(%a: i64): i64
entry:
  %a = add.i32 %a, 1
  ret %a
end
)",
                         "arithmetic type mismatch");

  expect_both_reject_kir(R"(
fun f(%a: i32): i32
entry:
  %a = lt.i32 %a, 3
  ret %a
end
)",
                         "cmp into non-bool");

  expect_both_reject_kir(R"(
fun f(%a: i32): i64
  regs %w: i64
entry:
  %w = i64.to.f64 %a
  ret %w
end
)",
                         "conv operand/dst mismatch");

  expect_both_reject_kir(R"(
fun g(%x: f64): i32
  regs %r: i32
entry:
  ret %r
end
fun f(%a: i32): i32
entry:
  %a = call g(%a)
  ret %a
end
)",
                         "call arg type mismatch");

  expect_both_reject_kir(R"(
interface I
  virtual m(): void
end
fun f(%i: ref<I>)
entry:
  call.virt I::m(%i)
  ret
end
)",
                         "call.virt on interface");

  expect_both_reject_kir(R"(
class A
  field x: i64
end
fun f(%a: ref<A>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %a, A::x
  ret %r
end
)",
                         "field.load storage mismatch");

  expect_both_reject_kir(R"(
fun f(%a: ref<ImmutableArray<i32>>)
  regs %v: i32
entry:
  %v = const.i32 1
  array.store.i32 %a, 0, %v
  ret
end
)",
                         "array.store on immutable array");

  expect_both_reject_kir(R"(
struct S size 4 align 4
  field x: i32 at 0
end
fun f(%s: struct<S>)
  regs %p: byref<i32>
entry:
  %p = ref.local %s
  ret
end
)",
                         "ref.local dst mismatch");

  expect_both_reject_kir(R"(
fun body(%env: ref, %x: i32): i32
entry:
  ret %x
end
fun f()
  regs %fn: ref<fn<(i64) -> i32>>
entry:
  %fn = closure.new body()
  ret
end
)",
                         "closure.new type mismatch");

  expect_both_reject_kir(R"(
class A
end
fun f(%a: ref<A>): i32
  regs %r: i32
entry:
  %r = cast %a, ref<A>
  ret %r
end
)",
                         "cast dst mismatch");

  expect_both_reject_kir(R"(
global g: i64
fun f(): i32
  regs %r: i32
entry:
  %r = global.load.i32 g
  ret %r
end
)",
                         "global.load storage mismatch");
}
