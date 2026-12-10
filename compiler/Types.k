// Semantic types and symbol tables for the self-hosted kit compiler.

enum class SemTypeKind {
    Error, Nothing, Unit,
    Int, Long, Double, Boolean, Byte, Char,
    Range, Null, String, Class, Array
}

class SemType(
    val kind: SemTypeKind,
    val elem: SemType?,
    val cls: ClassSym?,
    val nullable: Boolean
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

    fun isRef(): Boolean =
        kind == SemTypeKind.String || kind == SemTypeKind.Class ||
        kind == SemTypeKind.Array || kind == SemTypeKind.Null

    fun isNullablePrimitive(): Boolean = nullable && isPrimitiveKind()

    fun hasValue(): Boolean = (isPrimitiveKind() && !nullable) || isRef()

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
        }
        return if (nullable) base + "?" else base
    }
}

class TypeContext {
    private val all: ArrayList<SemType> = ArrayList<SemType>()

    val errorT: SemType = intern(SemTypeKind.Error, null, null, false)
    val nothingT: SemType = intern(SemTypeKind.Nothing, null, null, false)
    val unitT: SemType = intern(SemTypeKind.Unit, null, null, false)
    val intT: SemType = intern(SemTypeKind.Int, null, null, false)
    val longT: SemType = intern(SemTypeKind.Long, null, null, false)
    val doubleT: SemType = intern(SemTypeKind.Double, null, null, false)
    val boolT: SemType = intern(SemTypeKind.Boolean, null, null, false)
    val byteT: SemType = intern(SemTypeKind.Byte, null, null, false)
    val charT: SemType = intern(SemTypeKind.Char, null, null, false)
    val stringT: SemType = intern(SemTypeKind.String, null, null, false)
    val nullT: SemType = intern(SemTypeKind.Null, null, null, true)

    private fun intern(k: SemTypeKind, elem: SemType?, cls: ClassSym?, nullable: Boolean): SemType {
        for (i in 0 until all.size()) {
            val t = all[i]
            if (t.kind == k && t.elem === elem && t.cls === cls && t.nullable == nullable) return t
        }
        val nt = SemType(k, elem, cls, nullable)
        all.add(nt)
        return nt
    }

    fun rangeOf(elem: SemType): SemType = intern(SemTypeKind.Range, elem, null, false)
    fun classType(cls: ClassSym): SemType = intern(SemTypeKind.Class, null, cls, false)
    fun arrayOf(elem: SemType): SemType = intern(SemTypeKind.Array, elem, null, false)

    fun nullable(t: SemType): SemType = when (t.kind) {
        SemTypeKind.Error, SemTypeKind.Nothing, SemTypeKind.Unit,
        SemTypeKind.Null, SemTypeKind.Range -> t
        else -> intern(t.kind, t.elem, t.cls, true)
    }

    fun nonNull(t: SemType): SemType {
        if (!t.nullable || t.isKind(SemTypeKind.Null)) return t
        return intern(t.kind, t.elem, t.cls, false)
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
)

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

    fun isVirtual(): Boolean = isOpen || isAbstract || isOverride
    fun hashCode(): Int = id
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
    var type: SemType? = null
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

    fun isInheritable(): Boolean = isOpen || isAbstract || isSealed
    fun prettyName(): String = if (displayName.isEmpty()) name else displayName
    fun hashCode(): Int = id
}

class Program {
    val types: TypeContext = TypeContext()
    val file: AstFile = AstFile()
    var numStdlibFiles: Int = 0
    val globals: ArrayList<GlobalSym> = ArrayList<GlobalSym>()
    val classes: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val funs: ArrayList<FunSym> = ArrayList<FunSym>()
    var stringClass: ClassSym? = null
    var stringEqualsFn: FunSym? = null
    var stringPlusFn: FunSym? = null
    var nextSymId: Int = 1

    fun allocId(): Int {
        val id = nextSymId
        nextSymId++
        return id
    }

    fun isStdlib(fileId: Int): Boolean = fileId < numStdlibFiles
}
