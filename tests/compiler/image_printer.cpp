// Tests for the Kit binary reader and javap-style printer
// (`compiler/image/ImageReader.kit` and `compiler/image/ImagePrinter.kit`):
//   1. Corrupt and truncated images fail with the C++ loader's error strings.
//   2. Decoding and printing C++ `image::save` and Kit `encodeImage` outputs
//      produce identical text across all examples, and every instruction line
//      matches `print_instr` (`kit ir inspect FILE.kimg`).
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

const char* kDriver = R"(import kit.collection.*; import kit.core.*; import kit.io.*;
fun imageHex(b: ImmutableArray<UByte>): String {
    val digits = "0123456789abcdef"
    val sb = StringBuilder()
    for (i in 0..<b.size) {
        val v = b[i].toInt()
        sb.append(digits.substring(v shr 4, (v shr 4) + 1))
        sb.append(digits.substring(v and 15, (v and 15) + 1))
    }
    return sb.toString()
}

fun decodeHexBytes(hex: String): ImmutableArray<UByte> {
    val n = hex.length / 2
    val out = Array<UByte>(n)
    for (i in 0..<n) {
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
    for (path in testStdPaths(stdDir)) {
        val bytes = try readFileBytes(path) catch { else -> panic("cannot read $path") }
        addSource(bytes, path, 0, diags, program)
        program.numStdlibFiles++
    }
    addSource(source.toByteArray(), "t.kit", 1, diags, program)
    if (diags.hasErrors() || !checkProgram(program, diags) || diags.hasErrors())
        panic(diags.formatAll())
    val linked = try! readImage(encodeImage(lowerProgram(program)))
    val errors = verifyAndSummarize(linked)
    if (!errors.isEmpty()) panic(errors[0])
    val encoded = encodeImage(linked)
    val img = try readImage(encoded) catch {
        else -> {
            print("ERROR: " + ex.message)
            return
        }
    }
    print(printImage(img, ImagePrintOptions(true, true, false, "")))
}

private fun constTestModule(): IrModule {
    val m = IrModule()
    val f = IrFunction("consts", IrTypes.parse("void"), BindingKind.None)
    m.functions.add(f)
    val names = arrayOf("i", "l", "d", "b", "n", "z", "o", "s", "p")
    val types = arrayOf(
        "i32", "i64", "f64", "bool", "ref<String?>", "i32", "i32?", "ref<String>", "ref<String>"
    )
    for (k in 0..<names.size) f.locals.add(IrReg(names[k], IrTypes.parse(types[k])))
    val body = IrBlock("entry")
    f.blocks.add(body)
    body.add(IrConst("i", irOpInfo("const.i32"), IrIntImm(-7)))
    body.add(IrConst("l", irOpInfo("const.i64"), IrIntImm(8589934592L)))
    body.add(IrConst("d", irOpInfo("const.f64"), IrF64Imm(2.5)))
    body.add(IrConst("b", irOpInfo("const.bool"), IrBoolImm(true)))
    body.add(IrNullary("n", irOpInfo("const.null")))
    body.add(IrNullary("z", irOpInfo("default")))
    body.add(IrNullary("o", irOpInfo("opt.none")))
    body.add(IrConst("s", irOpInfo("const.str"), IrStrImm("hi\n")))
    body.add(IrNullary("p", irOpInfo("default")))
    body.add(IrRet(null))
    m.entry = IrDeclTarget(IrQualName.simple("consts"), IrSignature(ArrayList<IrType>()))
    return m
}

fun constImageHex() {
    val encoded = encodeImage(constTestModule())
    val img = try! readImage(encoded)
    val again = encodeImage(img)
    if (imageHex(encoded) != imageHex(again)) panic("const image round trip changed bytes")
    print(imageHex(again))
}

private fun encodeConstFailure(op: String, nullary: Boolean): String {
    val m = IrModule()
    val f = IrFunction("f", IrTypes.parse("void"), BindingKind.None)
    m.functions.add(f)
    val body = IrBlock("entry")
    f.blocks.add(body)
    if (nullary) {
        f.locals.add(IrReg("x", IrTypes.parse("i32")))
        body.add(IrNullary("x", irOpInfo(op)))
    } else {
        f.locals.add(IrReg("x", IrTypes.parse("ref<String?>")))
        body.add(IrConst("x", irOpInfo(op), IrIntImm(0)))
    }
    body.add(IrRet(null))
    try { encodeImage(m) } catch (e: PanicException) { return e.message }
    return "NO PANIC for $op"
}

fun badConstEncodingMessages() {
    val out = ArrayList<String>()
    out.add(encodeConstFailure("const.i32", true))
    out.add(encodeConstFailure("const.null", false))
    out.add(encodeConstFailure("default", false))
    out.add(encodeConstFailure("opt.none", false))
    print(joinToString(out, "|"))
}

fun registerLimitProbe() {
    val m = IrModule()
    val f = IrFunction("f", IrTypes.parse("void"), BindingKind.None)
    m.functions.add(f)
    for (i in 0..<65535) f.locals.add(IrReg("r$i", IrTypes.parse("i32")))
    val body = IrBlock("entry")
    f.blocks.add(body)
    body.add(IrRet(null))
    val img = try! readImage(encodeImage(m))
    val ok = if (img.functions[0].regs.size() == 65535) "ok" else "wrong count"
    val over = IrModule()
    val g = IrFunction("g", IrTypes.parse("void"), BindingKind.None)
    over.functions.add(g)
    for (i in 0..<65536) g.locals.add(IrReg("r$i", IrTypes.parse("i32")))
    val gb = IrBlock("entry")
    g.blocks.add(gb)
    gb.add(IrRet(null))
    val msg = try { encodeImage(over); "NO PANIC" } catch (e: PanicException) { e.message }
    print(ok + "|" + msg)
}
)";

Vm& driver_vm() {
  static image_test::DriverVm state({{"image_printer_test.kit", kDriver}});
  return *state.vm;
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
  Vm& vm = driver_vm();
  vm.clear_exit_code();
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
  std::expected<Value, std::string> r;
  {
    image_test::OutputCaptureGuard capture(vm, &out);
    r = vm.call("dumpImageFromHex", args);
  }
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  vm.clear_exit_code();
  return out;
}

std::string run_kit_encode_and_dump(const std::string& source) {
  Vm& vm = driver_vm();
  vm.clear_exit_code();
  HandleScope scope(vm.heap());
  const std::string std_dir = std::string(KIT_SOURCE_DIR) + "/std/kit";
  Handle<StringObject> dir(vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), std_dir));
  Handle<StringObject> src(vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), source));
  REQUIRE(dir.get() != nullptr && src.get() != nullptr);
  std::vector<Value> args{Value{Type::ref_string(), reinterpret_cast<uint64_t>(dir.get())},
                          Value{Type::ref_string(), reinterpret_cast<uint64_t>(src.get())}};
  std::string out;
  std::expected<Value, std::string> r;
  {
    image_test::OutputCaptureGuard capture(vm, &out);
    r = vm.call("encodeAndDumpSource", args);
  }
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  vm.clear_exit_code();
  return out;
}

std::string capture_driver_output(const char* fn) {
  Vm& vm = driver_vm();
  vm.clear_exit_code();
  std::string out;
  std::expected<Value, std::string> r;
  {
    image_test::OutputCaptureGuard capture(vm, &out);
    r = vm.call(fn, {});
  }
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  vm.clear_exit_code();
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
    if (fn.is_extern()) continue;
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
          line += std::string(info.name) + " " + ci.callee + name_sig_params(type_args_text(ci.type_args), fn.type_params) +
                  (ci.method.empty() ? "" : "::" + ci.method) + sig + "(";
          for (std::size_t i = 0; i < ci.args.size(); ++i) {
            if (i) line += ", ";
            line += "%" + fn.regs[ci.args[i]].name;
          }
          line += ")";
          line += error_edges_text(fn, in);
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
    if (!all_digits) continue;
    std::string text = line.substr(colon + 2);
    // Drop the source position; a line ending in a string literal has none.
    if (auto at = text.rfind("  ; "); at != std::string::npos && !text.ends_with('"')) text.erase(at);
    out.push_back(std::move(text));
  }
  return out;
}

}  // namespace

TEST(image_reader_rejects_corrupt_and_truncated) {
  if (image_test::gc_stress_env()) return;
  auto kimg = compile_kimg(std::array{SourceFile{"t.kit", "fun main(): Int = 0\n"}});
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

  // Reject both the reserved stable version and previously supported formats.
  for (uint8_t version : {0, 1, 23, 31}) {
    std::vector<uint8_t> b = valid;
    b[8] = version;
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
  if (image_test::gc_stress_env()) return;
  std::vector<fs::path> paths;
  for (const auto& entry : fs::directory_iterator(KIT_EXAMPLES_DIR)) {
    const fs::path& p = entry.path();
    if (p.extension() == ".kit") paths.push_back(p);
  }
  std::ranges::sort(paths);
  REQUIRE(!paths.empty());

  for (const fs::path& p : paths) {
    const std::string src = image_test::read_source("examples/" + p.filename().string());
    auto kimg = compile_kimg(std::array{SourceFile{"t.kit", src}});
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

// Every Shape.Const form, including the no-immediate ones and const.str,
// round-trips through the Kit encoder/reader/writer and prints like C++;
// mismatched IrNullary/IrConst shapes are rejected at encoding.
TEST(image_printer_const_roundtrip_and_reject_mismatch) {
  if (image_test::gc_stress_env()) return;
  const std::vector<uint8_t> bytes = image_test::from_hex(capture_driver_output("constImageHex"));
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  const std::string javap = run_dump(bytes);
  if (javap.starts_with("ERROR:")) std::println(stderr, "  {}", javap);
  REQUIRE(!javap.starts_with("ERROR:"));
  const std::vector<std::string> expected_instrs = module_instr_lines(*loaded);
  const std::vector<std::string> got_instrs = javap_instr_lines(javap);
  CHECK(got_instrs == expected_instrs);
  auto has_line = [&](const std::string& line) {
    return std::ranges::find(got_instrs, line) != got_instrs.end();
  };
  CHECK(has_line("%i = const.i32 -7"));
  CHECK(has_line("%l = const.i64 8589934592"));
  CHECK(has_line("%d = const.f64 2.5"));
  CHECK(has_line("%b = const.bool true"));
  CHECK(has_line("%n = const.null"));
  CHECK(has_line("%z = default"));
  CHECK(has_line("%o = opt.none"));
  CHECK(has_line("%s = const.str \"hi\\n\""));
  CHECK(has_line("%p = default"));

  const std::string messages = capture_driver_output("badConstEncodingMessages");
  CHECK(contains(messages, "image encoder: 'const.i32' requires an immediate"));
  CHECK(contains(messages, "image encoder: 'const.null' takes no immediate"));
  CHECK(contains(messages, "image encoder: 'default' takes no immediate"));
  CHECK(contains(messages, "image encoder: 'opt.none' takes no immediate"));
}

TEST(image_register_limit_boundary) {
  if (image_test::gc_stress_env()) return;
  CHECK_EQ(capture_driver_output("registerLimitProbe"),
           "ok|image encoder: function 'g' has too many registers");
}

// The disassembly marks where the source position changes, and the reader rejects a damaged position table.
TEST(image_printer_source_positions) {
  if (image_test::gc_stress_env()) return;
  auto kimg = compile_kimg(std::array{SourceFile{"t.kit", "fun main(): Int {\n  val a = 7\n  return a / 0\n}\n"}});
  REQUIRE(kimg.has_value());
  const std::string full = run_dump(*kimg);
  CHECK(contains(full, "  ; t.kit:2:11"));
  CHECK(contains(full, "  ; t.kit:3:12"));

  auto loaded = image::load(*kimg);
  REQUIRE(loaded.has_value());
  const Function* main_fn = loaded->find("main");
  REQUIRE(main_fn != nullptr && !main_fn->blocks.empty() && !main_fn->blocks[0].marks.empty());
  const SourceMark first = main_fn->blocks[0].marks[0];
  // The table's first entry: the instruction (shifted past the "file follows" bit), the line and the column.
  const std::array<uint8_t, 3> entry{static_cast<uint8_t>(first.instr * 2), static_cast<uint8_t>(first.line * 2),
                                     static_cast<uint8_t>(first.column)};
  std::vector<uint8_t> b = *kimg;
  const auto at = std::ranges::search(b, entry);
  REQUIRE(!at.empty());
  b[static_cast<std::size_t>(at.begin() - b.begin())] = 0x7e;  // instruction 63
  for (int i = 0; i < 8; ++i) b[image::kChecksumOffset + static_cast<std::size_t>(i)] = 0;
  const uint64_t h = image::fnv1a64(b);
  for (int i = 0; i < 8; ++i) b[image::kChecksumOffset + static_cast<std::size_t>(i)] = static_cast<uint8_t>(h >> (8 * i));
  CHECK(contains(run_dump(b), "source positions: instruction out of range"));
}

// An inline array field prints after its `readonly` flag; the instructions that reach it print as written.
TEST(image_printer_inline_array_field) {
  if (image_test::gc_stress_env()) return;
  auto kimg = compile_kimg(std::array{SourceFile{"t.kit",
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
  if (image_test::gc_stress_env()) return;
  auto kimg = compile_kimg(std::array{SourceFile{"t.kit",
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
  CHECK(contains(full, "header: version 37, flags 0 (program)"));
  CHECK(contains(full, "sections (10):"));
  CHECK(contains(full, "class Box"));
  CHECK(contains(full, "fun addOne("));
  CHECK(contains(full, "fun main("));

  // `-s` prints summary only.
  const std::string summary = run_dump(bytes, false, false, true);
  CHECK(contains(summary, "header: version 37, flags 0 (program)"));
  CHECK(contains(summary, "sections (10):"));
  CHECK(contains(summary, "Effects "));
  CHECK(summary.find("Strings (") == std::string::npos);
  CHECK(summary.find("fun main(") == std::string::npos);

  // `-c` with `NAME` filter prints only matching function's header and code.
  const std::string filtered = run_dump(bytes, true, false, false, "addOne");
  CHECK(contains(filtered, "fun addOne("));
  CHECK(contains(filtered, "add.i32"));
  CHECK(filtered.find("fun main(") == std::string::npos);
  CHECK(filtered.find("Strings (") == std::string::npos);
}
