// Tests for the Kit binary reader and javap-style printer
// (`compiler/image/ImageReader.k` and `compiler/image/ImagePrinter.k`):
//   1. Corrupt and truncated images fail with the C++ loader's error strings.
//   2. Decoding and printing C++ `image::save` and Kit `encodeImage` outputs
//      produce identical text across all examples, and every instruction line
//      matches `print_module(*image::load(...))` (`kit ir inspect FILE.kimg`).
//   3. Golden output and `-s`/`-v`/`-c`/`NAME` flag filtering on a small program.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "support/compile_helper.h"
#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"
#include "ir/link.h"
#include "ir/printer.h"

namespace fs = std::filesystem;

namespace {

const char* kDriver = R"(
fun decodeHexBytes(hex: String): ImmutableArray<UByte> {
    val n = hex.length / 2
    val out = Array<UByte>(n)
    for (i in 0 until n) {
        val hi = hexVal(hex.byteAt(i * 2).toInt())
        val lo = hexVal(hex.byteAt(i * 2 + 1).toInt())
        out[i] = ((hi shl 4) or lo).toUByte()
    }
    return out.unsafeFreeze()
}

private fun hexVal(c: Int): Int {
    if (c >= 48 && c <= 57) return c - 48
    if (c >= 97 && c <= 102) return c - 87
    if (c >= 65 && c <= 70) return c - 55
    return 0
}

fun dumpImageFromHex(hex: String, code: Boolean, verbose: Boolean, summaryOnly: Boolean, filter: String) {
    val img = try readImage(decodeHexBytes(hex)) catch {
        else -> {
            print("ERROR: " + ex.message)
            return
        }
    }
    print(printImage(img, ImagePrintOptions(code, verbose, summaryOnly, filter)))
}

fun encodeAndDumpSource(stdDir: String, source: String) {
    val program = Program()
    program.addModule("std", false)
    program.addModule("app", false)
    val diags = Diagnostics()
    val entries = try listDirectory(stdDir) catch { else -> panic("cannot list '$stdDir'") }
    var stdFiles = 0
    for (i in 0 until entries.size()) {
        val e = entries[i]
        if (!e.isFile || !e.name.endsWith(".k")) continue
        val bytes = try readFileBytes(stdDir + "/" + e.name) catch { else -> panic("cannot read '${e.name}'") }
        addSource(bytes, e.name, 0, diags, program)
        stdFiles = stdFiles + 1
    }
    program.numStdlibFiles = stdFiles
    addSource(source.toByteArray(), "t.k", 1, diags, program)
    if (diags.hasErrors() || !checkProgram(program, diags) || diags.hasErrors())
        panic(diags.formatAll())
    val encoded = encodeImage(lowerProgram(program))
    val img = try readImage(encoded) catch {
        else -> {
            print("ERROR: " + ex.message)
            return
        }
    }
    print(printImage(img, defaultImagePrintOptions()))
}
)";

const Module& driver_module() {
  static std::unique_ptr<Module> module = []() -> std::unique_ptr<Module> {
    std::vector<SourceFile> files = image_test::compiler_sources();
    files.push_back({"image_printer_test.k", kDriver});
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

std::string to_hex(std::span<const uint8_t> bytes) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (uint8_t b : bytes) {
    out.push_back(kDigits[(b >> 4) & 0xF]);
    out.push_back(kDigits[b & 0xF]);
  }
  return out;
}

std::string run_dump(std::span<const uint8_t> bytes, bool code = true, bool verbose = true, bool summary_only = false,
                       std::string_view filter = "") {
  HeapOptions heap;
  heap.initial_size = std::size_t{64} << 20;
  heap.stress_from_env = false;
  Vm vm(driver_module(), heap);
  HandleScope scope(vm.heap());
  Handle<StringObject> hex(vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), to_hex(bytes)));
  Handle<StringObject> flt(vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), filter));
  REQUIRE(hex.get() != nullptr && flt.get() != nullptr);
  std::vector<Value> args{Value{Type::ref_string(), reinterpret_cast<uint64_t>(hex.get())},
                          Value::of_bool(code),
                          Value::of_bool(verbose),
                          Value::of_bool(summary_only),
                          Value{Type::ref_string(), reinterpret_cast<uint64_t>(flt.get())}};
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call("dumpImageFromHex", args);
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  return out;
}

std::string run_kit_encode_and_dump(const std::string& source) {
  HeapOptions heap;
  heap.initial_size = std::size_t{64} << 20;
  heap.stress_from_env = false;
  Vm vm(driver_module(), heap);
  HandleScope scope(vm.heap());
  const std::string std_dir = std::string(KIT_SOURCE_DIR) + "/std";
  Handle<StringObject> dir(vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), std_dir));
  Handle<StringObject> src(vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), source));
  REQUIRE(dir.get() != nullptr && src.get() != nullptr);
  std::vector<Value> args{Value{Type::ref_string(), reinterpret_cast<uint64_t>(dir.get())},
                          Value{Type::ref_string(), reinterpret_cast<uint64_t>(src.get())}};
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call("encodeAndDumpSource", args);
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  return out;
}

// Extracts every instruction line from `Module` using `print_instr` (naming
// call signatures with parameter names like `printImage` does).
std::vector<std::string> module_instr_lines(const Module& m) {
  auto type_args_text = [](const std::vector<Type>& args) {
    if (args.empty()) return std::string{};
    std::string s = "<";
    for (std::size_t i = 0; i < args.size(); ++i) {
      if (i) s += ", ";
      s += element_spelling(args[i]);
    }
    return s + ">";
  };
  std::vector<std::string> out;
  for (const Function& fn : m.functions) {
    if (fn.is_extern) continue;
    for (const Block& b : fn.blocks) {
      for (const Instr& in : b.instrs) {
        const OpInfo& info = op_info(in);
        if ((info.shape == Shape::Call || info.shape == Shape::ClosureNew) && in.imm >= 0 &&
            static_cast<std::size_t>(in.imm) < fn.calls.size()) {
          const CallInfo& ci = fn.calls[static_cast<std::size_t>(in.imm)];
          std::string sig = ci.sig;
          if (!sig.empty() && ci.callee_index != kUnresolved) {
            if (ci.method.empty() && ci.callee_index < m.functions.size())
              sig = name_sig_params(sig, m.functions[ci.callee_index].type_params);
            else if (!ci.method.empty() && ci.callee_index < m.classes.size() &&
                     ci.slot_index < m.classes[ci.callee_index].vtable.size()) {
              uint32_t decl = m.classes[ci.callee_index].vtable[ci.slot_index].decl_class;
              if (decl < m.classes.size()) sig = name_sig_params(sig, m.classes[decl].type_params);
            }
          }
          std::string line;
          if (in.dst != kNoReg) line += "%" + fn.regs[in.dst].name + " = ";
          line += std::string(info.name) + " " + ci.callee + type_args_text(ci.type_args) +
                  (ci.method.empty() ? "" : "::" + ci.method) + sig + "(";
          for (std::size_t i = 0; i < ci.args.size(); ++i) {
            if (i) line += ", ";
            line += "%" + fn.regs[ci.args[i]].name;
          }
          line += ")";
          out.push_back(std::move(line));
        } else {
          out.push_back(print_instr(fn, in));
        }
      }
    }
  }
  return out;
}

// Extracts every instruction line from `printImage(...)` (`    <idx>: <instr>`).
std::vector<std::string> javap_instr_lines(const std::string& dump) {
  std::vector<std::string> out;
  std::istringstream in(dump);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.starts_with("    ")) continue;
    auto colon = line.find(": ", 4);
    if (colon == std::string::npos) continue;
    bool all_digits = colon > 4;
    for (std::size_t i = 4; i < colon; ++i) {
      if (line[i] < '0' || line[i] > '9') all_digits = false;
    }
    if (all_digits) out.push_back(line.substr(colon + 2));
  }
  return out;
}

}  // namespace

TEST(image_reader_rejects_corrupt_and_truncated) {
  auto kimg = compile_kimg(std::array{SourceFile{"t.k", "fun main(): Int = 0\n"}});
  REQUIRE(kimg.has_value());
  const std::vector<uint8_t>& valid = *kimg;

  // Truncated header.
  CHECK_EQ(run_dump(std::span(valid).first(10)), "ERROR: corrupt image: truncated header");

  // Bad magic.
  {
    std::vector<uint8_t> b = valid;
    b[0] = 'X';
    CHECK_EQ(run_dump(b), "ERROR: not a kit image (bad magic)");
  }

  // Unsupported version.
  {
    std::vector<uint8_t> b = valid;
    b[8] = 99;
    CHECK(contains(run_dump(b), "ERROR: unsupported image format version"));
  }

  // Bad checksum.
  {
    std::vector<uint8_t> b = valid;
    b.back() ^= 1u;
    CHECK_EQ(run_dump(b), "ERROR: corrupt image: checksum mismatch");
  }

  // Unknown header flags (with recomputed checksum).
  {
    std::vector<uint8_t> b = valid;
    b[12] = 2;
    std::memset(b.data() + image::kChecksumOffset, 0, 8);
    uint64_t h = image::fnv1a64(b);
    for (int i = 0; i < 8; ++i) b[image::kChecksumOffset + static_cast<std::size_t>(i)] = static_cast<uint8_t>(h >> (8 * i));
    CHECK_EQ(run_dump(b), "ERROR: corrupt image: unknown header flags");
  }
}

TEST(image_printer_roundtrip_and_fmt_instruction_parity) {
  std::vector<fs::path> paths;
  for (const auto& entry : fs::directory_iterator(KIT_EXAMPLES_DIR)) {
    const fs::path& p = entry.path();
    if (p.extension() == ".k") paths.push_back(p);
  }
  std::ranges::sort(paths);
  REQUIRE(!paths.empty());

  for (const fs::path& p : paths) {
    const std::string src = image_test::read_source("examples/" + p.filename().string());
    auto kimg = compile_kimg(std::array{SourceFile{"t.k", src}});
    REQUIRE(kimg.has_value());
    const std::string javap = run_dump(*kimg);
    if (javap.starts_with("ERROR:")) std::println(stderr, "  {}: {}", p.filename().string(), javap);
    REQUIRE(!javap.starts_with("ERROR:"));

    // Cross-check instruction lines against `print_instr` on `image::load`.
    auto loaded = image::load(*kimg);
    REQUIRE(loaded.has_value());
    const std::vector<std::string> expected_instrs = module_instr_lines(*loaded);
    const std::vector<std::string> got_instrs = javap_instr_lines(javap);
    if (got_instrs != expected_instrs) {
      std::println(stderr, "  {}: instr count got {}, expected {}", p.filename().string(), got_instrs.size(),
                   expected_instrs.size());
      const std::size_t n = std::min(got_instrs.size(), expected_instrs.size());
      for (std::size_t i = 0; i < n; ++i) {
        if (got_instrs[i] != expected_instrs[i]) {
          std::println(stderr, "  first diff at instr #{}:\n    got:      {}\n    expected: {}", i, got_instrs[i],
                       expected_instrs[i]);
          break;
        }
      }
    }
    CHECK(got_instrs == expected_instrs);

    // Also compare direct `encodeImage(lowerProgram(...))` printer output.
    const std::string kit_dump = run_kit_encode_and_dump(src);
    CHECK_EQ(kit_dump, javap);
  }
}

// An inline array field prints after its `readonly` flag; the instructions that reach it print as written.
TEST(image_printer_inline_array_field) {
  auto kimg = compile_kimg(std::array{SourceFile{"t.k",
                                                 "class Buf(n: Int) {\n"
                                                 "  private inline val data = Array<Int>(n)\n"
                                                 "  fun first(): Int = data[0] + data.size\n"
                                                 "}\n"
                                                 "fun main(): Int = Buf(3).first()\n"}});
  REQUIRE(kimg.has_value());
  const std::string full = run_dump(*kimg);
  CHECK(contains(full, "data: ref<Array<i32>> readonly inline"));
  CHECK(contains(full, "new.inline"));
  CHECK(contains(full, "field.array.load.i32"));
  CHECK(contains(full, "field.array.len"));
  CHECK_EQ(run_kit_encode_and_dump("class Buf(n: Int) {\n"
                                   "  private inline val data = Array<Int>(n)\n"
                                   "  fun first(): Int = data[0] + data.size\n"
                                   "}\n"
                                   "fun main(): Int = Buf(3).first()\n"),
           full);
}

TEST(image_printer_flags_and_golden) {
  auto kimg = compile_kimg(std::array{SourceFile{"t.k",
                                                 "class Box(var v: Int)\n"
                                                 "var g_count: Int = 0\n"
                                                 "fun addOne(x: Int): Int = x + 1\n"
                                                 "fun main(): Int {\n"
                                                 "  val b = Box(0)\n"
                                                 "  var n = addOne(41)\n"
                                                 "  b.v = n\n"
                                                 "  val s = \"hello\"\n"
                                                 "  println(n)\n"
                                                 "  return n\n"
                                                 "}\n"}});
  REQUIRE(kimg.has_value());
  const std::vector<uint8_t>& bytes = *kimg;

  // Full default output includes header, sections, classes, globals, and functions.
  const std::string full = run_dump(bytes);
  CHECK(contains(full, "header: version 29, flags 0 (program)"));
  CHECK(contains(full, "sections (8):"));
  CHECK(contains(full, "class Box"));
  CHECK(contains(full, "fun addOne("));
  CHECK(contains(full, "fun main("));

  // `-s` prints summary only.
  const std::string summary = run_dump(bytes, false, false, true);
  CHECK(contains(summary, "header: version 29, flags 0 (program)"));
  CHECK(contains(summary, "sections (8):"));
  CHECK(summary.find("Strings (") == std::string::npos);
  CHECK(summary.find("fun main(") == std::string::npos);

  // `-c` with `NAME` filter prints only matching function's header and code.
  const std::string filtered = run_dump(bytes, true, false, false, "addOne");
  CHECK(contains(filtered, "fun addOne("));
  CHECK(contains(filtered, "add.i32"));
  CHECK(filtered.find("fun main(") == std::string::npos);
  CHECK(filtered.find("Strings (") == std::string::npos);
}
