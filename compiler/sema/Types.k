// Semantic types and symbol tables for the self-hosted kit compiler.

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
    val index: Int,
    val loc: SourceLoc,
    val boundNode: TypeNode?
) {
    var bound: SemType? = null
    override fun hashCode(): ULong = id.toULong()
}

// Types are interned by TypeContext, so equal types are identical objects
// and `===` compares them; `==` is what interning uses to find them.
// `kind` says which type it is; the payload of a compound kind is in the
// subclass for it.
sealed class SemType(val id: Int, val kind: SemTypeKind, val nullable: Boolean) {
    var irCache: String = ""  // irTypeOf(this), computed on first use (types are interned)

    // Same type; compound kinds also compare their payload.
    open operator fun equals(other: SemType): Boolean = kind == other.kind && nullable == other.nullable
    open override fun hashCode(): ULong = kind.ordinal.toULong() * 2uL + (if (nullable) 1uL else 0uL)

    fun isKind(k: SemTypeKind): Boolean = kind == k
    fun isError(): Boolean = kind == SemTypeKind.Error
    fun isNothing(): Boolean = kind == SemTypeKind.Nothing
    fun isUnit(): Boolean = kind == SemTypeKind.Unit

    // Types with arithmetic. The narrow integers (Byte, UByte, Short, UShort)
    // only compare and convert.
    fun isNumeric(): Boolean = isIntegral() || (!nullable && kind == SemTypeKind.Double)

    // Integers with arithmetic and bit operations.
    fun isIntegral(): Boolean = !nullable && when (kind) {
        SemTypeKind.Int, SemTypeKind.Long, SemTypeKind.UInt, SemTypeKind.ULong -> true
        else -> false
    }

    fun isNarrowInt(): Boolean = !nullable && when (kind) {
        SemTypeKind.Byte, SemTypeKind.UByte, SemTypeKind.Short, SemTypeKind.UShort -> true
        else -> false
    }

    fun isInteger(): Boolean = isIntegral() || isNarrowInt()

    fun isUnsigned(): Boolean = when (kind) {
        SemTypeKind.UByte, SemTypeKind.UShort, SemTypeKind.UInt, SemTypeKind.ULong -> true
        else -> false
    }

    fun isPrimitiveKind(): Boolean = when (kind) {
        SemTypeKind.Int, SemTypeKind.Long, SemTypeKind.Double, SemTypeKind.Boolean, SemTypeKind.Byte,
        SemTypeKind.Char, SemTypeKind.UByte, SemTypeKind.Short, SemTypeKind.UShort, SemTypeKind.UInt,
        SemTypeKind.ULong -> true
        else -> false
    }

    open fun isRef(): Boolean = false

    fun isParam(): Boolean = kind == SemTypeKind.Param

    // An unbounded type parameter or its `?`: may be a primitive at run time.
    open fun isOpaqueParam(): Boolean = false

    fun isNullablePrimitive(): Boolean = nullable && isPrimitiveKind()

    // Absence is not a null reference: `Int?`, `P?` of a struct, and `T?` of an unbounded T.
    fun isValueOptional(): Boolean = nullable && (isPrimitiveKind() || kind == SemTypeKind.Struct || isOpaqueParam())

    fun hasValue(): Boolean =
        isPrimitiveKind() || isRef() || kind == SemTypeKind.Param || kind == SemTypeKind.Struct

    // A struct value; `P?` is an optional one, not a struct.
    fun isStruct(): Boolean = kind == SemTypeKind.Struct && !nullable

    // The name without the nullability mark.
    abstract fun baseName(): String

    open fun name(): String = if (nullable) "${baseName()}?" else baseName()
}

// A type without a payload: a primitive, String, null, Unit, Nothing or Error.
class SimpleType(id: Int, kind: SemTypeKind, nullable: Boolean) : SemType(id, kind, nullable) {
    override fun isRef(): Boolean =
        kind == SemTypeKind.String || kind == SemTypeKind.Null || kind == SemTypeKind.Any

    override fun baseName(): String = kind.sourceName

    // `null`'s type is nullable, but its name already says so.
    override fun name(): String =
        if (nullable && kind != SemTypeKind.Null) "${baseName()}?" else baseName()
}

// The type of `a..b`; only for `for` loops and `in` checks.
class RangeType(id: Int, val elem: SemType) : SemType(id, SemTypeKind.Range, false) {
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
// declaration order (null: not a set). A set of one error is that error's class.
class ClassType(id: Int, val cls: ClassSym, nullable: Boolean, val errors: ArrayList<ClassSym>?)
    : SemType(id, SemTypeKind.Class, nullable) {
    // The name of the first `error set` declared with these members, for diagnostics.
    var setName: String = ""

    override operator fun equals(other: SemType): Boolean =
        other is ClassType && cls === other.cls && nullable == other.nullable && sameMembers(other)
    override fun hashCode(): ULong {
        var h = cls.hashCode() * 31uL + (if (nullable) 1uL else 0uL)
        val es = errors
        if (es != null) for (e in es) h = h * 31uL + e.hashCode()
        return h
    }

    private fun sameMembers(other: ClassType): Boolean {
        val a = errors
        val b = other.errors
        if (a == null || b == null) return a == null && b == null
        if (a.size() != b.size()) return false
        for (i in 0 until a.size()) if (a[i] !== b[i]) return false
        return true
    }

    override fun isRef(): Boolean = true
    override fun baseName(): String {
        val es = errors ?: return cls.prettyName()
        if (!setName.isEmpty()) return setName
        return errorListText(es)
    }
}

// `Array<T>`, `ImmutableArray<T>` or `ReadOnlyArray<T>`: one object layout.
// ReadOnly is the supertype of the other two; no object has it as its type.
// A struct: a value type; `P?` is an optional one. Its fields and methods are
// those of `cls`.
class StructType(id: Int, val cls: ClassSym, nullable: Boolean) : SemType(id, SemTypeKind.Struct, nullable) {
    override operator fun equals(other: SemType): Boolean =
        other is StructType && cls === other.cls && nullable == other.nullable
    override fun hashCode(): ULong = cls.hashCode() * 31uL + if (nullable) 8uL else 7uL
    override fun baseName(): String = cls.prettyName()
}

enum class ArrayKind(val typeName: String) {
    Mutable("Array"), Immutable("ImmutableArray"), ReadOnly("ReadOnlyArray")
}

class ArrayType(id: Int, val elem: SemType, val arrayKind: ArrayKind, nullable: Boolean)
    : SemType(id, SemTypeKind.Array, nullable) {
    override operator fun equals(other: SemType): Boolean =
        other is ArrayType && elem === other.elem && arrayKind == other.arrayKind && nullable == other.nullable
    override fun hashCode(): ULong = (elem.hashCode() * 31uL + arrayKind.ordinal.toULong()) * 31uL + (if (nullable) 3uL else 2uL)

    override fun isRef(): Boolean = true

    override fun baseName(): String = "${arrayKind.typeName}<${elem.name()}>"
}

// `errors`: the error type of `(P) -> E!R`, null if the function cannot fail.
class FuncType(id: Int, val params: ArrayList<SemType>, val ret: SemType, nullable: Boolean, val errors: SemType?)
    : SemType(id, SemTypeKind.Func, nullable) {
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
class ParamType(id: Int, val tp: TypeParamSym, nullable: Boolean) : SemType(id, SemTypeKind.Param, nullable) {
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

    private fun internClass(cls: ClassSym, nullable: Boolean, errors: ArrayList<ClassSym>?): SemType =
        intern(ClassType(nextTypeId, cls, nullable, errors))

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

    fun classType(cls: ClassSym): SemType = internClass(cls, false, null)
    fun arrayOf(elem: SemType): SemType = internArray(elem, ArrayKind.Mutable, false)
    fun arrayOfKind(elem: SemType, kind: ArrayKind): SemType = internArray(elem, kind, false)
    fun paramType(tp: TypeParamSym): SemType = internParam(tp, false)
    fun funcType(params: ArrayList<SemType>, ret: SemType): SemType = internFunc(params, ret, false, null)
    fun funcType(params: ArrayList<SemType>, ret: SemType, errors: SemType?): SemType =
        internFunc(params, ret, false, errors)

    // The type of the union of the errors in `members` (not empty), under the
    // root `Error` class `root`: flattened members, no duplicates.
    fun errorSet(root: ClassSym, members: ArrayList<ClassSym>): SemType {
        val sorted = ArrayList<ClassSym>()
        for (m in members) {
            if (m === root) return root.type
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
        if (sorted.size() == 1) return sorted[0].type
        return internClass(root, false, sorted)
    }

    private fun withNullability(t: SemType, nullable: Boolean): SemType {
        if (t.nullable == nullable) return t
        return when (t) {
            is SimpleType -> simple(t.kind, nullable)
            is ClassType -> {
                val r = internClass(t.cls, nullable, t.errors)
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
    val type: SemType,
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
    // A `lateinit var`: stored nullable, checked on every read.
    fun isLateinit(): Boolean {
        val d = decl
        return d != null && d.init == null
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
    val decl: GlobalDecl?,
    val enumOwner: ClassSym?,
    val enumOrdinal: Int,
    val isEnumEntriesArray: Boolean
) {
    var state: CheckState = CheckState.Pending
    // The `error object` this is the singleton of.
    var errorObject: ClassSym? = null
    // The IR name (`[module]pkg.x`, `[module]pkg.Color::Red`); empty: `name`.
    var irName: String = ""
    fun ir(): String = if (irName.isEmpty()) name else irName
    override fun hashCode(): ULong = id.toULong()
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
    if (ags.isEmpty()) return a === b
    if (a.nullable != b.nullable) return false
    if (a is ParamType) {
        if (b !is ParamType) return false
        for (i in 0 until ags.size()) if (ags[i] === a.tp) return i < bs.size() && bs[i] === b.tp
        return a.tp === b.tp
    }
    if (a is ArrayType) {
        return b is ArrayType && a.arrayKind == b.arrayKind && sameTypeUnder(a.elem, ags, b.elem, bs)
    }
    if (a is ClassType) {
        if (b !is ClassType) return false
        if (a.errors != null || b.errors != null) return a === b
        val x = a.cls
        val y = b.cls
        if (x === y && x.typeArgs.isEmpty()) return true
        val xt = x.genericTemplate
        if (xt == null || xt !== y.genericTemplate || x.typeArgs.size() != y.typeArgs.size()) return false
        for (i in 0 until x.typeArgs.size()) if (!sameTypeUnder(x.typeArgs[i], ags, y.typeArgs[i], bs)) return false
        return true
    }
    if (a is FuncType) {
        if (b !is FuncType || a.params.size() != b.params.size() || !(a.errors === b.errors)) return false
        for (i in 0 until a.params.size()) if (!sameTypeUnder(a.params[i], ags, b.params[i], bs)) return false
        return sameTypeUnder(a.ret, ags, b.ret, bs)
    }
    return a === b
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
    val isInitBody: Boolean,
    val isExternal: Boolean,
    val isPrivate: Boolean,
    var isOpen: Boolean,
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
    // Internal vtable key: `name`, or `name$Types` if overloaded; an override
    // takes its base's. Emitted KIR uses the source name plus an open signature.
    var slotName: String = name

    override fun hashCode(): ULong = id.toULong()

    fun isVirtual(): Boolean = isOpen || isAbstract || isOverride

    // The error side, which instances share with their definition.
    fun errorSig(): FunErrors? = if (isInstance && !synthetic) definition().errors else errors

    // Whether calls can return an error. For `!T` this is known only once every
    // body is checked.
    fun isFallible(): Boolean {
        val e = errorSig() ?: return false
        return e.declared != null || e.forced || !e.members.isEmpty()
    }

    // A generic method that is called through a vtable or interface slot.
    fun isGenericVirtual(): Boolean {
        val d = definition()
        val c = d.owner
        return !d.ownTypeParams.isEmpty() && c != null && (c.isInterface || d.isVirtual())
    }

    // The definition of an instance (resolved lazily: an instance can be
    // created before its definition is declared); `this` otherwise.
    fun definition(): FunSym {
        if (!isInstance) return this
        val d = defFun
        if (d != null) return d
        val own = owner
        val def = if (isCtor) own!!.genericDef!!.ctor!!
                  else if (isInitBody) own!!.genericDef!!.initBody!!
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
        if (own != null && own.genericDef != null) out.addAll(own.typeArgs)
        out.addAll(ownTypeArgs)
        return out
    }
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
    val isOpen: Boolean,
    val isAbstract: Boolean,
    val isSealed: Boolean,
    val isEnum: Boolean,
    val fileId: Int
) {
    lateinit var type: SemType
    var typeEnv: HashMap<String, SemType> = HashMap<String, SemType>()
    var parent: ClassSym? = null
    var superArgs: ArrayList<Expr>? = null
    // The built-in root `Error`, and an `error object`'s singleton.
    var isErrorRoot: Boolean = false
    var errorGlobal: GlobalSym? = null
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
    val vtable: ArrayList<VSlotSym> = ArrayList<VSlotSym>()
    val vtableByName: HashMap<String, VSlotSym> = HashMap<String, VSlotSym>()
    var ctor: FunSym? = null
    var initBody: FunSym? = null
    val enumEntries: ArrayList<GlobalSym> = ArrayList<GlobalSym>()
    val enumEntriesByName: HashMap<String, GlobalSym> = HashMap<String, GlobalSym>()
    var entriesGlobal: GlobalSym? = null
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

    fun isInstance(): Boolean = genericDef != null && genericDef !== this
    fun isGenericDef(): Boolean = genericDef === this
    // The name IR function names start with: the template's for generic classes.
    // `[module]` for classes of named modules and std (docs/design/modules.md); "" otherwise.
    var irPrefix: String = ""

    fun irBase(): String {
        val gt = genericTemplate
        return irPrefix + (if (gt != null) gt.name else name)
    }

    fun isInheritable(): Boolean = isOpen || isAbstract || isSealed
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
