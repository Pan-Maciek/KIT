// M1 formatter and unified diff tests using the self-hosted compiler sources.
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"

namespace {

constexpr char kDriver[] = R"KIT(import kit.collection.*; import kit.core.*; import kit.io.*;
// Length-prefixed atoms and explicit list lengths keep the dump unambiguous,
// including for decoded string literals. Only parser-owned data is recorded.
private class FmtAstDump {
    private val out = StringBuilder()

    private fun atom(text: String) {
        out.append(text.length).append(":").append(text).append("\n")
    }

    private fun count(n: Int) { atom(stringOf(n)) }

    private fun names(values: ArrayList<String>) {
        count(values.size())
        for (v in values) atom(v)
    }

    private fun types(values: ArrayList<TypeNode>) {
        count(values.size())
        for (v in values) type(v)
    }

    private fun type(t: TypeNode?) {
        if (t == null) {
            atom("absent")
            return
        }
        atom("type ${t.nullable} ${t.isFunc} ${t.isErrorSet} ${t.inferredErrors}")
        atom(t.name)
        types(t.args)
        type(t.retType)
        type(t.errors)
    }

    private fun typeParams(values: ArrayList<TypeParam>) {
        count(values.size())
        for (p in values) {
            atom(p.name)
            atom("${p.isError} ${p.emptyDefault}")
            type(p.bound)
        }
    }

    private fun exprs(values: ArrayList<Expr>) {
        count(values.size())
        for (v in values) expr(v)
    }

    private fun pair(tag: String, a: Expr, b: Expr) {
        atom(tag)
        expr(a)
        expr(b)
    }

    private fun expr(e: Expr?) {
        if (e == null) {
            atom("absent")
            return
        }
        when (e) {
            is IntLitExpr -> atom("int ${e.magnitude} ${e.negative} ${e.longSuffix} ${e.unsignedSuffix}")
            is DoubleLitExpr -> atom("double ${e.value} ${1.0 / e.value}")
            is BoolLitExpr -> atom("bool ${e.value}")
            is StringLitExpr -> { atom("string"); atom(e.value) }
            is CharLitExpr -> atom("char ${e.value}")
            is NullLitExpr -> atom("null")
            is TemplateExpr -> { atom("template"); exprs(e.parts) }
            is ThisExpr -> atom("this")
            is NameExpr -> { atom("name"); atom(e.name) }
            is UnaryExpr -> { atom("unary ${e.op.name}"); expr(e.operand) }
            is BinaryExpr -> pair("binary ${e.op.name}", e.lhs, e.rhs)
            is ChainExpr -> {
                atom("chain")
                count(e.ops.size())
                for (op in e.ops) atom(op.name)
                exprs(e.operands)
            }
            is IncDecExpr -> { atom("incdec ${e.increment} ${e.prefix}"); expr(e.target) }
            is CallExpr -> {
                atom("call ${e.trailingLambda}")
                atom(e.callee)
                types(e.typeArgs)
                exprs(e.args)
            }
            is LambdaExpr -> {
                atom("lambda ${e.hasArrow}")
                count(e.params.size())
                for (p in e.params) {
                    atom(p.name)
                    type(p.typeNode)
                }
                expr(e.body)
            }
            is InvokeExpr -> {
                atom("invoke ${e.trailingLambda}")
                expr(e.target)
                exprs(e.args)
            }
            is MemberCallExpr -> {
                atom("member-call ${e.infix} ${e.safe} ${e.trailingLambda}")
                atom(e.name)
                expr(e.receiver)
                types(e.typeArgs)
                exprs(e.args)
            }
            is MemberExpr -> { atom("member ${e.safe}"); atom(e.name); expr(e.receiver) }
            is TypeRefExpr -> { atom("type-ref"); type(e.typeNode) }
            is ObjectLitExpr -> {
                atom("object-literal")
                atom(e.typeName)
                types(e.typeArgs)
                count(e.fields.size())
                for (f in e.fields) {
                    atom(f.name)
                    expr(f.value)
                }
            }
            is TupleExpr -> { atom("tuple"); names(e.names); exprs(e.elems) }
            is TempExpr -> { atom("temp"); expr(e.source) }
            is IndexExpr -> { atom("index"); expr(e.target); exprs(e.args) }
            is NotNullExpr -> { atom("not-null"); expr(e.operand) }
            is ElvisExpr -> pair("elvis", e.lhs, e.rhs)
            is RangeExpr -> {
                pair("range ${e.rangeKind.name} ${e.isUntilWord}", e.start, e.end)
                expr(e.step)
            }
            is IsExpr -> { atom("is ${e.negated}"); expr(e.operand); type(e.target) }
            is CastExpr -> { atom("cast ${e.safe}"); expr(e.operand); type(e.target) }
            is IfExpr -> {
                pair("if", e.cond, e.thenBranch)
                expr(e.elseBranch)
            }
            is WhenExpr -> {
                atom("when")
                expr(e.subject)
                stmt(e.subjectVar)
                count(e.branches.size())
                for (b in e.branches) {
                    atom("branch ${b.isElse}")
                    count(b.conds.size())
                    for (c in b.conds) {
                        atom(c.kind.name)
                        expr(c.expr)
                        type(c.typeTarget)
                    }
                    expr(b.body)
                }
            }
            is BlockExpr -> {
                atom("block")
                count(e.stmts.size())
                for (s in e.stmts) stmt(s)
            }
            is ReturnExpr -> { atom("return"); expr(e.value) }
            is ThrowExpr -> { atom("throw"); expr(e.value) }
            is TryExpr -> {
                atom("try ${e.kind.name}")
                expr(e.operand)
                expr(e.handler)
            }
            is TryBlockExpr -> {
                atom("try-block")
                expr(e.body)
                count(e.catches.size())
                for (c in e.catches) {
                    atom(c.name)
                    type(c.typeNode)
                    expr(c.body)
                }
            }
            is BreakExpr -> atom("break")
            is ContinueExpr -> atom("continue")
        }
    }

    private fun stmt(s: Stmt?) {
        if (s == null) {
            atom("absent")
            return
        }
        when (s) {
            is ExprStmt -> { atom("expr-stmt"); expr(s.expr) }
            is VarDeclStmt -> {
                atom("local ${s.isVal} ${s.isRef}")
                atom(s.name)
                type(s.typeNode)
                expr(s.init)
            }
            is DestructureStmt -> {
                atom("destructure ${s.isVal}")
                count(s.names.size())
                for (n in s.names) atom(n.name)
                expr(s.init)
            }
            is AssignStmt -> pair("assign ${s.op?.name ?: "-"}", s.target, s.value)
            is WhileStmt -> pair("while", s.cond, s.body)
            is DoWhileStmt -> pair("do-while", s.body, s.cond)
            is ForStmt -> {
                atom("for")
                atom(s.varName)
                type(s.varType)
                expr(s.iterable)
                expr(s.body)
            }
        }
    }

    private fun function(f: FunDecl?) {
        if (f == null) {
            atom("absent")
            return
        }
        atom(f.name)
        atom(f.bindingKind.annotation)
        atom(f.bindingName)
        atom("${f.exprBody} ${f.isPrivate} ${f.isInternal} ${f.isProtected} ${f.isExternal} ${f.isAbstract}")
        atom("${f.isOverride} ${f.isFinal} ${f.isOperator} ${f.isTest} ${f.isAccessor} ${f.isConstructor} ${f.isSynthetic}")
        typeParams(f.typeParams)
        count(f.params.size())
        for (p in f.params) {
            atom(p.name)
            atom(stringOf(p.inferred))
            type(p.typeNode)
        }
        type(f.retType)
        expr(f.body)
    }

    private fun property(p: PropertyDecl?) {
        if (p == null) {
            atom("absent")
            return
        }
        atom(p.name)
        atom("${p.isVal} ${p.isPrivate} ${p.isInternal} ${p.isProtected} ${p.isLateinit} ${p.isInline}")
        atom("${p.isDelegated} ${p.isDelegateField} ${p.isLiteralField} ${p.offset}")
        type(p.typeNode)
        expr(p.init)
        expr(p.delegateInit)
        function(p.getter)
        function(p.setter)
    }

    private fun klass(c: ClassDecl) {
        atom(c.name)
        atom(c.layout)
        atom("${c.isPrivate} ${c.isInternal} ${c.isSealed} ${c.isEnum} ${c.isTrait} ${c.isStruct}")
        atom("${c.explicitLayout} ${c.isError} ${c.isErrorObject} ${c.hasConstructorFuns} ${c.hasBody} ${c.hasParens}")
        typeParams(c.typeParams)
        count(c.params.size())
        for (p in c.params) {
            atom(p.name)
            atom("${p.kind.name} ${p.isPrivate} ${p.isInternal} ${p.offset}")
            type(p.typeNode)
        }
        count(c.supertypes.size())
        for (s in c.supertypes) {
            atom(s.name)
            types(s.typeArgs)
            atom(s.delegate ?: "")
            atom(stringOf(s.hasCtorCall))
            exprs(s.ctorArgs)
        }
        count(c.enumEntries.size())
        for (e in c.enumEntries) {
            atom(e.name)
            exprs(e.args)
        }
        count(c.members.size())
        for (m in c.members) {
            atom(m.kind.name)
            property(m.prop)
            expr(m.initBlock)
            function(m.method)
        }
    }

    fun file(f: AstFile): String {
        atom(f.pkg)
        val imports = ArrayList<String>()
        for (i in f.imports) imports.add("${i.path} ${i.star} ${i.alias}")
        names(fmtSorted(imports, true))
        count(f.globals.size())
        for (g in f.globals) {
            atom(g.name)
            atom("${g.isVal} ${g.isPrivate} ${g.isInternal}")
            type(g.typeNode)
            expr(g.init)
        }
        count(f.funs.size())
        for (fn in f.funs) function(fn)
        count(f.classes.size())
        for (c in f.classes) klass(c)
        count(f.aliases.size())
        for (a in f.aliases) {
            atom(a.name)
            atom("${a.isPrivate} ${a.isInternal}")
            type(a.target)
        }
        count(f.tuples.size())
        for (t in f.tuples) {
            atom(t.className())
            atom(stringOf(t.named))
            names(t.fields)
        }
        return out.toString()
    }
}

private fun fmtSorted(values: ArrayList<String>, unique: Boolean): ArrayList<String> {
    for (i in 1 until values.size()) {
        val value = values[i]
        var at = i
        while (at > 0 && values[at - 1].compareTo(value) > 0) {
            values[at] = values[at - 1]
            at--
        }
        values[at] = value
    }
    if (!unique) return values
    val result = ArrayList<String>()
    for (v in values) if (result.isEmpty() || result.last() != v) result.add(v)
    return result
}

private fun trimCommentLine(line: String): String {
    var end = line.length
    while (end > 0) {
        val b = line.byteAt(end - 1).toInt()
        if (b != ' '.code && b != '\t'.code && b != '\r'.code) break
        end--
    }
    return line.substring(0, end)
}

private fun fmtComments(source: SourceText, diags: Diagnostics): ArrayList<String> {
    val result = ArrayList<String>()
    for (t in lexSourceWithTrivia(source, diags).trivia) {
        if (t.kind == TriviaKind.BlankLine) continue
        val text = source.textOf(t.span)
        val comment = StringBuilder()
        comment.append(t.kind.name).append(":")
        var start = 0
        for (i in 0 until text.length) {
            if (text.byteAt(i).toInt() != '\n'.code) continue
            comment.appendLine(trimCommentLine(text.substring(start, i)))
            start = i + 1
        }
        comment.append(trimCommentLine(text.substring(start)))
        result.add(comment.toString())
    }
    return result
}

fun toolingFmtPrint(path: String, input: String) {
    val diags = Diagnostics()
    val result = formatText(path, input, diags)
    if (result == null || diags.hasErrors()) print(diags.formatAll())
    else print(result)
}

fun toolingFmtRefused(input: String) {
    val diags = Diagnostics()
    val result = formatText("broken.k", input, diags)
    if (result == null && diags.hasErrors()) print(diags.formatAll())
}

fun toolingFmtInvariants(path: String, input: String, reorderComments: String) {
    val d1 = Diagnostics()
    val formatted = formatText(path, input, d1)
    if (formatted == null || d1.hasErrors()) {
        println("format failed: ${d1.formatAll()}")
        return
    }

    val d2 = Diagnostics()
    val twice = formatText(path, formatted, d2)
    if (twice != formatted || d2.hasErrors()) {
        println("idempotency failed: ${d2.formatAll()}")
        if (twice != null) print(unifiedDiff(path, formatted, twice))
    }

    val parseDiags = Diagnostics()
    val before = parseDiags.addSource(path, input.toByteArray())
    val after = parseDiags.addSource(path, formatted.toByteArray())
    val oldAst = FmtAstDump().file(parseSourceWithTrivia(before, parseDiags))
    val newAst = FmtAstDump().file(parseSourceWithTrivia(after, parseDiags))
    if (oldAst != newAst) {
        println("AST changed")
        print(unifiedDiff(path, oldAst, newAst))
    }

    // Sorting imports can move their attached comments. That fixture checks
    // their new placement explicitly and compares the full multiset here.
    var oldComments = fmtComments(before, parseDiags)
    var newComments = fmtComments(after, parseDiags)
    if (reorderComments == "yes") {
        oldComments = fmtSorted(oldComments, false)
        newComments = fmtSorted(newComments, false)
    }
    if (oldComments.size() != newComments.size()) println("comment count changed")
    else for (i in 0 until oldComments.size()) {
        if (oldComments[i] != newComments[i]) {
            println("comment changed at $i: [${oldComments[i]}] -> [${newComments[i]}]")
            break
        }
    }
    if (parseDiags.hasErrors()) println(parseDiags.formatAll())
}

fun toolingFmtDiff(path: String, before: String, after: String) {
    print(unifiedDiff(path, before, after))
}
)KIT";

std::string call(std::string_view fn, std::initializer_list<std::string_view> texts) {
  static image_test::DriverVm driver({{"tooling_fmt_test.k", kDriver}});
  Vm& vm = *driver.vm;
  vm.clear_exit_code();
  HandleScope scope(vm.heap());
  std::vector<std::unique_ptr<Handle<StringObject>>> handles;
  for (std::string_view text : texts) {
    handles.push_back(std::make_unique<Handle<StringObject>>(
        vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), text)));
    REQUIRE(handles.back()->get() != nullptr);
  }
  std::vector<Value> args;
  for (const auto& handle : handles) {
    args.push_back(Value{Type::ref_string(), reinterpret_cast<uint64_t>(handle->get())});
  }
  std::string out;
  std::expected<Value, std::string> result;
  {
    image_test::OutputCaptureGuard capture(vm, &out);
    result = vm.call(fn, args);
  }
  while (!handles.empty()) handles.pop_back();
  if (!result) std::println(stderr, "  runtime error: {}", result.error());
  REQUIRE(result.has_value());
  vm.clear_exit_code();
  return out;
}

struct Fixture {
  std::string_view path;
  std::string_view input;
};

constexpr Fixture kFixtures[] = {
    {"empty.k", ""},
    {"whitespace.k", "\n  \n\t\n"},
    {"imports.k", R"K(package example
// z lead
import z.q  // z tail
// alias lead
import a.b.C as D  // alias tail
import a.b.*
// duplicate lead
import a.b.C as D  // duplicate tail
fun id(x:Int)=((x));
)K"},
    {"declarations.k", R"K(import kit.core.*; @Test private fun testMarker() {}
@Native("fmt_native") external private fun stub():Int
@C("native_add") external fun plus(a:Int,b:Int):Int
@Intrinsic("exit") external fun stop(code:Int):Nothing
sealed internal trait Closed {}
trait Named { protected fun id():Int }
enum internal class Simple { A,B }
enum class Explicit { A,B; override fun toString():String="label"
override fun hashCode():ULong=42uL }
class Wrapped(val field:Named):Named by field {
    override final protected fun id():Int=((1));
    override operator fun equals(other:Any):Boolean=false
    inline private val buffer=Array<Int>(1)
    lateinit private var name:String
    val x by delegate
    var computed:Int
        get()=1
        set(v){ consume(v); }
}
struct Point(val x:Int,val y:Int)
@StructLayout(LayoutKind.Explicit) internal struct Bits {
    @FieldOffset(0) val word:Int
    constructor internal fun make(word:Int):Bits=Bits { word }
}
class Foo {
    val a:Int
    val b:Int
    constructor fun make(b:Int):Foo=Foo {a=1,b}
}
)K"},
    {"types.k", R"K(error object A
object Bare
private object Config:Named("x"){val a=1
init{use(a)}
fun f()=a}
error class B(val n:Int)
error set S={A,B}
type Pair=(x:Int,y:String)?
type Callback=((Int)->Int)?
fun fail():S!Int=1
fun infer():!Int=1
fun union():{A,B}!Int=1
fun named()=(x=1,y="two")
fun unnamed()=(1,2)
)K"},
    {"literals.k", R"K(val a=0xFF
val b=1_000L
val c=1u
val d=3.14
val e=-5
val f=-1.5
val g=-(-5)
val h=(-5).toString()
val ch='\n'
val raw="""
    first
    second
    """
val template=$"""
    hi $x ${a + b}
    """
val inlineTemplate="hi $x ${a + b}"
)K"},
    {"precedence.k", R"K(fun expressions() {
    a-(b-c);
    (a<b)<c;
    a<b<=c;
    !(a&&b);
    try? (a?:b);
    (try? a)?:b;
    if (a) { if (b) c } else d;
    foo(1){x->x};
    foo({x->x});
    0..10;
    0..<10;
    0 until 10 step 2;
    10 downTo 0;
}
)K"},
    {"wrap.k", R"K(fun signature(firstVeryLongParameterName:Int,secondVeryLongParameterName:Int,thirdVeryLongParameterName:Int,fourthVeryLongParameterName:Int,fifthVeryLongParameterName:Int,sixthVeryLongParameterName:Int):Int=0
fun packed()=call(firstVeryLongArgumentName,secondVeryLongArgumentName,thirdVeryLongArgumentName,fourthVeryLongArgumentName,fifthVeryLongArgumentName,sixthVeryLongArgumentName)
fun calls()=start.firstVeryLongMethodName(firstVeryLongArgumentName).secondVeryLongMethodName(secondVeryLongArgumentName).thirdVeryLongMethodName(thirdVeryLongArgumentName)
fun binary()=firstVeryLongOperandName+secondVeryLongOperandName+thirdVeryLongOperandName+fourthVeryLongOperandName+fifthVeryLongOperandName
)K"},
    {"comments.k", R"K(// leading
/// function docs
fun block(){
    // empty block
}
/** class docs */
class Empty {
    /* empty class */
}
fun branch()=when {
    // empty when
}
val x=1 // tail



/* ordinary
 * block */
val y=2
// end of file
)K"},
};

void check_invariants(std::string_view path, std::string_view input, std::string_view reorder = "no") {
  const auto failures = call("toolingFmtInvariants", {path, input, reorder});
  if (!failures.empty()) std::println(stderr, "  {}:\n{}", path, failures);
  CHECK(failures.empty());
}

void check_fragments(std::string_view output, std::initializer_list<std::string_view> expected) {
  for (auto fragment : expected) CHECK(contains(output, fragment));
}

std::string diff(std::string_view before, std::string_view after) {
  return call("toolingFmtDiff", {"src/t.k", before, after});
}

}  // namespace

TEST(tooling_fmt_syntax_and_rewrites) {
  for (const auto& fixture : kFixtures) {
    const auto out = call("toolingFmtPrint", {fixture.path, fixture.input});
    if (fixture.path == "empty.k" || fixture.path == "whitespace.k") {
      CHECK_EQ(out, "");
    } else if (fixture.path == "imports.k") {
      CHECK_EQ(out,
               "package example\n\nimport a.b.*\n// alias lead\n// duplicate lead\n"
               "import a.b.C as D  // alias tail\n// duplicate tail\n// z lead\nimport z.q  // z tail\n\nfun id(x: Int) = x\n");
    } else if (fixture.path == "declarations.k") {
      check_fragments(out, {
          "@Test\nprivate fun testMarker() {}", "@Native(\"fmt_native\")\nprivate external fun stub(): Int",
          "internal sealed trait Closed {}", "trait Named", "protected fun id(): Int",
          "internal enum class Simple", "A, B;", "override fun toString(): String = \"label\"",
          "override fun hashCode(): ULong = 42uL", "class Wrapped(val field: Named) : Named by field",
          "protected final override fun id(): Int = 1", "override operator fun equals(other: Any): Boolean",
          "private inline val buffer = Array<Int>(1)", "private lateinit var name: String", "val x by delegate",
          "get() = 1", "set(v)", "struct Point(val x: Int, val y: Int)",
          "@StructLayout(LayoutKind.Explicit)\ninternal struct Bits", "@FieldOffset(0) val word: Int",
          "internal constructor fun make(word: Int): Bits = Bits { word }",
          "constructor fun make(b: Int): Foo = Foo { a = 1, b }",
      });
      CHECK_EQ(count_of(out, "fun toString("), 1u);
      CHECK_EQ(count_of(out, "fun hashCode("), 1u);
      CHECK_EQ(count_of(out, ";"), 1u);
      CHECK(out.find("__equals") == std::string::npos);
    } else if (fixture.path == "types.k") {
      check_fragments(out, {
          "error object A", "object Bare\n", "private object Config : Named(\"x\") {\n    val a = 1\n",
          "error class B(val n: Int)", "error set S = { A, B }",
          "type Pair = (x: Int, y: String)?", "type Callback = ((Int) -> Int)?",
          "fun fail(): S!Int", "fun infer(): !Int", "fun union(): { A, B }!Int",
          "(x = 1, y = \"two\")", "(1, 2)",
      });
    } else if (fixture.path == "literals.k") {
      check_fragments(out, {
          "= 0xFF", "= 1_000L", "= 1u", "= 3.14", "= -5", "= -1.5", "= -(-5)", "= (-5).toString()",
          "'\\n'", "\"\"\"\n    first\n    second\n    \"\"\"",
          "$\"\"\"\n    hi $x ${a + b}\n    \"\"\"", "\"hi $x ${a + b}\"",
      });
    } else if (fixture.path == "precedence.k") {
      check_fragments(out, {
          "a - (b - c)", "(a < b) < c", "a < b <= c", "!(a && b)", "try? (a ?: b)",
          "try? a ?: b", "if (a)", "if (b) c\n    } else d", "foo(1) { x -> x }",
          "foo({ x -> x })", "0..10", "0..<10", "0 until 10 step 2", "10 downTo 0",
      });
      CHECK(out.find(';') == std::string::npos);
    } else if (fixture.path == "wrap.k") {
      check_fragments(out, {
          "fun signature(\n", "call(\n", "firstVeryLongArgumentName, secondVeryLongArgumentName",
          "\n        .secondVeryLongMethodName", " +\n",
      });
      for (std::size_t start = 0; start < out.size();) {
        const auto end = out.find('\n', start);
        REQUIRE(end != std::string::npos);
        CHECK(end - start <= 100);
        start = end + 1;
      }
    } else if (fixture.path == "comments.k") {
      check_fragments(out, {
          "// leading\n/// function docs\n", "fun block() {\n    // empty block\n}",
          "/** class docs */\nclass Empty {\n    /* empty class */\n}", "when {\n    // empty when\n}",
          "val x = 1  // tail\n\n/* ordinary\n * block */", "val y = 2\n// end of file\n",
      });
      CHECK(out.find("\n\n\n") == std::string::npos);
    }
  }

  for (std::string_view broken : {"fun broken(", "fun broken() {", "val broken = \"unclosed"}) {
    CHECK(contains(call("toolingFmtRefused", {broken}), "broken.k:"));
  }
}

TEST(tooling_fmt_invariants) {
  for (const auto& fixture : kFixtures) {
    check_invariants(fixture.path, fixture.input, fixture.path == "imports.k" ? "yes" : "no");
  }
}

TEST(tooling_fmt_diff) {
  CHECK_EQ(diff("same\n", "same\n"), "");

  constexpr std::string_view headers = "--- a/src/t.k\n+++ b/src/t.k\n";
  CHECK_EQ(diff("skip\na\nb\nc\nold\nd\ne\nf\nskip\n", "skip\na\nb\nc\nnew\nd\ne\nf\nskip\n"),
           std::string(headers) + "@@ -2,7 +2,7 @@\n a\n b\n c\n-old\n+new\n d\n e\n f\n");
  CHECK_EQ(diff("a\n1\n2\n3\n4\n5\n6\n7\nb\n", "A\n1\n2\n3\n4\n5\n6\n7\nB\n"),
           std::string(headers) + "@@ -1,4 +1,4 @@\n-a\n+A\n 1\n 2\n 3\n"
                                  "@@ -6,4 +6,4 @@\n 5\n 6\n 7\n-b\n+B\n");
  CHECK_EQ(diff("a\n1\n2\n3\n4\n5\n6\nb\n", "A\n1\n2\n3\n4\n5\n6\nB\n"),
           std::string(headers) + "@@ -1,8 +1,8 @@\n-a\n+A\n 1\n 2\n 3\n 4\n 5\n 6\n-b\n+B\n");
  CHECK_EQ(diff("first\nlast\n", "first\nadded\nlast\n"),
           std::string(headers) + "@@ -1,2 +1,3 @@\n first\n+added\n last\n");
  CHECK_EQ(diff("first\nremoved\nlast\n", "first\nlast\n"),
           std::string(headers) + "@@ -1,3 +1,2 @@\n first\n-removed\n last\n");
  CHECK_EQ(diff("", "a\nb\n"), std::string(headers) + "@@ -0,0 +1,2 @@\n+a\n+b\n");
  CHECK_EQ(diff("a\nb\n", ""), std::string(headers) + "@@ -1,2 +0,0 @@\n-a\n-b\n");
  CHECK_EQ(diff("a", "a\n"),
           std::string(headers) + "@@ -1,1 +1,1 @@\n-a\n\\ No newline at end of file\n+a\n");
  CHECK_EQ(diff("a\n", "a"),
           std::string(headers) + "@@ -1,1 +1,1 @@\n-a\n+a\n\\ No newline at end of file\n");
}

TEST(tooling_fmt_repo_corpus) {
  for (const char* path : {"compiler/Diag.k", "compiler/syntax/SourceText.k", "compiler/fmt/Doc.k",
                           "compiler/fmt/Formatter.k", "std/kit/json/Json.k", "std/kit/io/IO.k", "driver/src/Project.k"}) {
    check_invariants(path, read_program(std::string(KIT_SOURCE_DIR) + "/" + path));
  }
}
