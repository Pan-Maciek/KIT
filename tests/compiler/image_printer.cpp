// Tests for the Kit binary reader and javap-style printer
// (`compiler/image/ImageReader.k` and `compiler/image/ImagePrinter.k`):
//   1. Corrupt and truncated images fail with the C++ loader's error strings.
//   2. Decoding and printing C++ `image::save` and Kit `encodeImage` outputs
//      produce identical text across all examples, and every instruction line
//      matches `print_module(*image::load_verified(...))` (`kit fmt FILE.kimg`).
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
#include "ir/builder.h"
#include "ir/printer.h"
#include "ir/verifier.h"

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
    val res = readImage(decodeHexBytes(hex))
    val img = res.image
    if (img == null) {
        print("ERROR: " + res.error!!)
        return
    }
    print(printImage(img, ImagePrintOptions(code, verbose, summaryOnly, filter)))
}

fun encodeAndDumpSource(stdDir: String, source: String) {
    val program = Program()
    program.addModule("std", false)
    program.addModule("app", false)
    val diags = Diagnostics()
    val entries = listDirectory(stdDir)
    if (entries == null) panic("cannot list '$stdDir'")
    var stdFiles = 0
    for (i in 0 until entries.size()) {
        val e = entries[i]
        if (!e.isFile || !e.name.endsWith(".k")) continue
        val bytes = readFileBytes(stdDir + "/" + e.name)
        if (bytes == null) panic("cannot read '${e.name}'")
        addSource(bytes, e.name, 0, diags, program)
        stdFiles = stdFiles + 1
    }
    program.numStdlibFiles = stdFiles
    addSource(source.toByteArray(), "t.k", 1, diags, program)
    if (diags.hasErrors() || !checkProgram(program, diags) || diags.hasErrors())
        panic(diags.formatAll())
    val encoded = encodeImage(lowerProgram(program))
    val res = readImage(encoded)
    val img = res.image
    if (img == null) {
        print("ERROR: " + res.error!!)
        return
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
              sig = Module::name_sig_params(sig, m.functions[ci.callee_index].type_params);
            else if (!ci.method.empty() && ci.callee_index < m.classes.size() &&
                     ci.slot_index < m.classes[ci.callee_index].vtable.size()) {
              uint32_t decl = m.classes[ci.callee_index].vtable[ci.slot_index].decl_class;
              if (decl < m.classes.size()) sig = Module::name_sig_params(sig, m.classes[decl].type_params);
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

Module hello_module() {
  Module m;
  m.modules.push_back(ModuleDef{"hello", "1.0.0", {}, false});
  GlobalInfo g;
  g.name = "g_count";
  g.type = Type::i32();
  m.globals.push_back(std::move(g));
  ClassInfo box;
  box.name = "Box";
  box.fields.push_back(FieldInfo{"v", Type::i32(), false, {}});
  m.classes.push_back(std::move(box));

  FunctionBuilder add_fb("addOne", Type::i32());
  Reg ax = add_fb.param("x", Type::i32());
  BlockId ae = add_fb.block("entry");
  add_fb.at(ae);
  add_fb.binary_imm(Op::Add, ax, ax, 1, TypeKind::I32);
  add_fb.ret(ax);
  m.functions.push_back(add_fb.finish());

  FunctionBuilder main_fb("main", Type::i32());
  Reg b = main_fb.reg("b", Type::ref_class("Box"));
  Reg n = main_fb.reg("n", Type::i32());
  Reg s = main_fb.reg("s", Type::ref_string());
  BlockId me = main_fb.block("entry");
  main_fb.at(me);
  main_fb.new_object(b, "Box");
  main_fb.const_i32(n, 41);
  main_fb.call(n, "addOne", {n});
  main_fb.field_store(Op::FieldStore, b, "Box", "v", n, TypeKind::I32);
  main_fb.const_str(s, "hello");
  main_fb.effect(Op::Print, n, TypeKind::I32);
  main_fb.ret(n);
  Function f_main = main_fb.finish();
  f_main.calls[0].sig = "[i32]";
  m.functions.push_back(std::move(f_main));

  REQUIRE(m.link().has_value());
  REQUIRE(verify(m).empty());
  return m;
}

}  // namespace

TEST(image_reader_rejects_corrupt_and_truncated) {
  std::vector<uint8_t> valid = image::save(hello_module());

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
    auto r = compile(src, p.string());
    REQUIRE(r.ok());
    const Module& m = *r.module;
    const std::vector<uint8_t> bytes = image::save(m);
    const std::string javap = run_dump(bytes);
    if (javap.starts_with("ERROR:")) std::println(stderr, "  {}: {}", p.filename().string(), javap);
    REQUIRE(!javap.starts_with("ERROR:"));

    // Cross-check instruction lines against `print_instr` on `image::load_verified`.
    auto loaded = image::load_verified(bytes);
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

    // Also compare Kit-encoded vs C++-encoded printer output on whole-program kimg.
    auto kimg = compile_kimg(std::array{SourceFile{"t.k", src}});
    REQUIRE(kimg.has_value());
    auto whole = image::load_verified(*kimg);
    REQUIRE(whole.has_value());
    const std::string cpp_dump = run_dump(image::save(*whole));
    const std::string kit_dump = run_kit_encode_and_dump(src);
    CHECK_EQ(kit_dump, cpp_dump);
  }
}

TEST(image_printer_flags_and_golden) {
  const std::vector<uint8_t> bytes = image::save(hello_module());

  // Full default output matches golden expectation.
  const std::string full = run_dump(bytes);
  const std::string expected = image_test::read_source("tests/expected/javap_hello.out");
  CHECK_EQ(full, expected);

  // `-s` prints summary only.
  const std::string summary = run_dump(bytes, false, false, true);
  CHECK(contains(summary, "header: version 23, flags 0 (program)"));
  CHECK(contains(summary, "sections (8):"));
  CHECK(summary.find("Strings (") == std::string::npos);
  CHECK(summary.find("fun main(") == std::string::npos);

  // `-c` with `NAME` filter prints only matching function's header and code.
  const std::string filtered = run_dump(bytes, true, false, false, "addOne");
  CHECK(contains(filtered, "fun addOne(%x: i32): i32"));
  CHECK(contains(filtered, "0: %x = add.i32 %x, 1"));
  CHECK(filtered.find("fun main(") == std::string::npos);
  CHECK(filtered.find("Strings (") == std::string::npos);
}
