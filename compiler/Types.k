// Semantic types and symbol tables for the self-hosted kit compiler.

enum class SemTypeKind {
    Error, Nothing, Unit,
    Int, Long, Double, Boolean, Byte, Char,
    Range, Null, String, Class, Array, Func,
    Param  // a type parameter of a generic class or function (`tp`)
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
    // Used as `T?` somewhere (T? is always a reference, so T cannot be
    // instantiated with a primitive type until nullable primitives are boxed).
    var usedNullable: Boolean = false
    fun hashCode(): Int = id
}

class SemType(
    val id: Int,
    val kind: SemTypeKind,
    val elem: SemType?,
    val cls: ClassSym?,
    val nullable: Boolean,
    val tp: TypeParamSym?,
    val fnParams: ArrayList<SemType>?
) {
    var irCache: String = ""  // irTypeOf(this), computed on first use (types are interned)

    fun isKind(k: SemTypeKind): Boolean = kind == k
    fun isError(): Boolean = kind == SemTypeKind.Error
    fun isNothing(): Boolean = kind == SemTypeKind.Nothing
    fun isUnit(): Boolean = kind == SemTypeKind.Unit

    fun isNumeric(): Boolean =
        !nullable && (kind == SemTypeKind.Int || kind == SemTypeKind.Long || kind == SemTypeKind.Double)

    fun isIntegral(): Boolean =
        !nullable && (kind == SemTypeKind.Int || kind == SemTypeKind.Long)

    fun isPrimitiveKind(): Boolean =
        kind == SemTypeKind.Int || kind == SemTypeKind.Long || kind == SemTypeKind.Double ||
        kind == SemTypeKind.Boolean || kind == SemTypeKind.Byte || kind == SemTypeKind.Char

    // A type parameter is known to be a reference if nullable (`T?`) or bounded.
    fun isRef(): Boolean =
        kind == SemTypeKind.String || kind == SemTypeKind.Class ||
        kind == SemTypeKind.Array || kind == SemTypeKind.Func || kind == SemTypeKind.Null ||
        (kind == SemTypeKind.Param && (nullable || tp!!.bound != null))

    fun isParam(): Boolean = kind == SemTypeKind.Param

    // An unbounded, non-null type parameter: may be a primitive at run time.
    fun isOpaqueParam(): Boolean = kind == SemTypeKind.Param && !nullable && tp!!.bound == null

    fun isNullablePrimitive(): Boolean = nullable && isPrimitiveKind()

    fun hasValue(): Boolean = (isPrimitiveKind() && !nullable) || isRef() || kind == SemTypeKind.Param

    fun name(): String {
        val base = when (kind) {
            SemTypeKind.Error -> return "<error>"
            SemTypeKind.Nothing -> return "Nothing"
            SemTypeKind.Unit -> return "Unit"
            SemTypeKind.Null -> return "Nothing?"
            SemTypeKind.Int -> "Int"
            SemTypeKind.Long -> "Long"
            SemTypeKind.Double -> "Double"
            SemTypeKind.Boolean -> "Boolean"
            SemTypeKind.Byte -> "Byte"
            SemTypeKind.Char -> "Char"
            SemTypeKind.String -> "String"
            SemTypeKind.Range -> {
                val e = elem
                if (e != null && e.isKind(SemTypeKind.Long)) return "LongRange"
                if (e != null && e.isKind(SemTypeKind.Char)) return "CharRange"
                return "IntRange"
            }
            SemTypeKind.Class -> {
                val c = cls
                if (c != null) c.prettyName() else "?"
            }
            SemTypeKind.Array -> {
                val e = elem!!
                if (e.isPrimitiveKind() && !e.nullable) e.name() + "Array"
                else "Array<" + e.name() + ">"
            }
            SemTypeKind.Func -> {
                val sb = StringBuilder()
                sb.append("(")
                val ps = fnParams!!
                for (i in 0 until ps.size()) {
                    if (i > 0) sb.append(", ")
                    sb.append(ps[i].name())
                }
                sb.append(") -> ")
                sb.append(elem!!.name())
                sb.toString()
            }
            SemTypeKind.Param -> tp!!.name
        }
        return if (!nullable) base
               else if (kind == SemTypeKind.Func) "(" + base + ")?"
               else base + "?"
    }
}

class TypeContext {
    private var nextTypeId: Int = 1
    private val all: ArrayList<SemType> = ArrayList<SemType>()
    private val funcCache: HashMap<String, SemType> = HashMap<String, SemType>()

    val errorT: SemType = intern(SemTypeKind.Error, null, null, false, null)
    val nothingT: SemType = intern(SemTypeKind.Nothing, null, null, false, null)
    val unitT: SemType = intern(SemTypeKind.Unit, null, null, false, null)
    val intT: SemType = intern(SemTypeKind.Int, null, null, false, null)
    val longT: SemType = intern(SemTypeKind.Long, null, null, false, null)
    val doubleT: SemType = intern(SemTypeKind.Double, null, null, false, null)
    val boolT: SemType = intern(SemTypeKind.Boolean, null, null, false, null)
    val byteT: SemType = intern(SemTypeKind.Byte, null, null, false, null)
    val charT: SemType = intern(SemTypeKind.Char, null, null, false, null)
    val stringT: SemType = intern(SemTypeKind.String, null, null, false, null)
    val nullT: SemType = intern(SemTypeKind.Null, null, null, true, null)

    private fun intern(k: SemTypeKind, elem: SemType?, cls: ClassSym?, nullable: Boolean, tp: TypeParamSym?): SemType {
        for (i in 0 until all.size()) {
            val t = all[i]
            if (t.kind == k && t.elem === elem && t.cls === cls && t.nullable == nullable && t.tp === tp) return t
        }
        val id = nextTypeId
        nextTypeId++
        val nt = SemType(id, k, elem, cls, nullable, tp, null)
        all.add(nt)
        return nt
    }

    private fun internFunc(params: ArrayList<SemType>, ret: SemType, nullable: Boolean): SemType {
        val sb = StringBuilder()
        sb.append(if (nullable) "F?:" else "F:")
        for (i in 0 until params.size()) {
            if (i > 0) sb.append(",")
            sb.append(intToString(params[i].id))
        }
        sb.append("->")
        sb.append(intToString(ret.id))
        val key = sb.toString()
        val cached = funcCache[key]
        if (cached != null) return cached
        val pCopy = ArrayList<SemType>()
        pCopy.addAll(params)
        val id = nextTypeId
        nextTypeId++
        val nt = SemType(id, SemTypeKind.Func, ret, null, nullable, null, pCopy)
        funcCache[key] = nt
        return nt
    }

    fun rangeOf(elem: SemType): SemType = intern(SemTypeKind.Range, elem, null, false, null)
    fun classType(cls: ClassSym): SemType = intern(SemTypeKind.Class, null, cls, false, null)
    fun arrayOf(elem: SemType): SemType = intern(SemTypeKind.Array, elem, null, false, null)
    fun paramType(tp: TypeParamSym): SemType = intern(SemTypeKind.Param, null, null, false, tp)
    fun funcType(params: ArrayList<SemType>, ret: SemType): SemType = internFunc(params, ret, false)

    fun nullable(t: SemType): SemType = when (t.kind) {
        SemTypeKind.Error, SemTypeKind.Nothing, SemTypeKind.Unit,
        SemTypeKind.Null, SemTypeKind.Range -> t
        SemTypeKind.Func -> if (t.nullable) t else internFunc(t.fnParams!!, t.elem!!, true)
        else -> intern(t.kind, t.elem, t.cls, true, t.tp)
    }

    fun nonNull(t: SemType): SemType {
        if (!t.nullable || t.isKind(SemTypeKind.Null)) return t
        if (t.kind == SemTypeKind.Func) return internFunc(t.fnParams!!, t.elem!!, false)
        return intern(t.kind, t.elem, t.cls, false, t.tp)
    }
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
    fun hashCode(): Int = id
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
    // The IR name (`[module]pkg.x`, `[module]pkg.Color::Red`); empty: `name`.
    var irName: String = ""
    fun ir(): String = if (irName.isEmpty()) name else irName
    fun hashCode(): Int = id
}

class VSlotSym(
    val name: String,
    val decl: FunSym,
    var impl: FunSym
)

class FunSym(
    val id: Int,
    val name: String,
    val irName: String,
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
    var ret: SemType? = null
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

    fun isVirtual(): Boolean = isOpen || isAbstract || isOverride
    fun hashCode(): Int = id

    // The definition of an instance (resolved lazily: an instance can be
    // created before its definition is declared); `this` otherwise.
    fun definition(): FunSym {
        if (!isInstance) return this
        val d = defFun
        if (d != null) return d
        val own = owner
        val def = if (isCtor) own!!.genericDef!!.ctor!!
                  else if (isInitBody) own!!.genericDef!!.initBody!!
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
    val interfaces: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val allInterfaces: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val sealedSubclasses: ArrayList<ClassSym> = ArrayList<ClassSym>()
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
    // Generics: a generic class has one *definition* ClassSym (typeArgs =
    // its own Param types, genericDef = itself), checked and lowered once,
    // and one *instance* ClassSym per other argument list (genericDef = the
    // definition), with substituted member types and no bodies.
    var genericDef: ClassSym? = null
    val typeParams: ArrayList<TypeParamSym> = ArrayList<TypeParamSym>()
    var instKey: String = ""
    var irRefCache: String = ""
    // Non-generic methods in declaration order (the definition's FunSyms
    // are also `decl.sym`; an instance's are not).
    val declaredFuns: ArrayList<FunSym> = ArrayList<FunSym>()
    // Generic methods' definitions, by name (definitions and non-generic classes).
    val genericMethodDefs: HashMap<String, FunSym> = HashMap<String, FunSym>()
    // hashOf's method for this class (a non-private `hashCode(): Int`), for
    // its `hash` hook; set when generic code hashes (Program.usesHashT).
    var hashCodeFn: FunSym? = null

    fun isInstance(): Boolean = genericDef != null && genericDef !== this
    fun isGenericDef(): Boolean = genericDef === this
    // The name IR function names start with: the template's for generic classes.
    // `[module]` for classes of named modules and std (docs/modules.md); "" otherwise.
    var irPrefix: String = ""

    fun irBase(): String {
        val gt = genericTemplate
        return irPrefix + (if (gt != null) gt.name else name)
    }

    fun isInheritable(): Boolean = isOpen || isAbstract || isSealed
    fun prettyName(): String = if (displayName.isEmpty()) name else displayName
    fun hashCode(): Int = id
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
    val fileModule: ArrayList<Int> = ArrayList<Int>()

    fun addModule(name: String, restricted: Boolean): Int {
        moduleNames.add(name)
        moduleRestricted.add(restricted)
        moduleDeps.add(ArrayList<String>())
        return moduleNames.size() - 1
    }

    fun moduleIndex(name: String): Int {
        for (k in 0 until moduleNames.size()) if (moduleNames[k] == name) return k
        return -1
    }

    fun moduleOf(fileId: Int): Int = if (fileId >= 0 && fileId < fileModule.size()) fileModule[fileId] else 0
    var numStdlibFiles: Int = 0
    val globals: ArrayList<GlobalSym> = ArrayList<GlobalSym>()
    val classes: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val funs: ArrayList<FunSym> = ArrayList<FunSym>()
    // Generic code compares / hashes type-parameter values (eq.t / hash.t):
    // classes then get equals / hash hooks.
    var usesEqT: Boolean = false
    var usesHashT: Boolean = false
    var stringClass: ClassSym? = null
    var stringEqualsFn: FunSym? = null
    var stringPlusFn: FunSym? = null
    var nextSymId: Int = 1
    // `--emit-module`: lower only this module's declarations (all of them:
    // its users are not known), or -1 to lower the whole program.
    var emitModule: Int = -1

    // `--external`: a module compiled separately (std, linked as a prebuilt
    // part): checked and traversed, but none of its declarations are lowered.
    var externalModule: Int = -1

    // Whether declarations of `fileId` are lowered into the output.
    fun emits(fileId: Int): Boolean =
        (emitModule < 0 || moduleOf(fileId) == emitModule) && moduleOf(fileId) != externalModule

    // The IR prefix of declarations in module `m`: `[name]`, except for the
    // implicit module `app` (unprefixed, so `main` stays `main`).
    fun irPrefixOfModule(m: Int): String =
        if (m < 0 || m >= moduleNames.size() || (!moduleRestricted[m] && m != 0)) "" else "[" + moduleNames[m] + "]"

    fun irPrefixOfFile(fileId: Int): String = irPrefixOfModule(moduleOf(fileId))

    fun allocId(): Int {
        val id = nextSymId
        nextSymId++
        return id
    }

    fun isStdlib(fileId: Int): Boolean = fileId < numStdlibFiles
}
