// The instruction stream, side tables and Refs section match the native
// writer for programs compiled by kitc itself: the Kit driver runs the
// compiler in memory on the same source the C++ side passes through the
// embedded kitc, so both images come from the same lowering.
//
// Each case is a small program exercising one instruction family: constants
// (including the 64-bit pool), arithmetic and conversions, arrays and stores,
// control flow and switch, fields and virtual/interface calls, generics and
// closures, globals and structs, type tests and strings.
#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"

using namespace image_test;

namespace {

const char* kDriver = R"(
fun imageInstrsHex(b: ImmutableArray<UByte>): String {
    val digits = "0123456789abcdef"
    val sb = StringBuilder()
    for (i in 0 until b.size) {
        val v = b[i].toInt()
        sb.append(digits.substring(v shr 4, (v shr 4) + 1))
        sb.append(digits.substring(v and 15, (v and 15) + 1))
    }
    return sb.toString()
}

// Compiles `source` with the std sources in `stdDir`, exactly as kitc does for
// a whole program, and prints the hex of the Kit-encoded image.
fun imageInstrsCase(stdDir: String, source: String) {
    val program = Program()
    program.addModule("std", false)
    program.addModule("app", false)
    val diags = Diagnostics()
    val entries = listDirectory(stdDir)
    if (entries == null) panic("image encoder test: cannot list '" + stdDir + "'")
    var stdFiles = 0
    for (i in 0 until entries.size()) {
        val e = entries[i]
        if (!e.isFile) continue
        if (!e.name.endsWith(".k")) continue
        val bytes = readFileBytes(stdDir + "/" + e.name)
        if (bytes == null) panic("image encoder test: cannot read '" + e.name + "'")
        addSource(bytes, e.name, 0, diags, program)
        stdFiles = stdFiles + 1
    }
    program.numStdlibFiles = stdFiles
    val src = source.toByteArray()
    addSource(src, "t.k", 1, diags, program)
    if (diags.hasErrors() || !checkProgram(program, diags) || diags.hasErrors())
        panic(diags.formatAll())
    println(imageInstrsHex(encodeImage(lowerProgram(program))))
}
)";

// The compiler plus the driver, compiled once and shared by the tests.
const Module& driver_module() {
  static std::unique_ptr<Module> module = []() -> std::unique_ptr<Module> {
    std::vector<SourceFile> files = compiler_sources();
    files.push_back({"image_instrs_test.k", kDriver});
    auto r = compile_files(std::move(files));
    if (!r.ok()) {
      std::println(stderr, "  {}", r.error_text);
      return nullptr;
    }
    return std::make_unique<Module>(std::move(*r.module));
  }();
  REQUIRE(module != nullptr);
  return *module;
}

// Compiles `source` in the Kit compiler inside the test VM and returns the hex
// of the image it encodes.
std::string kit_image_hex(const std::string& source) {
  // Like kitc's own VM (src/cli/compile.cpp): the in-memory compiler is a big
  // workload, and collecting at every allocation is quadratic in it.
  HeapOptions heap;
  heap.initial_size = std::size_t{64} << 20;
  heap.stress_from_env = false;
  Vm vm(driver_module(), heap);
  HandleScope scope(vm.heap());
  const std::string std_dir = std::string(KIT_SOURCE_DIR) + "/std";
  Handle<StringObject> dir(vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), std_dir));
  Handle<StringObject> src(vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), source));
  REQUIRE(dir.get() != nullptr);
  REQUIRE(src.get() != nullptr);
  std::vector<Value> args{Value{Type::ref_string(), reinterpret_cast<uint64_t>(dir.get())},
                          Value{Type::ref_string(), reinterpret_cast<uint64_t>(src.get())}};
  std::string out;
  vm.capture_output = &out;
  auto v = vm.call("imageInstrsCase", args);
  if (!v) std::println(stderr, "  runtime error: {}", v.error());
  REQUIRE(v.has_value());
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

void check_case(std::string_view source) {
  // The same whole-program lowering the Kit driver runs, but through the
  // embedded kitc and parsed back from its `.kir` text: no `--external std`
  // here, so both sides hold the unlinked program the printer wrote.
  std::vector<SourceFile> files{{"t.k", std::string(source)}};
  auto ir = compile_module_ir(files, {}, "");
  if (!ir) std::println(stderr, "  {}", ir.error());
  REQUIRE(ir.has_value());
  auto parsed = parse_module(*ir, "t.k");
  if (!parsed) std::println(stderr, "  {}", parsed.error());
  REQUIRE(parsed.has_value());
  check_same_bytes(kit_image_hex(std::string(source)), image::save(*parsed), "instructions");
}

}  // namespace

TEST(image_instrs_constants_and_arithmetic) {
  check_case(R"(
    fun main(): Int {
      var x = 7
      val y = x * 3 + 1
      if (y > 20) x = y - 2
      val big = 8589934592L
      val d = 2.5
      val u = 4294967295u
      val shifted = (u shr 3).toLong()
      return x + (big + 3L).toInt() + d.toInt() + shifted.toInt()
    }
  )");
}

TEST(image_instrs_constants_64_bit_pool) {
  check_case(R"(
    fun scale(x: Long): Long = x * 8589934592L + 7L
    fun half(d: Double): Double = d * 2.5 - 0.1
    fun main(): Long = scale(3L) + half(2.0).toLong()
  )");
}

TEST(image_instrs_arrays_loops_and_switch) {
  check_case(R"(
    fun pick(a: Array<Int>): Int {
      when (a[0]) {
        1 -> return 10
        2 -> return 20
        -1 -> return 30
        else -> return 0
      }
    }
    fun main(): Int {
      val a = arrayOf(1, 2, 3)
      a[1] = a[0] + a[2]
      var sum = 0
      for (i in 0 until a.size) sum += a[i]
      return sum + pick(a)
    }
  )");
}

TEST(image_instrs_fields_virtual_and_interface_calls) {
  check_case(R"(
    interface Shape { fun area(): Int }
    open class Base(val n: Int) {
      open fun twice(): Int = n * 2
    }
    class Box(val s: Int) : Base(s), Shape {
      override fun twice(): Int = s * 3
      override fun area(): Int = s * s
    }
    fun describe(s: Shape): Int = s.area()
    fun main(): Int {
      val b: Base = Box(4)
      val s: Shape = Box(5)
      return b.twice() + describe(s)
    }
  )");
}

TEST(image_instrs_generics_and_closures) {
  check_case(R"(
    class Cell<T>(var v: T)
    fun <T> same(a: T, b: T): Boolean = a == b
    fun main(): Int {
      val cell = Cell(5)
      val add = { x: Int -> x + cell.v }
      val f: (Int) -> Int = add
      return if (same(cell.v, 5)) f(2) else 0
    }
  )");
}

TEST(image_instrs_globals_and_structs) {
  check_case(R"(
    struct Point(val x: Int, val y: Int)
    @StructLayout(LayoutKind.Explicit)
    struct Header(
      @FieldOffset(0) var tag: UByte,
      @FieldOffset(4) var id: UInt,
    )
    var counter = 0
    var total = 0L
    var ratio = 1.5
    fun bump(): Int {
      counter += 1
      total += 8589934592L
      ratio *= 2.0
      return counter
    }
    fun dist(p: Point): Int = p.x * p.x + p.y * p.y
    fun points(): Int {
      val a = arrayOf(Point(1, 2), Point(3, 4))
      a[0] = Point(a[1].x, 0)
      var r = 0
      for (i in 0 until a.size) r += a[i].x
      return r
    }
    fun headers(bytes: Array<UByte>, other: Array<UByte>): Int {
      bytes.asRef<Header>(0).id = 7u
      ref var h = bytes.asRef<Header>(0)
      h = other.asRef<Header>(0)
      return h.id.toInt() + bytes.asRef<Header>(0).tag.toInt()
    }
    fun main(): Int {
      val p = Point(1, 2)
      val a = Array<UByte>(8)
      val b = Array<UByte>(8)
      return bump() + dist(p) + points() + headers(a, b) + (total shr 32).toInt() + ratio.toInt()
    }
  )");
}

TEST(image_instrs_enum_when_and_trap) {
  check_case(R"(
    enum class Color { Red, Green }
    fun score(c: Color): Int = when (c) {
      Color.Red -> 1
      Color.Green -> 2
    }
    fun main(): Int = score(Color.Green)
  )");
}

TEST(image_instrs_type_tests_and_strings) {
  check_case(R"(
    open class A
    class B : A()
    fun kind(a: A): Int = if (a is B) 1 else 2
    fun main(): Int {
      val s = "hi \"there\" \u00e9\n"
      println(s)
      val n = s.length + s.hashCode().toInt()
      return kind(B()) + n
    }
  )");
}

TEST(image_instrs_nulls_and_traps) {
  check_case(R"(
    fun maybe(x: Int): String? = if (x > 0) "yes" else null
    fun main(): Int {
      val a: String? = null
      val b: String? = maybe(3)
      val c = a ?: "fallback"
      return b!!.length + c.length
    }
  )");
}

TEST(image_instrs_unsigned_and_narrow) {
  check_case(R"(
    fun main(): Int {
      val u = 4294967295u
      val l = 18446744073709551615uL
      val b = 200.toUByte()
      val s = u.toLong() + l.toLong()
      return (s and 7L).toInt() + b.toInt()
    }
  )");
}

TEST(image_instrs_examples) {
  // The example programs exercise the same families on larger code: recursion,
  // classes, arrays, strings and closures through the standard library.
  std::vector<std::string> names;
  for (const auto& entry : std::filesystem::directory_iterator(KIT_EXAMPLES_DIR))
    if (entry.path().extension() == ".k") names.push_back(entry.path().filename().string());
  std::ranges::sort(names);
  REQUIRE(!names.empty());
  for (const std::string& name : names) check_case(read_source("examples/" + name));
}
