import kit.collection.*
import kit.core.*

// Semantic types and symbol tables for the self-hosted kit compiler.

// The declared name of a possibly package-qualified top-level name. Hidden
// tuple class names (`__tuple.x.y`) contain dots as part of the shape.
fun simpleNameOf(name: String): String {
    if (name.startsWith("__tuple.")) return name
    var i = name.length
    while (i > 0 && name.byteAt(i - 1).toInt() != '.'.code) i--
    return if (i == 0) name else name.substring(i)
}

// The IR name of a std class: built-in `String` and `Any` stay unprefixed,
// others keep their stable `[std]Name` spelling while their source package is real.
fun stdIrClassName(declName: String): String {
    val simple = simpleNameOf(declName)
    return if (simple == "String" || simple == "Any") simple else "[std]$simple"
}

// Each kind with its source name and IR spelling; both are empty where they
// depend on the payload.

enum class SemTypeKind(val sourceName: String, val irName: String) {
    Error("<error>", "void"), Nothing("Nothing", "void"), Unit("Unit", "void"),
    Int("Int", "i32"), Long("Long", "i64"), Double("Double", "f64"), Boolean("Boolean", "bool"),
    Byte("Byte", "i8"), Char("Char", "char"), UByte("UByte", "u8"), Short("Short", "i16"),
    UShort("UShort", "u16"), UInt("UInt", "u32"), ULong("ULong", "u64"),
    Range("", ""), Null("Nothing?", ""), String("String", "String"), Class("", ""), Array("", ""), Func("", ""),
    Any("Any", "Any"),  // the top of the reference types
    Param("", ""),      // a type parameter of a generic class or function (`tp`)
    Struct("", "")
}

// A type parameter. Generic declarations are checked once with their
// parameters as opaque types; instantiation substitutes them.
class TypeParamSym(
    val id: Int,
    val name: String,
    val index: Int,  // among the parameters that are not error parameters
    val loc: SourceLoc,
    val boundNode: TypeNode?
) {
    var bound: SemType? = null
    // `error E`: stands for a set of errors (docs/design/errors.md §2.4). It is
    // never a ParamType: a use of it is an error set with E in `errorParams`,
    // so it is erased to `Error` and has no IR type parameter.
    var isError: Boolean = false
    var emptyDefault: Boolean = false
    override fun hashCode(): ULong = id.toULong()
}

// Types are interned by TypeContext, so equal types are identical objects
// and `===` compares them; `==` is what interning uses to find them.
// `kind` says which type it is; the payload of a compound kind is in the
// subclass for it.
sealed trait SemType {
    val id: Int
    val kind: SemTypeKind
    val nullable: Boolean
    var irCache: String = ""  // irTypeOf(this), computed on first use (types are interned)

    // Same type; compound kinds also compare their payload.
    operator fun equals(other: SemType): Boolean = kind == other.kind && nullable == other.nullable
    override fun hashCode(): ULong = kind.ordinal.toULong() * 2uL + (if (nullable) 1uL else 0uL)

    final fun isKind(k: SemTypeKind): Boolean = kind == k
    final fun isError(): Boolean = kind == SemTypeKind.Error
    final fun isNothing(): Boolean = kind == SemTypeKind.Nothing
    final fun isUnit(): Boolean = kind == SemTypeKind.Unit

    // Types with arithmetic. The narrow integers (Byte, UByte, Short, UShort)
    // only compare and convert.
    final fun isNumeric(): Boolean = isIntegral() || (!nullable && kind == SemTypeKind.Double)

    // A `NativeBuffer` or `NativeBuffer?`, which @C parameters borrow as its payload pointer (null passes NULL).
    final fun isBorrowedBuffer(): Boolean {
        val c = this
        return c is ClassType && c.cls.irBase() == "[std]NativeBuffer"
    }

    final fun isNativePointer(): Boolean {
        val c = this
        return c is ClassType && c.cls.irBase() == "[std]NativePtr"
    }

    // Integers with arithmetic and bit operations.
    final fun isIntegral(): Boolean = !nullable && when (kind) {
        SemTypeKind.Int, SemTypeKind.Long, SemTypeKind.UInt, SemTypeKind.ULong -> true
        else -> false
    }

    final fun isNarrowInt(): Boolean = !nullable && when (kind) {
        SemTypeKind.Byte, SemTypeKind.UByte, SemTypeKind.Short, SemTypeKind.UShort -> true
        else -> false
    }

    final fun isInteger(): Boolean = isIntegral() || isNarrowInt()

    final fun isUnsigned(): Boolean = when (kind) {
        SemTypeKind.UByte, SemTypeKind.UShort, SemTypeKind.UInt, SemTypeKind.ULong -> true
        else -> false
    }

    final fun isPrimitiveKind(): Boolean = when (kind) {
        SemTypeKind.Int, SemTypeKind.Long, SemTypeKind.Double, SemTypeKind.Boolean, SemTypeKind.Byte,
        SemTypeKind.Char, SemTypeKind.UByte, SemTypeKind.Short, SemTypeKind.UShort, SemTypeKind.UInt,
        SemTypeKind.ULong -> true
        else -> false
    }

    fun isRef(): Boolean = false

    final fun isParam(): Boolean = kind == SemTypeKind.Param

    // An unbounded type parameter or its `?`: may be a primitive at run time.
    fun isOpaqueParam(): Boolean = false

    final fun isNullablePrimitive(): Boolean = nullable && isPrimitiveKind()

    // Absence is not a null reference: `Int?`, `P?` of a struct, and `T?` of an unbounded T.
    final fun isValueOptional(): Boolean = nullable && (isPrimitiveKind() || kind == SemTypeKind.Struct || isOpaqueParam())

    final fun hasValue(): Boolean =
        isPrimitiveKind() || isRef() || kind == SemTypeKind.Param || kind == SemTypeKind.Struct

    // A struct value; `P?` is an optional one, not a struct.
    final fun isStruct(): Boolean = kind == SemTypeKind.Struct && !nullable

    // The name without the nullability mark.
    fun baseName(): String

    fun name(): String = if (nullable) "${baseName()}?" else baseName()
}

// A type without a payload: a primitive, String, null, Unit, Nothing or Error.
class SimpleType(val id: Int, val kind: SemTypeKind, val nullable: Boolean) : SemType {
    override fun hashCode(): ULong = kind.ordinal.toULong() * 2uL + (if (nullable) 1uL else 0uL)
    override fun isRef(): Boolean =
        kind == SemTypeKind.String || kind == SemTypeKind.Null || kind == SemTypeKind.Any

    override fun baseName(): String = kind.sourceName

    // `null`'s type is nullable, but its name already says so.
    override fun name(): String =
        if (nullable && kind != SemTypeKind.Null) "${baseName()}?" else baseName()
}

// The type of `a..b`; only for `for` loops and `in` checks.
class RangeType(val id: Int, val elem: SemType) : SemType {
    val kind: SemTypeKind = SemTypeKind.Range
    val nullable: Boolean = false
    override operator fun equals(other: SemType): Boolean = other is RangeType && elem === other.elem
    override fun hashCode(): ULong = elem.hashCode() * 31uL + kind.ordinal.toULong()

    override fun baseName(): String = when (elem.kind) {
        SemTypeKind.Long -> "LongRange"
        SemTypeKind.Char -> "CharRange"
        SemTypeKind.UInt -> "UIntRange"
        SemTypeKind.ULong -> "ULongRange"
        else -> "IntRange"
    }
}

// A class, or an error set: the root `Error` narrowed to `errors`, its members in
// declaration order (null: not a set), together with whatever the error
// parameters `errorParams` stand for. A set of one error written out is that
// error's class; one that stands in for an error parameter stays a set (see
// TypeContext.erasedUnion). `errors` and `errorParams` both empty: `{}`.
class ClassType(
    val id: Int, val cls: ClassSym, val nullable: Boolean, val errors: ArrayList<ClassSym>?,
    val errorParams: ArrayList<TypeParamSym>
) : SemType {
    val kind: SemTypeKind = SemTypeKind.Class
    // The name of the first `error set` declared with these members, for diagnostics.
    var setName: String = ""

    override operator fun equals(other: SemType): Boolean =
        other is ClassType && cls === other.cls && nullable == other.nullable && sameMembers(other)
    override fun hashCode(): ULong {
        var h = cls.hashCode() * 31uL + (if (nullable) 1uL else 0uL)
        val es = errors
        if (es != null) for (e in es) h = h * 31uL + e.hashCode()
        for (p in errorParams) h = h * 31uL + p.hashCode()
        return h
    }

    private fun sameMembers(other: ClassType): Boolean {
        val a = errors
        val b = other.errors
        if (a == null || b == null) return a == null && b == null
        if (a.size() != b.size() || errorParams.size() != other.errorParams.size()) return false
        for (i in 0 until a.size()) if (a[i] !== b[i]) return false
        for (i in 0 until errorParams.size()) if (errorParams[i] !== other.errorParams[i]) return false
        return true
    }

    override fun isRef(): Boolean = true
    override fun baseName(): String {
        val es = errors ?: return cls.prettyName()
        if (errorParams.isEmpty()) {
            if (!setName.isEmpty()) return setName
            if (es.isEmpty()) return "{}"
            return if (es.size() == 1) es[0].prettyName() else errorListText(es)
        }
        if (es.isEmpty() && errorParams.size() == 1) return errorParams[0].name
        val sb = StringBuilder()
        sb.append("{ ")
        for (i in 0 until es.size()) {
            if (i > 0) sb.append(", ")
            sb.append(es[i].prettyName())
        }
        for (i in 0 until errorParams.size()) {
            if (i > 0 || !es.isEmpty()) sb.append(", ")
            sb.append(errorParams[i].name)
        }
        sb.append(" }")
        return sb.toString()
    }
}

// `Array<T>`, `ImmutableArray<T>` or `ReadOnlyArray<T>`: one object layout.
// ReadOnly is the supertype of the other two; no object has it as its type.
// A struct: a value type; `P?` is an optional one. Its fields and methods are
// those of `cls`.
class StructType(val id: Int, val cls: ClassSym, val nullable: Boolean) : SemType {
    val kind: SemTypeKind = SemTypeKind.Struct
    override operator fun equals(other: SemType): Boolean =
        other is StructType && cls === other.cls && nullable == other.nullable
    override fun hashCode(): ULong = cls.hashCode() * 31uL + if (nullable) 8uL else 7uL
    override fun baseName(): String = cls.prettyName()
}

class ArrayType(val id: Int, val elem: SemType, val arrayKind: ArrayKind, val nullable: Boolean)
    : SemType {
    val kind: SemTypeKind = SemTypeKind.Array
    override operator fun equals(other: SemType): Boolean =
        other is ArrayType && elem === other.elem && arrayKind == other.arrayKind && nullable == other.nullable
    override fun hashCode(): ULong = (elem.hashCode() * 31uL + arrayKind.ordinal.toULong()) * 31uL + (if (nullable) 3uL else 2uL)

    override fun isRef(): Boolean = true

    override fun baseName(): String = "${arrayKind.typeName}<${elem.name()}>"
}

// `errors`: the error type of `(P) -> E!R`, null if the function cannot fail.
class FuncType(val id: Int, val params: ArrayList<SemType>, val ret: SemType, val nullable: Boolean, val errors: SemType?)
    : SemType {
    val kind: SemTypeKind = SemTypeKind.Func
    override operator fun equals(other: SemType): Boolean =
        other is FuncType && ret === other.ret && nullable == other.nullable && params == other.params &&
            sameErrors(other.errors)
    override fun hashCode(): ULong {
        var h = (params.hashCode() * 31uL + ret.hashCode()) * 31uL + (if (nullable) 1uL else 0uL)
        val e = errors
        if (e != null) h = h * 31uL + e.hashCode()
        return h
    }

    private fun sameErrors(other: SemType?): Boolean {
        val e = errors
        if (e == null || other == null) return e == null && other == null
        return e === other
    }

    override fun isRef(): Boolean = true

    override fun baseName(): String {
        val sb = StringBuilder()
        sb.append("(")
        for (i in 0 until params.size()) {
            if (i > 0) sb.append(", ")
            sb.append(params[i].name())
        }
        sb.append(") -> ")
        val e = errors
        if (e != null) sb.append(e.name()).append("!")
        sb.append(ret.name())
        return sb.toString()
    }

    override fun name(): String = if (nullable) "(${baseName()})?" else baseName()
}

// A type parameter of a generic class or function.
class ParamType(val id: Int, val tp: TypeParamSym, val nullable: Boolean) : SemType {
    val kind: SemTypeKind = SemTypeKind.Param
    override operator fun equals(other: SemType): Boolean =
        other is ParamType && tp === other.tp && nullable == other.nullable
    override fun hashCode(): ULong = tp.hashCode() * 31uL + (if (nullable) 1uL else 0uL)

    // Known to be a reference only if bounded.
    override fun isRef(): Boolean = tp.bound != null
    override fun isOpaqueParam(): Boolean = tp.bound == null
    override fun baseName(): String = tp.name
}

class TypeContext {
    private var nextTypeId: Int = 1
    private val interned: HashMap<SemType, SemType> = HashMap<SemType, SemType>()

    val errorT: SemType = simple(SemTypeKind.Error, false)
    val nothingT: SemType = simple(SemTypeKind.Nothing, false)
    val unitT: SemType = simple(SemTypeKind.Unit, false)
    val intT: SemType = simple(SemTypeKind.Int, false)
    val longT: SemType = simple(SemTypeKind.Long, false)
    val doubleT: SemType = simple(SemTypeKind.Double, false)
    val boolT: SemType = simple(SemTypeKind.Boolean, false)
    val byteT: SemType = simple(SemTypeKind.Byte, false)
    val charT: SemType = simple(SemTypeKind.Char, false)
    val ubyteT: SemType = simple(SemTypeKind.UByte, false)
    val shortT: SemType = simple(SemTypeKind.Short, false)
    val ushortT: SemType = simple(SemTypeKind.UShort, false)
    val uintT: SemType = simple(SemTypeKind.UInt, false)
    val ulongT: SemType = simple(SemTypeKind.ULong, false)
    val stringT: SemType = simple(SemTypeKind.String, false)
    val anyT: SemType = simple(SemTypeKind.Any, false)
    val nullT: SemType = simple(SemTypeKind.Null, true)

    // The one object for the types equal to `t`, which was made with `nextTypeId`.
    private fun intern(t: SemType): SemType {
        val found = interned[t]
        if (found != null) return found
        nextTypeId++
        interned[t] = t
        return t
    }

    private fun simple(k: SemTypeKind, nullable: Boolean): SemType =
        intern(SimpleType(nextTypeId, k, nullable))

    private val noErrorParams: ArrayList<TypeParamSym> = ArrayList<TypeParamSym>()

    private fun internClass(
        cls: ClassSym, nullable: Boolean, errors: ArrayList<ClassSym>?, params: ArrayList<TypeParamSym>
    ): SemType = intern(ClassType(nextTypeId, cls, nullable, errors, params))

    private fun internArray(elem: SemType, kind: ArrayKind, nullable: Boolean): SemType =
        intern(ArrayType(nextTypeId, elem, kind, nullable))

    private fun internParam(tp: TypeParamSym, nullable: Boolean): SemType =
        intern(ParamType(nextTypeId, tp, nullable))

    private fun internFunc(params: ArrayList<SemType>, ret: SemType, nullable: Boolean, errors: SemType?): SemType {
        // A copy: the caller may go on changing `params`.
        val copy = ArrayList<SemType>()
        copy.addAll(params)
        return intern(FuncType(nextTypeId, copy, ret, nullable, errors))
    }

    fun structType(cls: ClassSym): SemType = intern(StructType(nextTypeId, cls, false))

    fun rangeOf(elem: SemType): SemType = intern(RangeType(nextTypeId, elem))

    fun classType(cls: ClassSym): SemType = internClass(cls, false, null, noErrorParams)
    fun arrayOf(elem: SemType): SemType = internArray(elem, ArrayKind.Mutable, false)
    fun arrayOfKind(elem: SemType, kind: ArrayKind): SemType = internArray(elem, kind, false)
    fun paramType(tp: TypeParamSym): SemType = internParam(tp, false)
    fun funcType(params: ArrayList<SemType>, ret: SemType): SemType = internFunc(params, ret, false, null)
    fun funcType(params: ArrayList<SemType>, ret: SemType, errors: SemType?): SemType =
        internFunc(params, ret, false, errors)

    // The type of the union of the errors in `members` (not empty), under the
    // root `Error` class `root`: flattened members, no duplicates.
    fun errorSet(root: ClassSym, members: ArrayList<ClassSym>): SemType {
        for (m in members) if (m === root) return root.type
        val sorted = sortedErrors(members)
        if (sorted.size() == 1) return sorted[0].type
        return internClass(root, false, sorted, noErrorParams)
    }

    private fun sortedErrors(members: ArrayList<ClassSym>): ArrayList<ClassSym> {
        val sorted = ArrayList<ClassSym>()
        for (m in members) {
            var i = 0
            while (i < sorted.size() && sorted[i].id < m.id) i++
            if (i < sorted.size() && sorted[i] === m) continue
            sorted.add(m)
            var k = sorted.size() - 1
            while (k > i) {
                sorted[k] = sorted[k - 1]
                k--
            }
            sorted[i] = m
        }
        return sorted
    }

    // The same union as a set even when it is of one error or none: the form of
    // whatever takes the place of an error parameter, which is stored as `Error`.
    fun erasedUnion(root: ClassSym, members: ArrayList<ClassSym>, params: ArrayList<TypeParamSym>): SemType {
        for (m in members) if (m === root) return root.type
        val ps = ArrayList<TypeParamSym>()
        for (p in params) {
            var i = 0
            while (i < ps.size() && ps[i].id < p.id) i++
            if (i < ps.size() && ps[i] === p) continue
            ps.add(p)
            var k = ps.size() - 1
            while (k > i) {
                ps[k] = ps[k - 1]
                k--
            }
            ps[i] = p
        }
        return internClass(root, false, sortedErrors(members), ps)
    }

    // A union that is one error's class if it can be.
    fun errorUnion(root: ClassSym, members: ArrayList<ClassSym>, params: ArrayList<TypeParamSym>): SemType {
        if (params.isEmpty() && !members.isEmpty()) return errorSet(root, members)
        return erasedUnion(root, members, params)
    }

    fun emptyErrorSet(root: ClassSym): SemType =
        internClass(root, false, ArrayList<ClassSym>(), noErrorParams)

    // Error type `t` as the argument of an error parameter.
    fun asErrorArg(root: ClassSym, t: SemType): SemType {
        val c = t as ClassType
        if (c.errors != null) return nonNull(c)
        if (c.cls === root) return root.type
        val one = ArrayList<ClassSym>()
        one.add(c.cls)
        return internClass(root, false, one, noErrorParams)
    }

    // Error type `t` with the error parameters `ps` replaced by `args`.
    fun substErrors(t: SemType, ps: ArrayList<TypeParamSym>, args: ArrayList<SemType>): SemType {
        if (t !is ClassType || t.errorParams.isEmpty()) return t
        val members = ArrayList<ClassSym>()
        members.addAll(t.errors!!)
        val params = ArrayList<TypeParamSym>()
        var changed = false
        for (p in t.errorParams) {
            var at = -1
            for (i in 0 until ps.size()) if (ps[i] === p) at = i
            val a: SemType? = if (at >= 0 && at < args.size()) args[at] else null
            if (a == null || a !is ClassType) {
                params.add(p)
                continue
            }
            changed = true
            val es = a.errors
            if (es == null) {
                members.add(a.cls)
            } else {
                members.addAll(es)
                params.addAll(a.errorParams)
            }
        }
        if (!changed) return t
        val r = erasedUnion(t.cls, members, params)
        return if (t.nullable) nullable(r) else r
    }

    private fun withNullability(t: SemType, nullable: Boolean): SemType {
        if (t.nullable == nullable) return t
        return when (t) {
            is SimpleType -> simple(t.kind, nullable)
            is ClassType -> {
                val r = internClass(t.cls, nullable, t.errors, t.errorParams)
                if (t.errors != null && !t.setName.isEmpty()) (r as ClassType).setName = t.setName
                r
            }
            is ArrayType -> internArray(t.elem, t.arrayKind, nullable)
            is ParamType -> internParam(t.tp, nullable)
            is FuncType -> internFunc(t.params, t.ret, nullable, t.errors)
            is RangeType -> t
            is StructType -> intern(StructType(nextTypeId, t.cls, nullable))
        }
    }

    fun nullable(t: SemType): SemType = when (t.kind) {
        SemTypeKind.Error, SemTypeKind.Nothing, SemTypeKind.Unit,
        SemTypeKind.Null, SemTypeKind.Range -> t
        else -> withNullability(t, true)
    }

    fun nonNull(t: SemType): SemType =
        if (t.isKind(SemTypeKind.Null)) t else withNullability(t, false)
}

// --- Symbols ---

enum class CheckState { Pending, InProgress, Done }

class VarSym(
    val id: Int,
    val name: String,
    var type: SemType,  // assigned once more only for the `set(v)` parameter of a delegated property without a type
    val isVal: Boolean,
    val loc: SourceLoc
) {
    var boxed: Boolean = false
    // `ref var`: the variable is a reference to a struct stored elsewhere.
    var isRef: Boolean = false
    override fun hashCode(): ULong = id.toULong()
}

class PropSym(
    val name: String,
    var type: SemType?,
    val isVal: Boolean,
    val isPrivate: Boolean,
    val loc: SourceLoc,
    val owner: ClassSym,
    val index: Int,
    val decl: PropertyDecl?
) {
    // `protected`: readable by the trait that declares it and by the classes that implement it.
    var isProtected: Boolean = false
    // A property of a trait, or a computed one of a class: it is not stored. Reads and writes call these accessors
    // (the slots `get$x` and `set$x` of a trait; a trait's stored field has them too, and each class that
    // implements the trait stores it and implements the slots).
    var getter: FunSym? = null
    var setter: FunSym? = null
    // A field a trait declares, stored by each class that implements it (that class's own PropSym, whose `decl` is
    // the trait's).
    var isTraitField: Boolean = false
    // On a class's own copy of a trait's field: the trait.
    var fromTrait: ClassSym? = null
    fun isAccessor(): Boolean = getter != null
    // A `lateinit var`: stored nullable, checked on every read.
    fun isLateinit(): Boolean {
        val d = decl
        return d != null && d.isLateinit && d.init == null
    }
    // A `private inline val`: the primitive array stored flat at the object's tail.
    fun isInline(): Boolean {
        val d = decl
        return d != null && d.isInline
    }
}

class GlobalSym(
    val id: Int,
    val name: String,
    var type: SemType?,
    val isVal: Boolean,
    val isPrivate: Boolean,
    val loc: SourceLoc,
    val index: Int,
    val decl: GlobalDecl?
) {
    var state: CheckState = CheckState.Pending
    // The IR name (`[module]pkg.x`); empty: `name`.
    var irName: String = ""
    fun ir(): String = if (irName.isEmpty()) name else irName
    override fun hashCode(): ULong = id.toULong()
}

// An entry of an enum class (`ordinal` >= 0, declared at `loc`), or its `entries` (-1).
class EnumRef(val owner: ClassSym, val ordinal: Int, val loc: SourceLoc) {
    fun isEntries(): Boolean = ordinal < 0
}

// Whether two methods take the same parameter types.
// Whether `a` and `b` take the same parameters. Generic methods' own type parameters match by position.
fun sameParams(a: FunSym, b: FunSym): Boolean {
    val own = a.ownTypeParams
    if (own.size() != b.ownTypeParams.size() || a.params.size() != b.params.size()) return false
    for (i in 0 until a.params.size()) {
        if (!sameTypeUnder(a.params[i].type, own, b.params[i].type, b.ownTypeParams)) return false
    }
    return true
}

// Whether `a` is `b` once each of `bs` is read as the type parameter of `ags` at the same position.
fun sameTypeUnder(a: SemType, ags: ArrayList<TypeParamSym>, b: SemType, bs: ArrayList<TypeParamSym>): Boolean {
    if (a === b) return true
    if (a.nullable != b.nullable) return false
    if (a is ParamType) {
        if (b !is ParamType) return false
        for (i in 0 until ags.size()) if (ags[i] === a.tp) return i < bs.size() && bs[i] === b.tp
        return a.tp === b.tp
    }
    if (a is ArrayType) {
        return b is ArrayType && a.arrayKind == b.arrayKind && sameTypeUnder(a.elem, ags, b.elem, bs)
    }
    if (a is StructType) {
        if (b !is StructType) return false
        val x = a.cls
        val y = b.cls
        if (x === y && x.typeArgs.isEmpty()) return true
        val xt = x.genericTemplate
        if (xt == null || xt !== y.genericTemplate || x.typeArgs.size() != y.typeArgs.size()) return false
        for (i in 0 until x.typeArgs.size()) if (!sameTypeUnder(x.typeArgs[i], ags, y.typeArgs[i], bs)) return false
        return true
    }
    if (a is ClassType) {
        if (b !is ClassType) return false
        if (a.errors != null || b.errors != null) {
            // A set in an error parameter's place is not the class it holds.
            if (a.errorParams.isEmpty() && b.errorParams.isEmpty()) return a === b
            return sameErrorsUnder(a, ags, b, bs)
        }
        val x = a.cls
        val y = b.cls
        if (x === y && x.typeArgs.isEmpty()) return true
        val xt = x.genericTemplate
        if (xt == null || xt !== y.genericTemplate || x.typeArgs.size() != y.typeArgs.size()) return false
        for (i in 0 until x.typeArgs.size()) if (!sameTypeUnder(x.typeArgs[i], ags, y.typeArgs[i], bs)) return false
        return true
    }
    if (a is FuncType) {
        if (b !is FuncType || a.params.size() != b.params.size()) return false
        val ae = a.errors
        val be = b.errors
        if (ae == null || be == null) {
            if (ae != null || be != null) return false
        } else if (!sameErrorsUnder(ae as ClassType, ags, be as ClassType, bs)) {
            return false
        }
        for (i in 0 until a.params.size()) if (!sameTypeUnder(a.params[i], ags, b.params[i], bs)) return false
        return sameTypeUnder(a.ret, ags, b.ret, bs)
    }
    return a === b
}

// Whether `a` and `b` are the same errors, however written: one class, or a set
// of just it.
private fun sameErrorsUnder(a: ClassType, ags: ArrayList<TypeParamSym>, b: ClassType, bs: ArrayList<TypeParamSym>): Boolean {
    val ae = a.errors
    val be = b.errors
    val x = if (ae != null) ae.size() else 1
    val y = if (be != null) be.size() else 1
    if (x != y || a.errorParams.size() != b.errorParams.size()) return false
    for (i in 0 until x) if ((if (ae != null) ae[i] else a.cls) !== (if (be != null) be[i] else b.cls)) return false
    for (p in a.errorParams) {
        var want = p
        for (i in 0 until ags.size()) if (ags[i] === p && i < bs.size()) want = bs[i]
        var found = false
        for (q in b.errorParams) if (q === want) found = true
        if (!found) return false
    }
    return true
}

// The error side of a fallible function (docs/design/errors.md §2).
class FunErrors(val declared: SemType?) {  // null: inferred (`!T`)
    // `!T` only: the errors the body adds itself and the functions whose errors
    // it propagates; `members` is their union, once the fixed point is reached.
    val own: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val from: ArrayList<FunSym> = ArrayList<FunSym>()
    val members: ArrayList<ClassSym> = ArrayList<ClassSym>()
    // An override of a fallible slot is fallible even if its set is empty.
    var forced: Boolean = false
    // In a lambda whose errors are inferred: the error parameters it propagates.
    val ownParams: ArrayList<TypeParamSym> = ArrayList<TypeParamSym>()
}

// Whether `t` is an error parameter `E` by itself (or `E?`).
fun isLoneErrorParam(t: ClassType): Boolean {
    val es = t.errors
    return es != null && es.isEmpty() && t.errorParams.size() == 1
}

// Whether `t` is the error set `{}`.
fun isEmptyErrorSet(t: SemType): Boolean {
    if (t !is ClassType) return false
    val es = t.errors
    return es != null && es.isEmpty() && t.errorParams.isEmpty()
}

// The names of an error set's members: `{ NotFound, Denied }`.
fun errorListText(members: ArrayList<ClassSym>): String {
    val sb = StringBuilder()
    sb.append("{ ")
    for (i in 0 until members.size()) {
        if (i > 0) sb.append(", ")
        sb.append(members[i].prettyName())
    }
    sb.append(" }")
    return sb.toString()
}

// `args` without those of the error parameters in `params`.
private fun withoutErrorArgs(args: ArrayList<SemType>, params: ArrayList<TypeParamSym>): ArrayList<SemType> {
    var any = false
    for (p in params) if (p.isError) any = true
    if (!any) return args
    val out = ArrayList<SemType>()
    for (i in 0 until args.size()) if (i >= params.size() || !params[i].isError) out.add(args[i])
    return out
}

// The declared error set of `fn` (which has one) with its owner's and its own
// type arguments.
fun errorsAt(tc: TypeContext, fn: FunSym): SemType {
    var set = fn.errorSig()!!.declared!!
    val own = fn.owner
    if (own != null) {
        val def = own.genericDef
        if (def != null && def !== own) set = tc.substErrors(set, def.typeParams, own.typeArgs)
    }
    if (fn.isInstance) set = tc.substErrors(set, fn.definition().ownTypeParams, fn.ownTypeArgs)
    return set
}

// Whether a call of `fn` can return an error, once every `!T` set is known. A
// fallible `fn` cannot if its set is made of error parameters that are `{}`.
fun canReturnError(tc: TypeContext, fn: FunSym): Boolean {
    val s = fn.errorSig() ?: return false
    return if (s.declared != null) !isEmptyErrorSet(errorsAt(tc, fn)) else !s.members.isEmpty()
}

// `: Trait by field` of a class: the trait, the field's name and where it is written, and the field once found.
class DelegationSym(val trait: ClassSym, val field: String, val loc: SourceLoc) {
    var prop: PropSym? = null
}

class VSlotSym(
    val name: String,
    val decl: FunSym,
    var impl: FunSym
)

class FunSym(
    val id: Int,
    val name: String,
    var irName: String,
    val decl: FunDecl?,
    val owner: ClassSym?,
    val isCtor: Boolean,
    val isExternal: Boolean,
    val isPrivate: Boolean,
    val isAbstract: Boolean,
    val isOverride: Boolean,
    val isFinal: Boolean,
    val fileId: Int
) {
    val params: ArrayList<VarSym> = ArrayList<VarSym>()
    // A struct's `equals`, `hashCode` or `toString` inherited from ValueType:
    // no declaration, its body is generated by the lowering.
    var synthetic: Boolean = false
    var ret: SemType? = null
    // Set for `E!T` and `!T`; read it through `errorSig`.
    var errors: FunErrors? = null
    var thisVar: VarSym? = null
    // `constructor fun`: a function of its class that has no `this` and builds the class with an object literal.
    // (`isCtor` is the primary constructor `C::init` of a class without constructor functions.)
    var isConstructorFun: Boolean = false
    var state: CheckState = CheckState.Pending
    var typeEnv: HashMap<String, SemType> = HashMap<String, SemType>()
    // Generics: a generic function or method has its own type parameters
    // (`ownTypeParams`, and `ownTypeArgs` = their Param types). A use with
    // other arguments is an *instance*: a FunSym with the substituted
    // signature, no body, and `ownTypeArgs` = the arguments; it is lowered
    // as a call of its definition (`defFun`) with type arguments.
    val ownTypeParams: ArrayList<TypeParamSym> = ArrayList<TypeParamSym>()
    var ownTypeArgs: ArrayList<SemType> = ArrayList<SemType>()
    var isInstance: Boolean = false
    var defFun: FunSym? = null
    // It overrides a method that cannot fail.
    var matchedInfallible: Boolean = false
    // `protected fun`: not callable from outside the trait and its implementors.
    var isProtected: Boolean = false
    // A getter or setter the compiler generates (no declaration) for a stored property that implements the
    // accessor slot of a trait property, and what it reads or writes.
    var accessorProp: PropSym? = null
    // A trait's generated function (no declaration): 1, `T::$fields(this, params)` stores the initial values of its
    // fields; 2, `T::$init(this, params)` runs its `init` blocks.
    var traitRole: Int = 0
    // A forwarder the compiler generates (no declaration) for a class that delegates a trait (`: T by inner`): `this`'s
    // field `delegateProp` receives `delegateTarget`, the trait's method (or property accessor), with the same arguments.
    var delegateProp: PropSym? = null
    var delegateTarget: FunSym? = null
    // Internal vtable key: `name`, or `name$Types` if overloaded; an override
    // takes its base's. Emitted KIR uses the source name plus an open signature.
    var slotName: String = name

    override fun hashCode(): ULong = id.toULong()

    // The error side, which instances share with their definition.
    fun errorSig(): FunErrors? = if (isInstance && !synthetic) definition().errors else errors

    // Whether calls can return an error. For `!T` this is known only once every
    // body is checked.
    fun isFallible(): Boolean {
        val e = errorSig() ?: return false
        return e.declared != null || e.forced || !e.members.isEmpty()
    }

    // A generic method that is called through a trait slot.
    fun isGenericVirtual(): Boolean {
        val d = definition()
        val c = d.owner
        return !d.ownTypeParams.isEmpty() && c != null && c.isInterface
    }

    // The definition of an instance (resolved lazily: an instance can be
    // created before its definition is declared); `this` otherwise.
    fun definition(): FunSym {
        if (!isInstance) return this
        val d = defFun
        if (d != null) return d
        val own = owner
        val def = if (isCtor) own!!.genericDef!!.ctor!!
                  else if (synthetic) own!!.genericDef!!.methodsByName[name]!!  // a generic struct's ValueType method
                  else decl!!.sym!!
        defFun = def
        return def
    }

    // Type arguments of a call: the owner class's (for methods, constructors
    // and init bodies of generic classes), then the function's own.
    fun callTypeArgs(): ArrayList<SemType> {
        val out = ArrayList<SemType>()
        val own = owner
        if (own != null && own.genericDef != null) out.addAll(own.runtimeTypeArgs())
        out.addAll(runtimeOwnTypeArgs())
        return out
    }

    // `ownTypeArgs` as the IR knows them: error arguments are erased.
    fun runtimeOwnTypeArgs(): ArrayList<SemType> = withoutErrorArgs(ownTypeArgs, definition().ownTypeParams)
}

class ClassSym(
    val id: Int,
    val name: String,
    val displayName: String,
    var decl: ClassDecl,
    val genericTemplate: ClassDecl?,
    val typeArgs: ArrayList<SemType>,
    val isPrivate: Boolean,
    val isInterface: Boolean,
    val isSealed: Boolean,
    val isEnum: Boolean,
    val fileId: Int
) {
    lateinit var type: SemType
    var typeEnv: HashMap<String, SemType> = HashMap<String, SemType>()
    // The built-in root `Error`.
    var isErrorRoot: Boolean = false
    // An `object`, `error object` or `enum class`: its instances are immortal, made by the runtime.
    fun immortalCount(): Int = if (decl.isObject) 1 else if (isEnum) decl.enumEntries.size() else 0
    fun isImmortal(): Boolean = immortalCount() > 0
    fun isObject(): Boolean = decl.isObject
    fun isErrorType(): Boolean = isErrorRoot || decl.isError
    val interfaces: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val allInterfaces: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val sealedSubclasses: ArrayList<ClassSym> = ArrayList<ClassSym>()
    // On a generic definition: the generic subclasses (definitions) of its sealed
    // template; instances of those are made per use (see Sema.sealedSubsOf).
    val sealedGenericSubs: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val props: ArrayList<PropSym> = ArrayList<PropSym>()
    val propsByName: HashMap<String, PropSym> = HashMap<String, PropSym>()
    val methods: ArrayList<FunSym> = ArrayList<FunSym>()
    val methodsByName: HashMap<String, FunSym> = HashMap<String, FunSym>()
    val genericMethods: HashMap<String, FunDecl> = HashMap<String, FunDecl>()
    // The slots of a trait; a class has none (every class is final and only traits dispatch).
    val vtable: ArrayList<VSlotSym> = ArrayList<VSlotSym>()
    val vtableByName: HashMap<String, VSlotSym> = HashMap<String, VSlotSym>()
    var ctor: FunSym? = null
    // The `constructor fun`s of a class or struct, which then has no `ctor`; `new` is what `C(...)` calls.
    val ctorFuns: ArrayList<FunSym> = ArrayList<FunSym>()
    val ctorFunsByName: HashMap<String, ArrayList<FunSym>> = HashMap<String, ArrayList<FunSym>>()
    // A class with `constructor fun`s: the initializers of its fields are checked (in `checkDefaults`).
    var defaultsState: CheckState = CheckState.Pending
    // A trait: its parameters, and `$fields` and `$init` (null if it has nothing to run).
    val traitParams: ArrayList<VarSym> = ArrayList<VarSym>()
    var traitFields: FunSym? = null
    var traitInit: FunSym? = null
    // A class: the arguments it passes to the traits that take parameters (`: Resource(path)`).
    val traitArgs: HashMap<ClassSym, ArrayList<Expr>> = HashMap<ClassSym, ArrayList<Expr>>()
    // A class: the traits it delegates (`: Reader by r`), as written; `delegatedVia` has, for each trait it forwards (those
    // and the traits they extend), the distinct fields it is reached through. The class stores none of these traits' fields
    // and passes none of their arguments: the delegate owns that state.
    val delegations: ArrayList<DelegationSym> = ArrayList<DelegationSym>()
    val delegatedVia: HashMap<ClassSym, ArrayList<PropSym>> = HashMap<ClassSym, ArrayList<PropSym>>()
    val enumEntries: ArrayList<EnumRef> = ArrayList<EnumRef>()
    val enumEntriesByName: HashMap<String, EnumRef> = HashMap<String, EnumRef>()
    var supertypesResolved: Boolean = false
    var hierarchyResolved: Boolean = false
    // Structs: the layout, and each property's byte offset.
    var structSize: Int = 0
    var structAlign: Int = 1
    // The struct holds references (in its own fields or nested structs), so the GC scans it.
    var structHasRefs: Boolean = false
    // All-zero bytes are a valid value: no non-null reference, here or in a nested non-optional struct.
    var structZeroValid: Boolean = true
    var layout: CheckState = CheckState.Pending
    val structOffsets: ArrayList<Int> = ArrayList<Int>()

    fun isStruct(): Boolean = decl.isStruct
    override fun hashCode(): ULong = id.toULong()

    // Generics: a generic class has one *definition* ClassSym (typeArgs =
    // its own Param types, genericDef = itself), checked and lowered once,
    // and one *instance* ClassSym per other argument list (genericDef = the
    // definition), with substituted member types and no bodies.
    var genericDef: ClassSym? = null
    val typeParams: ArrayList<TypeParamSym> = ArrayList<TypeParamSym>()
    var irRefCache: String = ""
    // Non-generic methods in declaration order (the definition's FunSyms
    // are also `decl.sym`; an instance's are not).
    val declaredFuns: ArrayList<FunSym> = ArrayList<FunSym>()
    // Generic methods' definitions, by name (definitions and non-generic classes).
    // All generic methods' definitions (`genericMethods` has one per name).
    val genericDefs: ArrayList<FunSym> = ArrayList<FunSym>()
    // The virtual generic methods it declares, which have slots like `methods`; on an instance, their signatures
    // under its type arguments.
    val virtualGenerics: ArrayList<FunSym> = ArrayList<FunSym>()
    // The `operator fun equals` that `==` calls on this class (declared or
    // inherited), or null for identity.
    var equality: FunSym? = null

    // `typeArgs` as the IR knows them: error arguments are erased.
    fun runtimeTypeArgs(): ArrayList<SemType> {
        val def = genericDef ?: return typeArgs
        return withoutErrorArgs(typeArgs, def.typeParams)
    }

    fun isInstance(): Boolean = genericDef != null && genericDef !== this
    fun isGenericDef(): Boolean = genericDef === this
    // The name IR function names start with: the template's for generic classes.
    // `[module]` for classes of named modules and std (docs/design/modules.md); "" otherwise.
    var irPrefix: String = ""
    // Set for std classes so their IR names stay stable across source packages
    // (`[std]ArrayList`, built-in `String`/`Any`).
    var irBaseName: String = ""

    fun irBase(): String {
        if (!irBaseName.isEmpty()) return irBaseName
        val gt = genericTemplate
        return irPrefix + (if (gt != null) gt.name else name)
    }

    // Whether this class forwards trait `t` to a field (see `delegatedVia`).
    fun isDelegated(t: ClassSym): Boolean = t in delegatedVia

    // Whether code inside this class sees what `owner` declares `protected`: `owner` itself, or a trait it implements.
    fun seesProtectedOf(owner: ClassSym): Boolean {
        if (this === owner) return true
        if (owner.genericTemplate != null && genericTemplate === owner.genericTemplate) return true
        for (i in allInterfaces) {
            if (i === owner) return true
            if (owner.genericTemplate != null && i.genericTemplate === owner.genericTemplate) return true
        }
        return false
    }
    fun prettyName(): String = if (displayName.isEmpty()) name else displayName
}

class Program {
    val types: TypeContext = TypeContext()
    val file: AstFile = AstFile()
    // Per source file (indexed by file id): its package and imports.
    val files: ArrayList<AstFile> = ArrayList<AstFile>()
    // Modules: names, whether a module sees only its dependencies (false: it
    // sees every module), dependency names, and the module of each file.
    val moduleNames: ArrayList<String> = ArrayList<String>()
    val moduleRestricted: ArrayList<Boolean> = ArrayList<Boolean>()
    val moduleDeps: ArrayList<ArrayList<String>> = ArrayList<ArrayList<String>>()
    val moduleVersions: ArrayList<String> = ArrayList<String>()  // "" if unknown
    // Per source file: its path without directories.
    val fileNames: ArrayList<String> = ArrayList<String>()
    val fileModule: ArrayList<Int> = ArrayList<Int>()
    // Directories stack traces name sources relative to (sourceDisplayName).
    val sourceRoots: ArrayList<String> = ArrayList<String>()

    fun addModule(name: String, restricted: Boolean): Int {
        moduleNames.add(name)
        moduleRestricted.add(restricted)
        moduleDeps.add(ArrayList<String>())
        moduleVersions.add("")
        return moduleNames.size() - 1
    }

    fun moduleIndex(name: String): Int? {
        for (k in 0 until moduleNames.size()) if (moduleNames[k] == name) return k
        return null
    }

    fun moduleOf(fileId: Int): Int = if (fileId in 0..<fileModule.size()) fileModule[fileId] else 0
    var numStdlibFiles: Int = 0
    val globals: ArrayList<GlobalSym> = ArrayList<GlobalSym>()
    val classes: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val funs: ArrayList<FunSym> = ArrayList<FunSym>()
    // std's `Any`, the parent of every class without one, and `anyEquals`.
    var anyClass: ClassSym? = null
    var valueTypeClass: ClassSym? = null
    // std's `Error`, the parent of every error.
    var errorClass: ClassSym? = null
    // std's `Exception` (what `throw` takes), `UnhandledErrorException` (what `try!` throws) and
    // the classes compiled code makes for runtime faults.
    var exceptionClass: ClassSym? = null
    var unhandledErrorClass: ClassSym? = null
    val faultClasses: ArrayList<ClassSym> = ArrayList<ClassSym>()
    // std's `class Int` and the like: they hold the methods of the primitive.
    val primitiveClasses: HashMap<String, ClassSym> = HashMap<String, ClassSym>()
    val primitiveClassList: ArrayList<ClassSym> = ArrayList<ClassSym>()  // in declaration order
    var anyEqualsFn: FunSym? = null
    var stringClass: ClassSym? = null
    var stringEqualsFn: FunSym? = null
    var stringPlusFn: FunSym? = null
    var nextSymId: Int = 1
    // `--emit-module`: lower only this module's declarations (all of them:
    // its users are not known), or null to lower the whole program.
    var emitModule: Int? = null

    // `--external`: a module compiled separately (std, linked as a prebuilt
    // part): checked and traversed, but none of its declarations are lowered.
    var externalModule: Int? = null

    // Whether declarations of `fileId` are lowered into the output.
    fun emits(fileId: Int): Boolean =
        (emitModule == null || moduleOf(fileId) == emitModule) && moduleOf(fileId) != externalModule

    // A tuple's class has no module: every part that uses it emits it, and the
    // linker keeps one copy.
    fun emits(c: ClassSym): Boolean = c.decl.tuple != null || emits(c.fileId)

    // The IR prefix of declarations in module `m`: `[name]`, except for the
    // implicit module `app` (unprefixed, so `main` stays `main`).
    fun irPrefixOfModule(m: Int): String =
        if (m !in 0..<moduleNames.size() || (!moduleRestricted[m] && m != 0)) "" else "[${moduleNames[m]}]"

    fun irPrefixOfFile(fileId: Int): String = irPrefixOfModule(moduleOf(fileId))

    fun allocId(): Int {
        val id = nextSymId
        nextSymId++
        return id
    }

    fun isStdlib(fileId: Int): Boolean = fileId < numStdlibFiles
}
