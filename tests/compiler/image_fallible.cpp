// Fallible functions, `ret.err` and the `.try` calls through the image: the Kit encoder writes a
// hand-built module (no source syntax makes one yet), the C++ reader loads it and it runs, and
// `kit ir inspect` shows both edges.
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"

using namespace image_test;

namespace {

const char* kDriver = R"(import kit.collection.*;
private fun regList(names: Array<String>, types: Array<String>): ArrayList<IrReg> {
    val out = ArrayList<IrReg>()
    for (i in 0..<names.size) out.add(IrReg(names[i], IrTypes.parse(types[i])))
    return out
}

// Splits "a; b" (";" because type spellings contain commas). "" is empty.
private fun words(text: String): ArrayList<String> {
    val out = ArrayList<String>()
    var start = 0
    while (start < text.length) {
        var end = text.indexOf(";", start)
        if (end < 0) end = text.length
        var from = start
        while (from < end && text.byteAt(from).toInt() == 32) from++
        out.add(text.substring(from, end))
        start = end + 1
    }
    return out
}

private fun sigOf(types: String): IrSignature {
    val parts = ArrayList<IrType>()
    for (t in words(types)) parts.add(IrTypes.parse(t))
    return IrSignature(parts)
}

private fun argList(regs: String): ArrayList<String> = words(regs)

private fun qual(name: String): IrQualName = IrQualName(name, ArrayList<IrType>())

private fun function(m: IrModule, name: String, ret: String, fallible: Boolean): IrFunction {
    val f = IrFunction(name, IrTypes.parse(ret), BindingKind.None)
    f.fallible = fallible
    m.functions.add(f)
    return f
}

private fun block(f: IrFunction, label: String): IrBlock {
    val b = IrBlock(label)
    f.blocks.add(b)
    return b
}

private fun fallibleModule(): IrModule {
    val m = IrModule()

    val operator = IrClass("Operator", true, false, null)
    val op = IrVMethod("op", sigOf("i32").parts, IrTypes.parse("i32"), null)
    op.fallible = true
    operator.vdecls.add(op)
    m.classes.add(operator)

    val a = IrClass("A", false, false, null)
    val opImplEntry = IrIfaceImpl(qual("Operator"))
    opImplEntry.entries.add(IrIfaceEntry("op", sigOf("i32"), IrDeclTarget(qual("A.op"), sigOf("ref<A>; i32"))))
    a.ifaceImpls.add(opImplEntry)
    m.classes.add(a)

    val iface = IrClass("I", true, false, null)
    val get = IrVMethod("get", ArrayList<IrType>(), IrTypes.parse("i32"), null)
    get.fallible = true
    iface.vdecls.add(get)
    m.classes.add(iface)

    val b = IrClass("B", false, false, null)
    val impl = IrIfaceImpl(qual("I"))
    impl.entries.add(IrIfaceEntry("get", sigOf(""), IrDeclTarget(qual("B.get"), sigOf("ref<B>"))))
    b.ifaceImpls.add(impl)
    m.classes.add(b)

    val opImpl = function(m, "A.op", "i32", true)
    opImpl.params.addAll(regList(arrayOf("this", "x"), arrayOf("ref<A>", "i32")))
    block(opImpl, "entry").add(IrRet("x"))

    val getImpl = function(m, "B.get", "i32", true)
    getImpl.params.addAll(regList(arrayOf("this"), arrayOf("ref<B>")))
    block(getImpl, "entry").add(IrRetErr("this"))

    val body = function(m, "body", "i32", true)
    body.params.addAll(regList(arrayOf("env", "x"), arrayOf("ref", "i32")))
    block(body, "entry").add(IrRet("x"))

    val thrower = function(m, "thrower", "void", true)
    thrower.params.addAll(regList(arrayOf("x"), arrayOf("ref<B>")))
    block(thrower, "entry").add(IrRetErr("x"))

    val main = function(m, "main", "i32", false)
    main.locals.addAll(regList(
        arrayOf("a", "b", "one", "zero", "r", "c", "s", "f", "e"),
        arrayOf("ref<A>", "ref<B>", "i32", "i32", "i32", "i32", "i32", "ref<fn<(i32) -> !i32>>", "ref")))
    val entry = block(main, "entry")
    entry.add(IrNewOp("a", qual("A")))
    entry.add(IrNewOp("b", qual("B")))
    entry.add(IrConst("one", irOpInfo("const.i32"), IrIntImm(41)))
    entry.add(IrConst("zero", irOpInfo("const.i32"), IrIntImm(0)))
    entry.add(IrCall.tryCall("r", irOpInfo("call.iface.try"), IrMemberTarget(IrQualName.simple("Operator"), "op", sigOf("i32")), argList("a; one"), "l1", "e", "bad"))
    val l1 = block(main, "l1")
    l1.add(IrCall.tryCall("c", irOpInfo("call.iface.try"), IrMemberTarget(IrQualName.simple("I"), "get", sigOf("")), argList("b"), "bad", "e", "l2"))
    val l2 = block(main, "l2")
    l2.add(IrCall("f", irOpInfo("closure.new"), IrDeclTarget(qual("body"), sigOf("ref; i32")), argList("")))
    l2.add(IrCall.tryCall("s", irOpInfo("closure.call.try"), IrRegTarget("f"), argList("r"), "l3", "e", "bad"))
    val l3 = block(main, "l3")
    l3.add(IrCall.tryCall(null, irOpInfo("call.try"), IrDeclTarget(qual("thrower"), sigOf("ref<B>")), argList("b"), "bad", "e", "good"))
    block(main, "good").add(IrRet("s"))
    block(main, "bad").add(IrRet("zero"))
    m.entry = IrDeclTarget(qual("main"), sigOf(""))
    return m
}

fun imageFallibleHex() {
    println(imageHex(encodeImage(fallibleModule())))
}

fun imageFallibleDump() {
    val img = try readImage(encodeImage(fallibleModule())) catch {
        else -> {
            println("ERROR: ${ex.message}")
            return
        }
    }
    for (e in verifyImage(img)) println("VERIFY: " + e)
    println(printImage(img, ImagePrintOptions(true, true, false, "")))
}
)";

std::string run(Vm& vm, std::string_view function) {
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call(function, {});
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  vm.capture_output = nullptr;
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

std::vector<uint8_t> decode_hex(std::string_view hex) {
  auto digit = [](char c) { return static_cast<uint8_t>(c <= '9' ? c - '0' : c - 'a' + 10); };
  std::vector<uint8_t> out(hex.size() / 2);
  for (std::size_t i = 0; i < out.size(); ++i)
    out[i] = static_cast<uint8_t>((digit(hex[2 * i]) << 4) | digit(hex[2 * i + 1]));
  return out;
}

}  // namespace

TEST(image_fallible_roundtrip_and_run) {
  if (image_test::gc_stress_env()) return;
  std::vector<SourceFile> files = compiler_sources();
  files.push_back({"image_hex.kit", kHexDriver});
  files.push_back({"image_fallible_test.kit", kDriver});
  auto compiled = compile_files(std::move(files));
  if (!compiled.ok()) std::println(stderr, "  {}", compiled.error_text);
  REQUIRE(compiled.ok());
  HeapOptions heap;
  heap.initial_size = std::size_t{64} << 20;
  heap.stress_from_env = false;
  Vm compiler(*compiled.module, heap);

  auto loaded = image::load(decode_hex(run(compiler, "imageFallibleHex")));
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  const auto* iface = loaded->find_class("Operator");
  REQUIRE(iface && iface->vtable.size() == 1);
  CHECK(iface->vtable.front().fallible);
  const auto* thrower = loaded->find("thrower");
  REQUIRE(thrower && thrower->fallible);
  for (Op op : {Op::CallTry, Op::CallIfaceTry, Op::ClosureCallTry, Op::RetErr}) {
    bool found = false;
    for (const auto& fn : loaded->functions)
      for (const auto& block : fn.blocks)
        for (const auto& in : block.instrs) found |= in.op == op;
    CHECK(found);
  }
  Vm vm(*loaded);
  auto r = vm.call("main", {});
  if (!r) std::println(stderr, "  {}", r.error());
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_i32(), 41);

  const std::string dump = run(compiler, "imageFallibleDump");
  // (The verifier accepts the module: nothing it reports is in the dump.)
  if (dump.find("VERIFY:") != std::string::npos) std::println(stderr, "{}", dump);
  CHECK(dump.find("VERIFY:") == std::string::npos);
  CHECK(contains(dump, "): !i32"));
  CHECK(contains(dump, "fn<(i32) -> !i32>"));
  CHECK(contains(dump, "-> l1, err(%e) -> bad"));
  CHECK(contains(dump, "ret.err %this"));
}
