// Tests for the shared tooling foundations (docs/design/tooling.md §2.1, §2.2, §2.4):
// `SourceText` / `Span` / `TextSlice`, lexer trivia and structured diagnostics.
// A Kit driver compiled with the compiler's sources prints what it sees.
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"

namespace {

const char* kDriver = R"KIT(import kit.collection.*; import kit.core.*; import kit.io.*;
private fun toolingSource(text: String): SourceText = makeSourceText(0, "t.k", text.toByteArray())

fun toolingLineCol(text: String) {
    val src = toolingSource(text)
    val sb = StringBuilder()
    sb.append("lines=").append(src.lineCount()).append(":")
    for (off in -1..text.length + 1) {
        val at = src.lineCol(off)
        sb.append(" ").append(at.line).append(",").append(at.col)
    }
    print(sb.toString())
}

fun toolingLines(text: String) {
    val src = toolingSource(text)
    for (i in -1..src.lineCount()) println("$i[${src.lineText(i)}]")
    for (line in 0..src.lineCount() + 1) print("${src.lineStartOffset(line)} ")
}

// `offset=line:character>offsetOfThatPosition` for every offset.
fun toolingLspRoundTrip(text: String) {
    val src = toolingSource(text)
    for (off in 0..text.length) {
        val p = src.toLspPos(off)
        print("$off=${p.line}:${p.character}>${src.fromLspPos(p.line, p.character)};")
    }
}

fun toolingFromLsp(text: String, line: Int, character: Int) {
    print("${toolingSource(text).fromLspPos(line, character)}")
}

fun toolingInvalidUtf8() {
    val bytes = Array<UByte>(4)
    bytes[0] = 97.toUByte()
    bytes[1] = 255.toUByte()
    bytes[2] = 195.toUByte()  // a lead byte with nothing after it
    bytes[3] = 98.toUByte()
    val src = makeSourceText(0, "t.k", bytes)
    bytes[0] = 122.toUByte()  // the source keeps its own copy
    val p = src.toLspPos(4)
    println("${src.textOf(0, 4)} ${p.character} ${src.fromLspPos(0, 3)}")
    println("[${src.textOf(-5, 1)}][${src.textOf(3, 99)}][${src.textOf(2, 2)}][${src.textOf(3, 1)}]")
}

fun toolingSpans() {
    val a = Span(0, 2, 3)
    val b = Span(0, 10, 4)
    val m = a.merge(b)
    println("${a.end()} ${m.start} ${m.len} ${m == Span(0, 2, 12)} ${a != b} ${b.merge(a) == m}")
    println("${noSpan().merge(a) == a} ${a.merge(noSpan()) == a} ${a.merge(Span(1, 0, 100)) == a}")
    println("${a.hashCode() == Span(0, 2, 3).hashCode()} ${a.isValid()} ${noSpan().isValid()}")
}

fun toolingSlices() {
    val src = toolingSource("hello hello")
    val x = src.slice(0, 5)
    val y = src.slice(Span(0, 6, 5))
    println("${x.equalsSlice(y)} ${x == y} ${x == src.slice(0, 5)} ${x.equalsSlice(src.slice(0, 4))}")
    println("${x.equalsString("hello")} ${x.equalsString("hell")} ${x.equalsString("hellp")}")
    println("${x.startsWith("he")} ${x.startsWith("")} ${x.startsWith("hello!")} ${x.startsWith("el")}")
    println("${x.contentHash() == "hello".hashCode()} ${x.byteAt(1).toInt()} ${x.isEmpty()} ${src.slice(3, 0).isEmpty()}")
    val sb = StringBuilder()
    sb.append("<")
    y.appendTo(sb)
    sb.append(">")
    println("${x.toString()}${sb.toString()}${src.textOf(Span(0, 4, 3))}")
}

fun toolingTrivia(text: String) {
    val diags = Diagnostics()
    val src = diags.addSource("t.k", text.toByteArray())
    val lexed = lexSourceWithTrivia(src, diags)
    for (t in lexed.trivia) println("${t.kind.name} ${t.span.start} [${src.textOf(t.span)}]")
    if (diags.hasErrors()) println(diags.formatAll())
}

// The tokens as `[source](text)`, and how many there are without trivia collection.
fun toolingTokens(text: String) {
    val diags = Diagnostics()
    val src = diags.addSource("t.k", text.toByteArray())
    val tokens = lexSource(src, diags)
    for (t in tokens) print("[${src.textOf(t.loc)}](${t.text})")
    println(" ${tokens.size() == lexSourceWithTrivia(src, diags).tokens.size()}")
    if (diags.hasErrors()) println(diags.formatAll())
}

fun toolingParse(text: String) {
    val diags = Diagnostics()
    val src = diags.addSource("t.k", text.toByteArray())
    val file = parseSourceWithTrivia(src, diags)
    val trivia = file.trivia
    println("${file.source === src} ${if (trivia == null) -1 else trivia.size()} ${file.funs.size()}")
    if (diags.hasErrors()) println(diags.formatAll())
}

fun toolingDiagnostics() {
    val diags = Diagnostics()
    val src = diags.addSource("a.k", "abc\ndef\n".toByteArray())
    println("${src.fileId} ${diags.hasErrors()} ${diags.count()}")
    diags.warning(Span(0, 0, 3), "unused thing", "unused")
    diags.warning(Span(0, 0, 3), "unused thing", "unused")
    println("${diags.hasErrors()} ${diags.count()} ${diags.warnings.size()} [${diags.formatAll()}]")
    val notes = ArrayList<DiagNote>()
    notes.add(DiagNote(Span(0, 0, 1), "declared here"))
    diags.error(Span(0, 5, 1), "bad", "E1", notes)
    diags.error(Span(0, 5, 1), "bad")
    diags.error(noSpan(), "global")
    println("${diags.hasErrors()} ${diags.count()}")
    for (d in diags.allDiagnostics()) println("${d.severity.name} '${d.code}' ${d.message} ${d.notes.size()}")
    println(diags.formatAll())
    val at = diags.lineColOf(Span(0, 5, 1))
    val none = diags.lineColOf(noSpan())
    println("${at.line},${at.col} ${none.line},${none.col}")
    val virtual = diags.addFile("virtual")
    println("$virtual ${diags.sourceOf(virtual) == null} ${diags.sourceOf(7) == null} ${diags.sourceOf(0)?.path ?: "-"}")
}
private fun toolingType(t: TypeNode): String {
    val sb = StringBuilder()
    sb.append(t.name)
    if (!t.args.isEmpty()) {
        sb.append("<")
        for (a in t.args) sb.append(toolingType(a))
        sb.append(">")
    }
    if (t.nullable) sb.append("?")
    return sb.toString()
}

private fun toolingExpr(e: Expr): String = when (e) {
    is NameExpr -> "name(${e.name})"
    is MemberExpr -> "member(${toolingExpr(e.receiver)},'${e.name}',${e.safe})"
    is CallExpr -> "call(${e.callee},${e.args.size()})"
    else -> "other"
}

private fun toolingCheckReceiver(e: Expr, stringType: SemType) {
    if (e is MemberExpr) println("receiver ${e.receiver.type.name()} ${e.receiver.type === stringType}")
}

// What the parser keeps of a broken file, then what the checker makes of it.
fun toolingRecover(text: String) {
    val diags = Diagnostics()
    val program = Program()
    program.addModule("app", false)
    addSource(text.toByteArray(), "t.k", 0, diags, program)
    val file = program.files[0]
    for (imp in file.imports) println("import '${imp.path}' ${imp.incomplete}")
    for (f in file.funs) {
        print("fun ${f.name}(")
        for (p in f.params) print("${p.name}:${toolingType(p.typeNode)}")
        print(")")
        val body = f.body
        if (body is BlockExpr) {
            for (s in body.stmts) {
                if (s is ExprStmt) print(" [${toolingExpr(s.expr)}]")
                if (s is VarDeclStmt) print(" [val ${s.name} = ${toolingExpr(s.init)}]")
            }
        } else if (body != null) print(" = ${toolingExpr(body)}")
        println("")
    }
    for (c in file.classes) println("class ${c.name}")
    Checker(program, diags).run()
    for (f in file.funs) {
        val body = f.body
        if (body is BlockExpr) {
            for (s in body.stmts) if (s is ExprStmt) toolingCheckReceiver(s.expr, program.types.stringT)
        } else if (body != null) toolingCheckReceiver(body, program.types.stringT)
    }
    println(diags.formatAll())
}
)KIT";

Vm& driver_vm() {
  static image_test::DriverVm state({{"tooling_foundations_test.k", kDriver}});
  return *state.vm;
}

// Calls a driver function and returns what it printed.
std::string call(std::string_view fn, std::initializer_list<std::string_view> texts = {},
                 std::initializer_list<int32_t> numbers = {}) {
  Vm& vm = driver_vm();
  vm.clear_exit_code();
  HandleScope scope(vm.heap());
  std::vector<std::unique_ptr<Handle<StringObject>>> handles;
  std::vector<Value> args;
  for (std::string_view text : texts) {
    handles.push_back(std::make_unique<Handle<StringObject>>(
        vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), text)));
    REQUIRE(handles.back()->get() != nullptr);
    args.push_back(Value{Type::ref_string(), reinterpret_cast<uint64_t>(handles.back()->get())});
  }
  for (int32_t n : numbers) args.push_back(Value::of_i32(n));
  std::string out;
  std::expected<Value, std::string> r;
  {
    image_test::OutputCaptureGuard capture(vm, &out);
    r = vm.call(fn, args);
  }
  // Handles are released newest first.
  while (!handles.empty()) handles.pop_back();
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  vm.clear_exit_code();
  return out;
}

}  // namespace

TEST(tooling_source_text_and_span) {
  // Offsets -1 and size+1 clamp to the ends.
  CHECK_EQ(call("toolingLineCol", {"ab\ncd"}), "lines=2: 1,1 1,1 1,2 1,3 2,1 2,2 2,3 2,3");
  CHECK_EQ(call("toolingLineCol", {"a\r\nb\r\n"}), "lines=3: 1,1 1,1 1,2 1,3 2,1 2,2 2,3 3,1 3,1");
  CHECK_EQ(call("toolingLineCol", {""}), "lines=1: 1,1 1,1 1,1");
  CHECK_EQ(call("toolingLines", {"ab\r\ncd\r\n"}), "-1[]\n0[ab]\n1[cd]\n2[]\n3[]\n0 0 4 8 8 ");

  // é: 2 bytes, 1 UTF-16 unit; €: 3 bytes, 1 unit; 😀: 4 bytes, 2 units. An offset inside a code point maps to its
  // start.
  CHECK_EQ(call("toolingLspRoundTrip", {"é€😀x\nz"}),
           "0=0:0>0;1=0:0>0;2=0:1>2;3=0:1>2;4=0:1>2;5=0:2>5;6=0:2>5;7=0:2>5;8=0:2>5;9=0:4>9;10=0:5>10;"
           "11=1:0>11;12=1:1>12;");
  CHECK_EQ(call("toolingLspRoundTrip", {"ab\ncd"}), "0=0:0>0;1=0:1>1;2=0:2>2;3=1:0>3;4=1:1>4;5=1:2>5;");
  CHECK_EQ(call("toolingFromLsp", {"é€😀x\nz"}, {0, 3}), "5");  // between the two halves of 😀
  CHECK_EQ(call("toolingFromLsp", {"é€😀x\nz"}, {0, 100}), "10");
  CHECK_EQ(call("toolingFromLsp", {"é€😀x\nz"}, {-1, 0}), "0");
  CHECK_EQ(call("toolingFromLsp", {"é€😀x\nz"}, {99, 99}), "12");
  CHECK_EQ(call("toolingFromLsp", {"ab\r\ncd"}, {0, 99}), "2");
  CHECK_EQ(call("toolingInvalidUtf8"), "a??b 4 3\n[a][b][][]\n");

  CHECK_EQ(call("toolingSpans"), "5 2 12 true true true\ntrue true true\ntrue true false\n");
  CHECK_EQ(call("toolingSlices"),
           "true false true false\ntrue false false\ntrue true false false\ntrue 101 false true\n"
           "hello<hello>o h\n");
}

TEST(tooling_lexer_trivia_and_docs) {
  CHECK_EQ(call("toolingTrivia", {"// one\n/* two */ val x = 1 // three\n/* a /* b */ c */"}),
           "LineComment 0 [// one]\nBlockComment 7 [/* two */]\nLineComment 27 [// three]\n"
           "BlockComment 36 [/* a /* b */ c */]\n");
  CHECK_EQ(call("toolingTrivia", {"/** doc */\n/// line doc\n///\n/** a /* b */ */"}),
           "DocComment 0 [/** doc */]\nDocComment 11 [/// line doc]\nDocComment 24 [///]\n"
           "DocComment 28 [/** a /* b */ */]\n");
  CHECK_EQ(call("toolingTrivia", {"/**/\n/*** stars */\n//// rule\n//\n/***/"}),
           "BlockComment 0 [/**/]\nBlockComment 5 [/*** stars */]\nLineComment 19 [//// rule]\n"
           "LineComment 29 [//]\nBlockComment 32 [/***/]\n");

  // Blank lines: one per empty line, whatever the whitespace in it; none between adjacent comments, after the last
  // line break, or inside a comment or a string.
  CHECK_EQ(call("toolingTrivia", {"a\n\n\nb"}), "BlankLine 2 []\nBlankLine 3 []\n");
  CHECK_EQ(call("toolingTrivia", {"a\n  \t\n   \nb"}), "BlankLine 2 [  \t]\nBlankLine 6 [   ]\n");
  CHECK_EQ(call("toolingTrivia", {"a\r\n\r\n  \r\nb\r\n"}), "BlankLine 3 []\nBlankLine 5 [  ]\n");
  CHECK_EQ(call("toolingTrivia", {"\nx"}), "BlankLine 0 []\n");
  CHECK_EQ(call("toolingTrivia", {"x\n\n"}), "BlankLine 2 []\n");
  CHECK_EQ(call("toolingTrivia", {"// a\n// b\n"}), "LineComment 0 [// a]\nLineComment 5 [// b]\n");
  CHECK_EQ(call("toolingTrivia", {"// a\r\n\r\n// b\r\n"}),
           "LineComment 0 [// a]\nBlankLine 6 []\nLineComment 8 [// b]\n");
  CHECK_EQ(call("toolingTrivia", {"x\n   "}), "");
  CHECK_EQ(call("toolingTrivia", {""}), "");
  CHECK_EQ(call("toolingTrivia", {"/* a\n\nb */ x\n\"\"\"\n\n  y\n\n\"\"\"\n"}), "BlockComment 0 [/* a\n\nb */]\n");
  CHECK_EQ(call("toolingTrivia", {"\"${\n\n// in a hole\n x}\""}),
           "BlankLine 4 []\nLineComment 5 [// in a hole]\n");
  CHECK_EQ(call("toolingTrivia", {"/* open"}), "t.k:1:1: error: unterminated block comment\n");

  // Keywords, punctuation and names carry their text; literals are read through their spans.
  CHECK_EQ(call("toolingTokens", {"fun private foo(0x1F, 1.5, 'c', \"s\")<=..<"}),
           "[fun](fun)[private](private)[foo](foo)[(](()[0x1F]()[,](,)[1.5]()[,](,)['c']()[,](,)[\"s\"]()[)]())"
           "[<=](<=)[..<](..<)[]() true\n");
  CHECK_EQ(call("toolingTokens", {"\"a${b}c$d\""}),
           "[\"](\")[a]()[${]($)[b](b)[}](})[c]()[$]($)[d](d)[]()[\"](\")[]() true\n");
  CHECK_EQ(call("toolingTokens", {"$$\"\"\"x$${y}z\"\"\""}),
           "[$$\"\"\"](\")[x]()[$${]($)[y](y)[}](})[z]()[\"\"\"](\")[]() true\n");

  CHECK_EQ(call("toolingParse", {"// c\n\nfun f() {}\n"}), "true 2 1\n");
  CHECK(contains(call("toolingParse", {"fun f(0x1F: Int) {}\n"}), "found number '0x1F'"));
  CHECK(contains(call("toolingParse", {"fun f(1.50: Int) {}\n"}), "found number '1.50'"));
  CHECK(contains(call("toolingParse", {"fun f(): String = \"\"\"\n    a\n  b\n    \"\"\"\n"}),
                 "t.k:3:1: error: a line of a raw string must start with the same whitespace as its closing quotes"));
}

TEST(tooling_diagnostics_structured) {
  CHECK_EQ(call("toolingDiagnostics"),
           "0 false 0\n"
           "false 0 1 []\n"
           "true 2\n"
           "Error 'E1' bad 1\n"
           "Error '' global 0\n"
           "Warning 'unused' unused thing 0\n"
           "a.k:2:2: error: bad\n"
           "error: global\n"
           "2,2 0,0\n"
           "1 true true a.k\n");
}

TEST(tooling_parser_recovery) {
  // A member still being typed keeps its receiver, which the checker types.
  std::string out = call("toolingRecover", {"fun f(s: String) { s. }\n"});
  CHECK(contains(out, "fun f(s:String) [member(name(s),'',false)]\n"));
  CHECK(contains(out, "receiver String true\n"));
  CHECK(contains(out, "expected identifier after '.', found '}'"));
  out = call("toolingRecover", {"fun f(s: String?) = s?.\n"});
  CHECK(contains(out, "fun f(s:String?) = member(name(s),'',true)\n"));
  CHECK(contains(out, "receiver String? false\n"));
  CHECK(contains(out, "expected identifier after '?.'"));

  // Unfinished argument and type argument lists keep what was read.
  out = call("toolingRecover", {"fun f() { foo(1, 2, }\n"});
  CHECK(contains(out, "fun f() [call(foo,2)]\n"));
  CHECK(contains(out, "expected ')' to close the argument list, found '}'"));
  out = call("toolingRecover", {"fun f(x: Box<Int, ) {}\n"});
  CHECK(contains(out, "fun f(x:Box<Int>)\n"));
  CHECK(contains(out, "expected '>' to close the type arguments, found ')'"));

  // Incomplete imports are recorded and ignored by the checker.
  out = call("toolingRecover", {"import foo.\nimport foo\nfun main() {}\n"});
  CHECK(contains(out, "import 'foo' true\nimport 'foo' true\nfun main()\n"));
  CHECK(contains(out, "expected identifier or '*' after '.'"));
  CHECK(contains(out, "import of 'foo' needs a package"));
  CHECK(out.find("unresolved import") == std::string::npos);

  // Declarations that follow a broken one survive, soft keywords included.
  out = call("toolingRecover",
             {"fun broken() { val x = a. }\nstruct Point(val x: Int)\ntrait Named { fun id(): Int }\n"});
  CHECK(contains(out, "fun broken() [val x = member(name(a),'',false)]\nclass Point\nclass Named\n"));
  out = call("toolingRecover",
             {"fun broken(x Int\nstruct Point(val x: Int)\ntrait Named { fun id(): Int }\n"});
  CHECK(contains(out, "fun broken(x:<error>)\nclass Point\nclass Named\n"));
}
