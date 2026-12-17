// AST definitions for the self-hosted kit compiler.

import kit.collection.*
import kit.core.*

class TypeNode(
    val name: String,
    val loc: SourceLoc,
    val args: ArrayList<TypeNode>,
    var nullable: Boolean
) {
    var isFunc: Boolean = false
    var retType: TypeNode? = null
    // Return types only, on the success type `T`: the `E` of `E!T`, or `!T`,
    // whose error set is inferred (docs/design/errors.md).
    var errors: TypeNode? = null
    var inferredErrors: Boolean = false
    // An error set written out (`{ A, B }`); its members are `args`.
    var isErrorSet: Boolean = false
    fun isFallible(): Boolean = errors != null || inferredErrors
}

// The shape of a tuple: its field names, or `_0`, `_1`, ... for `(1, 2)`. Each
// shape is a hidden generic class (`__tuple.x.y<T0, T1>`; unnamed:
// `__tuple.2<T0, T1>`), so a tuple type is an instance of it.
class TupleShape(val fields: ArrayList<String>, val named: Boolean, val loc: SourceLoc) {
    fun className(): String = tupleClassName(fields, named)
}

fun tupleClassName(fields: ArrayList<String>, named: Boolean): String {
    val sb = StringBuilder()
    sb.append("__tuple")
    if (named) for (f in fields) sb.append(".").append(f)
    else sb.append(".${fields.size()}")
    return sb.toString()
}

// `type Name = Type`.
class TypeAliasDecl(
    var name: String,
    val loc: SourceLoc,
    val target: TypeNode,
    val isPrivate: Boolean,
    val isInternal: Boolean
) {
    // The first token (modifiers included) and the last one, for tools.
    var startLoc: SourceLoc = loc
    var endLoc: SourceLoc = loc
}

class TypeParam(
    val name: String,
    val loc: SourceLoc,
    val bound: TypeNode?
) {
    // `error E`: a set of errors rather than a type (docs/design/errors.md §2.4).
    var isError: Boolean = false
    // `error E = {}`: may be left out, and is the empty set if nothing gives it.
    var emptyDefault: Boolean = false
}

enum class UnaryOp { Neg, Plus, Not }

enum class BinaryOp {
    Add, Sub, Mul, Div, Rem,
    Eq, Ne, Lt, Le, Gt, Ge,
    AndAnd, OrOr,
    In, NotIn,
    Identical, NotIdentical
}

enum class RangeKind { Inclusive, Until, DownTo }

enum class Builtin {
    StructView,
    None,
    ToInt, ToLong, ToDouble, ToByte, ToChar,
    ToUByte, ToShort, ToUShort, ToUInt, ToULong,
    CharCode,
    Inv,
    And, Or, Xor, Shl, Shr, Ushr,
    Not,
    StringLength,
    ArraySize, ArrayLastIndex, ArrayIndices,
    Println,
    NewArray, ArrayOf,
    AllocArray, DefaultValue, HashOf, SizeOf, AlignOf,
    ArrayInit, ClosureInvoke,
    ArrayFreeze, ArrayToImmutable, ArrayToArray
}

enum class WhenCondKind { Value, In, NotIn, Is, NotIs }

sealed trait Expr {
    val loc: SourceLoc
    lateinit var type: SemType  // set by the checker
    // The struct this expression gives before it is boxed into `type`.
    var unboxed: SemType? = null
    // The type this expression gives where `type` needs other code to make it
    // (TypeRelations.adapts).
    var adaptFrom: SemType? = null
    var mutates: Boolean = false
    // The value of a `return` (or of an expression body) that goes out on the error channel.
    var isErrorReturn: Boolean = false
}

enum class TryKind {
    Propagate,  // `try f()`
    OrNull,     // `try? f()`
    OrTrap,     // `try! f()`
    Catch       // `try f() catch { ... }`
}

// The consumption of a fallible call. `handler` is the `catch` block: a `when`
// on the implicit `ex`.
class TryExpr(val loc: SourceLoc, val kind: TryKind, val operand: Expr, val handler: WhenExpr?) : Expr {
    var exSym: VarSym? = null
}

// How a `==` on references compares them, when not by reference: through the
// `operator fun equals` `fn` of the lhs's class `cls` (`test`: the rhs may not
// be of its parameter type), or, with a null `fn`, through `Any.equals`.
class Equality(val fn: FunSym?, val cls: ClassSym?, val test: Boolean)

class IntLitExpr(
    val loc: SourceLoc,
    val magnitude: Long,
    var negative: Boolean,
    val longSuffix: Boolean,    // magnitude is an unsigned 64-bit value
    val unsignedSuffix: Boolean
) : Expr {
    fun signedValue(): Long = if (negative) -magnitude else magnitude
}

class DoubleLitExpr(val loc: SourceLoc, var value: Double) : Expr
class BoolLitExpr(val loc: SourceLoc, val value: Boolean) : Expr
class StringLitExpr(val loc: SourceLoc, val value: String) : Expr
class CharLitExpr(val loc: SourceLoc, val value: Int) : Expr
class NullLitExpr(val loc: SourceLoc) : Expr

// A string with templates. `parts` are the literal chunks and embedded
// expressions in order; Sema builds `concat`, the String expression that
// converts and joins them, which is what gets lowered.
class TemplateExpr(val loc: SourceLoc, val parts: ArrayList<Expr>) : Expr {
    var concat: Expr? = null
    var endLoc: SourceLoc = loc  // the closing quotes
}

class ThisExpr(val loc: SourceLoc) : Expr {
    var sym: VarSym? = null
}

class NameExpr(val loc: SourceLoc, val name: String) : Expr {
    var sym: VarSym? = null
    var prop: PropSym? = null
    var global: GlobalSym? = null
    var objectRef: ClassSym? = null  // the name of an `object`: its instance
}

class UnaryExpr(val loc: SourceLoc, val op: UnaryOp, val operand: Expr) : Expr {
    var opCall: MemberCallExpr? = null
}

class BinaryExpr(val loc: SourceLoc, val op: BinaryOp, val lhs: Expr, val rhs: Expr) : Expr {
    var equality: Equality? = null  // `==` / `!=`
    // The operator call: `plus` and friends, `compareTo` for comparisons, `contains` for `in` (whose argument,
    // the left operand, is `opArg`).
    var opCall: MemberCallExpr? = null
    var opArg: TempExpr? = null
}

// `a < b <= c`: every adjacent pair must hold, and each operand is evaluated at
// most once. `ops[i]`, at `opLocs[i]`, joins `operands[i]` and `operands[i + 1]`.
class ChainExpr(
    val loc: SourceLoc,
    val operands: ArrayList<Expr>,
    val ops: ArrayList<BinaryOp>,
    val opLocs: ArrayList<SourceLoc>
) : Expr {
    // By link; a link without `compareTo` has none. The call's receiver and argument are temps.
    val calls: ArrayList<MemberCallExpr?> = ArrayList<MemberCallExpr?>()
}

class IncDecExpr(
    val loc: SourceLoc,
    val increment: Boolean,
    val prefix: Boolean,
    val target: Expr
) : Expr

class CallExpr(
    val loc: SourceLoc,
    val callee: String,
    val typeArgs: ArrayList<TypeNode>,
    val args: ArrayList<Expr>
) : Expr {
    // What the checker resolved `callee` to; null until then, and after an error.
    var target: CallTarget? = null
    var trailingLambda: Boolean = false  // the last argument is a `{ ... }` written after the `(...)`

    // The built-in this call is, or `Builtin.None`.
    fun builtinKind(): Builtin {
        val t = target
        return if (t is CallBuiltin) t.kind else Builtin.None
    }
}

// What a `CallExpr` calls. Exactly one case holds, so lowering takes it by `when`.
sealed trait CallTarget

// A declared function or method; `implicitThis`: a method of the enclosing class, called on `this`.
class CallDirect(val fn: FunSym, val implicitThis: Boolean) : CallTarget

// `println`, the array constructors, `hashOf`, ...; the checker fills in what its kind needs.
class CallBuiltin(val kind: Builtin) : CallTarget {
    var printed: Expr? = null  // `println`'s argument as a String, if converted
    var layoutStruct: ClassSym? = null  // `sizeOf`/`alignOf`: the struct whose layout gives the value
    var hashFn: FunSym? = null  // `hashOf`: the `hashCode` of the argument's class, if it has one
    var hashOwner: ClassSym? = null  // `hashOf`: that class, which the call dispatches on
}

// A call of a value of function type `type`: a local, a property of the enclosing class, or a global.
class CallLocalClosure(val type: SemType, val local: VarSym) : CallTarget
class CallPropClosure(val type: SemType, val prop: PropSym) : CallTarget
class CallGlobalClosure(val type: SemType, val global: GlobalSym) : CallTarget

// `x(args)` where `x` has `operator fun invoke`: lowered as this call.
class CallOperator(val opCall: MemberCallExpr) : CallTarget

class LambdaParam(val loc: SourceLoc, val name: String, val typeNode: TypeNode?)

class LambdaExpr(
    val loc: SourceLoc,
    val params: ArrayList<LambdaParam>,
    val hasArrow: Boolean,
    val body: BlockExpr
) : Expr {
    val paramSyms: ArrayList<VarSym> = ArrayList<VarSym>()
    val captures: ArrayList<VarSym> = ArrayList<VarSym>()
    // The body has a `return`, which leaves the lambda: such a lambda cannot be lowered in place.
    var hasReturn: Boolean = false
}

class InvokeExpr(
    val loc: SourceLoc,
    val target: Expr,
    val args: ArrayList<Expr>
) : Expr {
    var opCall: MemberCallExpr? = null  // `target.invoke(args)`
    var trailingLambda: Boolean = false
}

class MemberCallExpr(
    val loc: SourceLoc,
    val receiver: Expr,
    val name: String,
    val nameLoc: SourceLoc,
    val typeArgs: ArrayList<TypeNode>,
    val args: ArrayList<Expr>,
    val infix: Boolean,
    var safe: Boolean
) : Expr {
    var builtin: Builtin = Builtin.None
    var fn: FunSym? = null
    var prop: PropSym? = null
    var closureType: SemType? = null
    var dispatchOwner: ClassSym? = null
    // `Foo.of(x)`, `Box<Int>.of(x)`: a call of a `constructor fun` on the type name; `fn` is it, and there is
    // no receiver value (the receiver is a name or a TypeRefExpr and is never checked or lowered).
    var isStaticCall: Boolean = false
    // `pkg.fn(...)` / `pkg.Class(...)`: the receiver is a package; checked and lowered as this call.
    var qualified: CallExpr? = null
    // The receiver was checked before this call was made (an operator).
    var receiverChecked: Boolean = false
    var opCall: MemberCallExpr? = null  // `a.f(x)` where `f` is a property with `operator fun invoke`
    var trailingLambda: Boolean = false
}

class MemberExpr(
    val loc: SourceLoc,
    val receiver: Expr,
    val name: String,
    val nameLoc: SourceLoc,
    var safe: Boolean
) : Expr {
    var prop: PropSym? = null
    var enumRef: EnumRef? = null  // `E.entry` or `E.entries`
    var builtin: Builtin = Builtin.None
    // `pkg.name`: the receiver is a package; checked and lowered as this name.
    var qualified: NameExpr? = null
}

// `Box<Int>` in front of `.name(...)`: the type a `constructor fun` is called on. Only the receiver of a
// MemberCallExpr; the checker resolves it and it is never lowered.
class TypeRefExpr(val loc: SourceLoc, val typeNode: TypeNode) : Expr

// One `name = value` of an object literal; `value` is null for the shorthand `{ name }`, which reads the local
// or parameter `name`. The checker gives `prop` (the field) and `expr` (the value: `value`, or the NameExpr it
// made for the shorthand).
class FieldInit(val name: String, val nameLoc: SourceLoc, val value: Expr?) {
    var prop: PropSym? = null
    var expr: Expr? = null
}

// How an object literal makes its `private inline val` field with `new.inline`.
enum class InlineInit {
    None,        // the literal has no inline field
    Sized,       // `Array<T>(n)`
    SizedInit,   // `Array<T>(n) { i -> ... }`
    CopyOf,      // `ImmutableArray<T>.copyOf(src, from, len)`
    CopyConcat   // `ImmutableArray<T>.copyConcat(a, b)`
}

// `Person { name = n, age }`: allocates `Person` and stores every field at once. Only written in a
// `constructor fun` of the same class or struct (docs/design/object-construction.md).
class ObjectLitExpr(
    val loc: SourceLoc,
    val typeName: String,
    val typeArgs: ArrayList<TypeNode>,
    val fields: ArrayList<FieldInit>
) : Expr {
    // The class (or struct) it makes: an instance for a generic one.
    var cls: ClassSym? = null
    var lbrace: SourceLoc = noSpan()
    var rbrace: SourceLoc = noSpan()
    // The fields not written that run an initializer (their own, then those of the traits), in the order the
    // initializers run; `defaultProps[i]` is the class's field and `defaultInits[i]` the initializer's expression.
    val defaultProps: ArrayList<PropSym> = ArrayList<PropSym>()
    val defaultInits: ArrayList<Expr> = ArrayList<Expr>()
    // The `private inline val` field, which is made with `new.inline`, and how.
    var inlineField: FieldInit? = null
    var inlineKind: InlineInit = InlineInit.None
    // The operands of the inline field's initializer, in the order they are evaluated: `n`; `n`; `src, from, len`;
    // `a, b`. A source that is another object's inline array is the MemberExpr of that field.
    val inlineArgs: ArrayList<Expr> = ArrayList<Expr>()
}

// `(a, b)` or `(x = a, y = b)`.
class TupleExpr(
    val loc: SourceLoc,
    val names: ArrayList<String>,   // empty: unnamed
    val elems: ArrayList<Expr>
) : Expr {
    var ctorCall: CallExpr? = null  // set by the checker; what is lowered
}

// The value of an operand that lowering has already put in the register `reg`: how operator calls made by the
// checker evaluate an operand once. `source`: the temp that holds it, if not this one.
class TempExpr(val loc: SourceLoc, val source: TempExpr?) : Expr {
    var reg: String = ""
    var byRef: Boolean = false  // `reg` is a byref to the struct
}

// `a[i]`, `a[i, j]`. On a class, `getCall` is `a.get(i, j)` and `setCall` is `a.set(i, j, v)`. A compound
// assignment reads and writes: both calls then use temps, which `receiverTemp` and `indexTemps` hold.
class IndexExpr(val loc: SourceLoc, val target: Expr, val args: ArrayList<Expr>) : Expr {
    var getCall: MemberCallExpr? = null
    var setCall: MemberCallExpr? = null
    var receiverTemp: TempExpr? = null
    val indexTemps: ArrayList<TempExpr> = ArrayList<TempExpr>()
    var valueTemp: TempExpr? = null
}

class NotNullExpr(val loc: SourceLoc, val operand: Expr) : Expr
class ElvisExpr(val loc: SourceLoc, val lhs: Expr, val rhs: Expr) : Expr

class RangeExpr(
    val loc: SourceLoc,
    val rangeKind: RangeKind,
    val start: Expr,
    val end: Expr,
    var step: Expr?
) : Expr {
    var isUntilWord: Boolean = false  // written `a until b`, not `a..<b`
}

class IsExpr(
    val loc: SourceLoc,
    val operand: Expr,
    val target: TypeNode,
    val negated: Boolean
) : Expr {
    var targetType: SemType? = null
}

class CastExpr(
    val loc: SourceLoc,
    val operand: Expr,
    val target: TypeNode,
    val safe: Boolean
) : Expr {
    var targetType: SemType? = null
}

class IfExpr(
    val loc: SourceLoc,
    val cond: Expr,
    val thenBranch: Expr,
    val elseBranch: Expr?
) : Expr {
    var usedAsValue: Boolean = false
}

class WhenCond(
    val kind: WhenCondKind,
    val expr: Expr?,
    val typeTarget: TypeNode?
) {
    var resolvedType: SemType? = null
    var opCall: MemberCallExpr? = null  // `in x`: `x.contains(subject)`
    var opArg: TempExpr? = null
    var equality: Equality? = null  // a value condition comparing with the subject
}

class WhenBranch(
    val loc: SourceLoc,
    val isElse: Boolean,
    val conds: ArrayList<WhenCond>,
    val body: Expr
)

class WhenExpr(
    val loc: SourceLoc,
    val subject: Expr?,
    val subjectVar: VarDeclStmt?,
    val branches: ArrayList<WhenBranch>
) : Expr {
    var usedAsValue: Boolean = false
    var lbrace: SourceLoc = noSpan()
    var rbrace: SourceLoc = noSpan()
    // The local whose box `is` conditions test, when the subject is that local
    // narrowed from a box to its value.
    var testBox: VarSym? = null
}

class BlockExpr(
    val loc: SourceLoc,
    val stmts: ArrayList<Stmt>,
    var rbrace: SourceLoc
) : Expr

class ReturnExpr(val loc: SourceLoc, val value: Expr?) : Expr
class ThrowExpr(val loc: SourceLoc, val value: Expr) : Expr {
    // The value is of a trait: it is cast to `Exception` when thrown.
    var castToException: Boolean = false
}

// One `catch (name: Type) { ... }` of a `try` block.
class CatchClause(
    val loc: SourceLoc,
    val name: String,
    val nameLoc: SourceLoc,
    val typeNode: TypeNode,
    val body: BlockExpr
) {
    var sym: VarSym? = null
}

// `try { ... } catch (e: T) { ... }`: exceptions. (`try f()` on an error value is a TryExpr.)
class TryBlockExpr(val loc: SourceLoc, val body: BlockExpr, val catches: ArrayList<CatchClause>) : Expr {
    var usedAsValue: Boolean = false
}
class BreakExpr(val loc: SourceLoc) : Expr
class ContinueExpr(val loc: SourceLoc) : Expr

// --- Statements ---

sealed trait Stmt {
    val loc: SourceLoc
}

class ExprStmt(val loc: SourceLoc, val expr: Expr) : Stmt

class VarDeclStmt(
    val loc: SourceLoc,
    val isVal: Boolean,
    val name: String,
    val typeNode: TypeNode?,
    val init: Expr
) : Stmt {
    var sym: VarSym? = null
    var isRef: Boolean = false  // `ref var p = place`
    var startLoc: SourceLoc = loc  // the `ref`, `val` or `var`; `loc` is the name
}

class DestructureName(val name: String, val loc: SourceLoc) {
    var sym: VarSym? = null   // null: `_`
    var prop: PropSym? = null
}

// `val (a, b) = init`.
class DestructureStmt(
    val loc: SourceLoc,
    val isVal: Boolean,
    val names: ArrayList<DestructureName>,
    val init: Expr
) : Stmt

class AssignStmt(
    val loc: SourceLoc,
    val op: BinaryOp?,
    val target: Expr,
    val value: Expr
) : Stmt {
    // `+=` on an object: either `target.plusAssign(value)`, or `combine` (`old.plus(value)`) is stored.
    var augCall: MemberCallExpr? = null
    var combine: MemberCallExpr? = null
    var oldTemp: TempExpr? = null
}

class WhileStmt(val loc: SourceLoc, val cond: Expr, val body: Expr) : Stmt
class DoWhileStmt(val loc: SourceLoc, val body: Expr, val cond: Expr) : Stmt

class ForStmt(
    val loc: SourceLoc,
    val varName: String,
    val varLoc: SourceLoc,
    val varType: TypeNode?,
    val iterable: Expr,
    val body: Expr
) : Stmt {
    var sym: VarSym? = null
    var iterSizeFn: FunSym? = null
    var iterGetFn: FunSym? = null
    var iterOwner: ClassSym? = null
}

// --- Declarations ---

class ParamDecl(val name: String, val loc: SourceLoc, val typeNode: TypeNode) {
    // The `set(v)` parameter of a delegated property that has no declared type: it takes the property's inferred one.
    var inferred: Boolean = false
}

enum class BindingKind(val annotation: String, val text: String, val flags: Int) {
    None("", "", 0), Native("Native", "native", 1), C("C", "c", 4), Intrinsic("Intrinsic", "intrinsic", 5)
}

class FunDecl(
    var name: String,
    val loc: SourceLoc,
    val typeParams: ArrayList<TypeParam>,
    val params: ArrayList<ParamDecl>,
    val retType: TypeNode?,
    val body: Expr?,
    val exprBody: Boolean,
    val isPrivate: Boolean,
    val isExternal: Boolean,
    val isAbstract: Boolean,
    val isOverride: Boolean,
    val isFinal: Boolean,
    val bindingName: String
) {
    var bindingKind: BindingKind = BindingKind.Native
    // Part of the instantiation-cache keys; consistent with identity equality.
    override fun hashCode(): ULong = loc.hashCode()
    var sym: FunSym? = null
    var isInternal: Boolean = false
    var isOperator: Boolean = false
    var isTest: Boolean = false
    // `protected fun`: callable in the trait and in the types that implement it.
    var isProtected: Boolean = false
    // The accessor of a property (`get$x`, `set$x`), made by the parser: implicit `override`.
    var isAccessor: Boolean = false
    // `constructor fun name(...)`: a function of the class or struct without `this`, which builds it with an object
    // literal (docs/design/object-construction.md).
    var isConstructor: Boolean = false
    // The first token (annotations and modifiers included) and the last one, for tools.
    var startLoc: SourceLoc = loc
    var endLoc: SourceLoc = loc
    // Made by the parser, not written (an enum's `toString()` and `hashCode()`).
    var isSynthetic: Boolean = false
}

class GlobalDecl(
    val isVal: Boolean,
    val isPrivate: Boolean,
    var name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode?,
    val init: Expr
) {
    var sym: GlobalSym? = null
    var isInternal: Boolean = false
    var startLoc: SourceLoc = loc
    var endLoc: SourceLoc = loc
}

enum class CtorParamKind { Plain, Val, Var }

class CtorParam(
    val kind: CtorParamKind,
    val isPrivate: Boolean,
    val name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode
) {
    var isInternal: Boolean = false
    var offset: Int = -1  // `@FieldOffset(n)` on a struct field
}

class PropertyDecl(
    val isVal: Boolean,
    val isPrivate: Boolean,
    val name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode?,
    val init: Expr?   // null: `lateinit`, computed or (in a trait) abstract
) {
    var isInternal: Boolean = false
    var isProtected: Boolean = false
    var isLateinit: Boolean = false
    // `get() = ...` and `set(v) { ... }`: the accessor methods `get$name` and `set$name`, which the parser also
    // lists as methods of the class. A property of a trait without an initializer, `lateinit` or `get()` is abstract;
    // its accessors have no body.
    var getter: FunDecl? = null
    var setter: FunDecl? = null
    // `private inline val`: an array stored in the object itself.
    var isInline: Boolean = false
    // `val x by Delegate(...)`: the parser made `x` a computed property whose accessors call `$x$delegate.getValue()`
    // and `setValue(v)`, and added the field `$x$delegate` (the one with `isDelegateField`) holding the delegate.
    var isDelegated: Boolean = false
    var isDelegateField: Boolean = false
    // A stored field with no initializer (and not `lateinit`): an object literal has to supply it.
    var isLiteralField: Boolean = false
    // `@FieldOffset(n)` on a struct's body field (the checker sees it as a constructor parameter, `CtorParam.offset`).
    var offset: Int = -1
    var startLoc: SourceLoc = loc
    var endLoc: SourceLoc = loc
    var delegateInit: Expr? = null  // the `e` of `by e`
}

enum class ClassMemberKind { Property, Init, Method }

class ClassMember(
    val kind: ClassMemberKind,
    val prop: PropertyDecl?,
    val initBlock: BlockExpr?,
    val method: FunDecl?
)

class EnumEntryDecl(
    val name: String,
    val loc: SourceLoc,
    val args: ArrayList<Expr>
)

class SuperTypeEntry(
    val name: String,
    val loc: SourceLoc,
    val typeArgs: ArrayList<TypeNode>,
    val hasCtorCall: Boolean,
    val ctorArgs: ArrayList<Expr>
) {
    // `: Trait by field`: the class forwards the trait's members to its `val` field of that name.
    var delegate: String? = null
    var delegateLoc: SourceLoc = loc
}

class ClassDecl(
    var name: String,
    val loc: SourceLoc,
    val typeParams: ArrayList<TypeParam>,
    val isPrivate: Boolean,
    val isSealed: Boolean,
    val isEnum: Boolean,
    val params: ArrayList<CtorParam>,
    val supertypes: ArrayList<SuperTypeEntry>,
    val enumEntries: ArrayList<EnumEntryDecl>,
    val members: ArrayList<ClassMember>
) {
    // `error object` / `error class`.
    var isError: Boolean = false
    var isErrorObject: Boolean = false
    // `object` and `error object`: the class has one instance, which its name denotes.
    var isObject: Boolean = false
    // Part of the instantiation-cache keys; consistent with identity equality.
    override fun hashCode(): ULong = loc.hashCode()
    var sym: ClassSym? = null
    var tuple: TupleShape? = null  // the hidden class of a tuple shape
    var isStruct: Boolean = false
    var explicitLayout: Boolean = false  // `@StructLayout(LayoutKind.Explicit)`
    var isInternal: Boolean = false
    // Declared with the `trait` or `sealed trait` keyword.
    var isTrait: Boolean = false
    // Declares at least one `constructor fun`: it has no primary constructor, and builds itself with object literals.
    var hasConstructorFuns: Boolean = false
    // What was written, for tools: where the declaration starts, the braces of its body, whether it has a
    // `(...)` after its name, and its `@StructLayout` kind ("" if none).
    var startLoc: SourceLoc = loc
    var hasBody: Boolean = false
    var lbrace: SourceLoc = noSpan()
    var rbrace: SourceLoc = noSpan()
    var layout: String = ""
    var hasParens: Boolean = false
}

// `import a.b.C`, `import a.b.C as D` or `import a.b.*`.
class ImportDecl(val loc: SourceLoc, val path: String, val alias: String, val star: Boolean) {
    var endLoc: SourceLoc = loc  // the last token
    // Cut short by a syntax error (`import foo.`): kept for tools, ignored by the checker.
    var incomplete: Boolean = false
}

class AstFile {
    // The file's `package` (empty: the root package). Top-level declaration
    // names are stored fully qualified (`a.b.Foo`), except `main`.
    var pkg: String = ""
    var pkgLoc: SourceLoc = noSpan()  // the `package` keyword
    // The text the file was parsed from, and its comments and blank lines if the parser was asked for them.
    var source: SourceText? = null
    var displayName: String = ""  // how stack traces name the file
    var trivia: ArrayList<Trivia>? = null
    val imports: ArrayList<ImportDecl> = ArrayList<ImportDecl>()
    val globals: ArrayList<GlobalDecl> = ArrayList<GlobalDecl>()
    val funs: ArrayList<FunDecl> = ArrayList<FunDecl>()
    val classes: ArrayList<ClassDecl> = ArrayList<ClassDecl>()
    val aliases: ArrayList<TypeAliasDecl> = ArrayList<TypeAliasDecl>()
    val tuples: ArrayList<TupleShape> = ArrayList<TupleShape>()  // every shape written
}

// Where an expression starts (for diagnostics).
fun startOf(e: Expr): SourceLoc = when (e) {
    is BinaryExpr -> startOf(e.lhs)
    is ChainExpr -> startOf(e.operands[0])
    is RangeExpr -> startOf(e.start)
    is MemberCallExpr -> startOf(e.receiver)
    is MemberExpr -> startOf(e.receiver)
    is IndexExpr -> startOf(e.target)
    is NotNullExpr -> startOf(e.operand)
    is ElvisExpr -> startOf(e.lhs)
    is IsExpr -> startOf(e.operand)
    is CastExpr -> startOf(e.operand)
    is InvokeExpr -> startOf(e.target)
    is IncDecExpr -> if (e.prefix) e.loc else startOf(e.target)
    else -> e.loc
}
