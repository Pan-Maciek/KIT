// IR data structures, reachability tree-shaking, and canonical .kir printer.

// IR type of a value of type `t`. Nullability is precise: `Foo?` is
// `ref<Foo?>`, `Foo` is `ref<Foo>`, `Array<Foo?>` is `ref<Array<Foo?>>`.

import kit.collection.*
import kit.core.*

fun irTypeOf(t: SemType): String {
    if (t.irCache.isEmpty()) t.irCache = computeIrType(t, null).render()
    return t.irCache
}

internal fun computeIrType(t: SemType, tps: ArrayList<TypeParamSym>?): IrType = when (t.kind) {
    SemTypeKind.Int, SemTypeKind.Char, SemTypeKind.Byte, SemTypeKind.Long, SemTypeKind.UByte,
    SemTypeKind.Short, SemTypeKind.UShort, SemTypeKind.UInt, SemTypeKind.ULong,
    SemTypeKind.Double, SemTypeKind.Boolean -> IrNamed(t.kind.irName, t.nullable)
    SemTypeKind.String, SemTypeKind.Class, SemTypeKind.Array, SemTypeKind.Func,
    SemTypeKind.Any -> IrRefType(irInnerTypeIn(t, tps), false)
    SemTypeKind.Null -> IrRefType(null, true)
    SemTypeKind.Struct -> irInnerTypeIn(t, tps)
    SemTypeKind.Param -> IrParamType(paramIrName(t as ParamType, tps), t.nullable)
    else -> IrNamed("void", false)
}

// The name of a type parameter: its own name in closed types. An open
// signature names the declaration's parameters by name when they belong to
// `tps`, and by index otherwise (structured linking L1).
private fun paramIrName(t: ParamType, tps: ArrayList<TypeParamSym>?): String {
    if (tps == null) return t.baseName()
    for (i in 0 until tps.size()) if (tps[i] === t.tp) return t.tp.name
    return stringOf(t.tp.index)
}

// The IR spelling of class `c` in operands and types: `Box`, `Box<T>`, `Map<String, i32>`.
fun classIrRef(c: ClassSym): String {
    if (!c.irRefCache.isEmpty()) return c.irRefCache
    c.irRefCache = irClassName(c).render()
    return c.irRefCache
}

// `<a, b>` for IR type arguments (empty for none). Char stays `char`: it
// widens to i32 for arithmetic but has distinct declaration and array identity.
fun irTypeArgs(args: ArrayList<SemType>): String = IrQualName("", irTypeArgsValue(args)).render()

// The IR types of type arguments, in order.
fun irTypeArgsValue(args: ArrayList<SemType>): ArrayList<IrType> {
    val out = ArrayList<IrType>()
    for (a in args) out.add(irInnerType(a))
    return out
}

// `void` for Unit and Nothing, else the inner type.
private fun irRegTypeIn(t: SemType, tps: ArrayList<TypeParamSym>?): IrType = when (t.kind) {
    SemTypeKind.Unit, SemTypeKind.Nothing -> IrNamed("void", false)
    else -> irInnerTypeIn(t, tps)
}

// The non-null IR type of an array of `elem`.
fun irArrayOf(elem: SemType, kind: ArrayKind): String =
    IrRefType(IrArrayType(kind.typeName, irInnerType(elem), false), false).render()

// Spelling of `t` inside ref<...> (with its `?`), e.g. "Foo?", "Array<u8>", "Array<String?>".
fun irArrayInner(t: SemType): String = irInnerType(t).render()

// The IR type of `t` inside ref<...>, as a struct field, or as an element.
fun irInnerType(t: SemType): IrType = irInnerTypeIn(t, null)

// Type arguments of an open signature or closed type, in order.
internal fun irTypeArgsIn(args: ArrayList<SemType>, tps: ArrayList<TypeParamSym>?): ArrayList<IrType> {
    val out = ArrayList<IrType>()
    for (a in args) out.add(irInnerTypeIn(a, tps))
    return out
}

// Nullability shows as `?` on the name.
internal fun irInnerTypeIn(t: SemType, tps: ArrayList<TypeParamSym>?): IrType {
    if (t.kind == SemTypeKind.Null) return IrRefType(null, true)
    val flag = t.nullable
    return when (t) {
        is ClassType -> IrNamed(
            if (tps == null) classIrRef(t.cls) else IrQualName(t.cls.irBase(), irTypeArgsIn(t.cls.runtimeTypeArgs(), tps)).render(),
            flag
        )
        is ParamType -> IrParamType(paramIrName(t, tps), flag)
        is StructType -> IrStructType(
            if (tps == null) classIrRef(t.cls) else IrQualName(t.cls.irBase(), irTypeArgsIn(t.cls.runtimeTypeArgs(), tps)).render(),
            flag
        )
        is ArrayType -> IrArrayType(t.arrayKind.typeName, irInnerTypeIn(t.elem, tps), flag)
        is FuncType -> {
            val params = ArrayList<IrType>()
            for (p in t.params) params.add(irRegTypeIn(p, tps))
            IrFuncType(params, irRegTypeIn(t.ret, tps), flag, t.errors != null)
        }
        is RangeType -> IrNamed("void", flag)
        is SimpleType -> IrNamed(t.kind.irName, flag)
    }
}

// The IR type of a value of type `t` under the open signature `tps`.
internal fun openIrTypeOf(t: SemType, tps: ArrayList<TypeParamSym>): String = openIrTypeValue(t, tps).render()

internal fun openIrTypeValue(t: SemType, tps: ArrayList<TypeParamSym>): IrType = computeIrType(t, tps)

// True for the nullable types `ref?`, `ref<...?>` and `T?`.
fun irIsNullable(t: String): Boolean =
    t.length >= 2 && (t.endsWith("?") || (t.length >= 4 && t.endsWith("?>")))

// `i32?` and friends, `struct<P>?` and `#T?`: handled with the `opt.*` ops (docs/internals/ir.md
// "Optional values"). A bounded `#T?` is a reference, which those ops accept too.
fun irIsOptional(t: String): Boolean =
    t.endsWith("?") && (t.startsWith("#") || t.startsWith("struct<") || isIrPrimitive(t.substring(0, t.length - 1)))

// True for an IR type parameter name (not a primitive or ref type).
fun irIsParam(t: String): Boolean =
    !t.isEmpty() && !isIrPrimitive(t) && !irIsOptional(t) && t != "void" && !t.startsWith("ref")

internal fun isIrPrimitive(t: String): Boolean = when (t) {
    "i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64", "f64", "bool", "char" -> true
    else -> false
}

// True for the non-null ref types `ref` and `ref<...>` without a trailing `?`,
// and non-null type parameters (`T`: a `T?` value goes into it with `nonnull`).
fun irIsNonNullRef(t: String): Boolean = (t == "ref" || t.startsWith("ref<") || irIsParam(t)) && !irIsNullable(t)

// The non-null twin of an IR type: ref<Foo?> -> ref<Foo>, ref? -> ref, T? -> T,
// i32? -> i32; others unchanged.
fun irNonNull(t: String): String {
    if (t == "ref?") return "ref"
    if (t.endsWith("?>")) return "${t.substring(0, t.length - 2)}>"
    if (t.endsWith("?") && (irIsParam(t) || irIsOptional(t))) return t.substring(0, t.length - 1)
    return t
}

fun storageSuffix(storageType: String): String = when (storageType) {
    "i8" -> "i8"
    "u8" -> "u8"
    "i16" -> "i16"
    "u16" -> "u16"
    "i32", "u32", "char" -> "i32"
    "i64", "u64" -> "i64"
    "f64" -> "f64"
    "bool" -> "bool"
    else -> if (storageType.startsWith("struct<") || irIsOptional(storageType)) "t" else "ref"
}

fun irArrayElemStorage(t: SemType): String {
    val e = (t as ArrayType).elem
    return irTypeOf(e)
}

// The op suffix for storage of type `t`: `.t` for an unbounded type
// parameter or its `?` (the width depends on the instantiation), `.ref` for a
// bounded one.
fun storageSuffixOf(t: SemType): String {
    if (t.isParam()) return if (t.isOpaqueParam()) "t" else "ref"
    return storageSuffix(irTypeOf(t))
}

fun encodeIrString(s: String): String {
    val sb = StringBuilder()
    sb.append('"')
    val hex = "0123456789abcdef"
    for (i in 0 until s.length) {
        val u = s.byteAt(i).toInt()
        if (u == '"'.code) sb.append("\\\"")
        else if (u == '\\'.code) sb.append("\\\\")
        else if (u == '\n'.code) sb.append("\\n")
        else if (u == '\t'.code) sb.append("\\t")
        else if (u < ' '.code || u == 127) {
            sb.append("\\x")
            sb.appendByte(hex.byteAt((u ushr 4) and 0xF))
            sb.appendByte(hex.byteAt(u and 0xF))
        } else {
            sb.appendByte(u.toUByte())
        }
    }
    sb.append('"')
    return sb.toString()
}

// `init`: the function that initializes the global lazily ("" for none).
// `meta`: the `meta` line before a declaration (docs/internals/ir.md "Modules and
// metadata"), "" for a public source declaration.
class IrGlobal(val name: String, val type: IrType, val init: IrCallTarget?) {
    var meta: IrMeta = publicMeta()
}

class IrField(val name: String, val type: IrType, val readonly: Boolean) {
    var meta: IrMeta = publicMeta()
    // The class's dynamic trailing inline array (docs/design/inline-fields.md): `type` is a primitive-element
    // `Array` or `ImmutableArray`, but its elements live in the object itself, after the fixed fields.
    var inlineArray: Boolean = false
}

// `field name: type at offset`, with its own `meta` line.
class IrStructField(val name: String, val type: IrType, val offset: Int) {
    var meta: IrMeta = publicMeta()
}

// `equals` and `hash` name the struct's own equality and hashing functions, if custom.
class IrStruct(val name: String, val size: Int, val align: Int) {
    var meta: IrMeta = publicMeta()
    // A generic struct's parameters (`struct Pair<#A, #B>`): laid out per instantiation, size, align and offsets 0.
    var typeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()
    val fields: ArrayList<IrStructField> = ArrayList<IrStructField>()
    var equals: IrCallTarget? = null
    var hash: IrCallTarget? = null
}

class IrVMethod(
    val name: String,
    val params: ArrayList<IrType>,
    val ret: IrType,
    val impl: IrCallTarget?
) {
    var meta: IrMeta = publicMeta()
    // A generic method's own type parameters (`params` and `ret` name them).
    var typeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()
    // The slot and its implementations may return an error value.
    var fallible: Boolean = false
}

// `override Base::name[sig] = impl`: a superclass slot (named by its declaring
// class, name and open signature) that the class reimplements.
class IrOverride(
    val cls: String,
    val name: String,
    val sig: IrSignature,
    val impl: IrCallTarget?
)

// `implement Iface::name[sig] = impl` under an `iface Iface` line.
class IrIfaceEntry(
    val name: String,
    val sig: IrSignature,
    val impl: IrCallTarget?
)

class IrIfaceImpl(val iface: IrQualName) {
    val entries: ArrayList<IrIfaceEntry> = ArrayList<IrIfaceEntry>()
}

// `name` and `parent` include type parameters / arguments (`Box<T>`,
// `Box<i32>`), as do the super-interface and iface entries.
class IrClass(
    val name: String,
    val isInterface: Boolean,
    val isAbstract: Boolean,
    val parent: IrQualName?
) {
    var typeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()
    var meta: IrMeta = publicMeta()
    val superInterfaces: ArrayList<IrQualName> = ArrayList<IrQualName>()
    val fields: ArrayList<IrField> = ArrayList<IrField>()
    // Virtual methods are declared and overridden; the linker numbers the slots.
    val vdecls: ArrayList<IrVMethod> = ArrayList<IrVMethod>()
    val overrides: ArrayList<IrOverride> = ArrayList<IrOverride>()
    val ifaceImpls: ArrayList<IrIfaceImpl> = ArrayList<IrIfaceImpl>()
    // A box (`box TYPE FIELD`): the struct or primitive it holds in its field `boxField`.
    var boxOf: IrType? = null
    var boxField: String = ""
    // An immortal class (`immortal N [init F]`): the number of instances (0: a normal class) and the function that
    // initializes them on first access.
    var immortalCount: Int = 0
    var immortalInit: IrCallTarget? = null
}

// A type parameter of a declaration: `#T`, `#U: ref<Foo>`, or `this #T` when the
// receiver binds it.
class IrTypeParam(val name: String, val bound: IrType?, val isThis: Boolean)

// The type parameters of `tps`; the first `numThis` are bound by the receiver.
fun irTypeParams(tps: ArrayList<TypeParamSym>, numThis: Int): ArrayList<IrTypeParam> {
    val out = ArrayList<IrTypeParam>()
    for (i in 0 until tps.size()) {
        if (tps[i].isError) continue  // erased to `Error`
        val b = tps[i].bound
        out.add(IrTypeParam(tps[i].name, if (b != null) irTypeValueOf(b) else null, i < numThis))
    }
    return out
}

// `<this #T, #U: ref<Foo>>`, empty for none.
fun renderIrTypeParams(tps: ArrayList<IrTypeParam>): String {
    if (tps.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("<")
    for (i in 0 until tps.size()) {
        if (i > 0) sb.append(", ")
        if (tps[i].isThis) sb.append("this ")
        sb.append("#${tps[i].name}")
        val b = tps[i].bound
        if (b != null) {
            sb.append(": ")
            sb.append(b.render())
        }
    }
    sb.append(">")
    return sb.toString()
}

// Who can use a declaration; the ordinal is its code in the image (ir.h Visibility).
enum class Visibility(val text: String) { Public("public"), Internal("internal"), Private("private") }

// Why the compiler generated a declaration; the ordinal is its code in the image
// (ir.h GeneratedKind). `Source` is one written by hand.
enum class GeneratedKind(val text: String) {
    Source(""), Tuple("tuple"), Cell("cell"), Lambda("lambda"), StructBox("structBox"),
    StructMethod("structMethod"), StructEquals("structEquals"), StructHash("structHash"),
    EqualityDispatch("equalityDispatch"), GlobalInit("globalInit"),
    // Appended: the code of an image written before these existed does not use them.
    TraitGetter("traitGetter"), TraitSetter("traitSetter"), TraitInit("traitInit")
}

// A declaration's metadata: visibility, the generated kind, and for generated
// declarations the owner and, for a file-private one, its file.
class IrMeta(val visibility: Visibility, val kind: GeneratedKind, val owner: String, val file: String) {
    // True for a public source declaration, which has no `meta` line.
    fun isEmpty(): Boolean =
        visibility == Visibility.Public && kind == GeneratedKind.Source && owner.isEmpty() && file.isEmpty()

    fun render(): String {
        if (isEmpty()) return ""
        val sb = StringBuilder()
        sb.append("meta ").append(visibility.text)
        if (kind != GeneratedKind.Source) sb.append(" ").append(kind.text)
        if (!owner.isEmpty()) sb.append(" owner ").append(encodeIrString(owner))
        if (!file.isEmpty()) sb.append(" file ").append(encodeIrString(file))
        return sb.toString()
    }
}

// The metadata of a public source declaration.
fun publicMeta(): IrMeta = IrMeta(Visibility.Public, GeneratedKind.Source, "", "")

// A `module name version [deps a, b] [implicit]` line.
class IrModuleDecl(val name: String, val version: String, val deps: ArrayList<String>, val implicit: Boolean) {
    fun render(): String {
        val sb = StringBuilder()
        sb.append("module ").append(encodeIrString(name))
        sb.append(" ").append(encodeIrString(version))
        for (i in 0 until deps.size()) {
            sb.append(if (i == 0) " deps " else ", ").append(encodeIrString(deps[i]))
        }
        if (implicit) sb.append(" implicit")
        return sb.toString()
    }
}

class IrReg(val name: String, val type: IrType)

class IrBlock(val label: String) {
    val instrs: ArrayList<IrInstr> = ArrayList<IrInstr>()
    var terminated: Boolean = false

    fun add(instr: IrInstr) {
        instrs.add(instr)
    }
}

// A cold exception handler of a function: exceptions that are instances of `catchClass`, raised in blocks
// firstLabel..lastLabel (inclusive, in final block order), continue at handlerLabel with the object in exReg.
// A function lists inner handlers first.
class IrHandler(
    val catchClass: String,
    val firstLabel: String,
    val lastLabel: String,
    val handlerLabel: String,
    val exReg: String
) {
    fun render(): String = "catch $catchClass [$firstLabel, $lastLabel] -> $handlerLabel(%$exReg)"
}

class IrFunction(
    val name: String,
    val ret: IrType,
    val isExtern: Boolean
) {
    var typeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()
    var meta: IrMeta = publicMeta()
    var native: String = ""  // extern: the runtime's name for it, if not `name`
    var fallible: Boolean = false  // may return an error value (`ret.err`); printed `: !R`
    val params: ArrayList<IrReg> = ArrayList<IrReg>()
    val captures: ArrayList<IrType> = ArrayList<IrType>()
    val locals: ArrayList<IrReg> = ArrayList<IrReg>()
    val blocks: ArrayList<IrBlock> = ArrayList<IrBlock>()
    val entryPrefix: ArrayList<IrInstr> = ArrayList<IrInstr>()
    val handlers: ArrayList<IrHandler> = ArrayList<IrHandler>()
}

class IrModule {
    var entry: IrCallTarget? = null
    val modules: ArrayList<IrModuleDecl> = ArrayList<IrModuleDecl>()
    val globals: ArrayList<IrGlobal> = ArrayList<IrGlobal>()
    val classes: ArrayList<IrClass> = ArrayList<IrClass>()
    val structs: ArrayList<IrStruct> = ArrayList<IrStruct>()
    val functions: ArrayList<IrFunction> = ArrayList<IrFunction>()

    fun printToString(): String {
        val sb = StringBuilder()
        var first = true
        for (line in modules) {
            sb.appendLine(line.render())
            first = false
        }
        val entryTarget = entry
        if (entryTarget != null) {
            sb.append("entry ")
            sb.appendLine(entryTarget.render())
            first = false
        }
        if (!globals.isEmpty()) {
            for (g in globals) {
                if (!g.meta.isEmpty()) sb.appendLine(g.meta.render())
                sb.append("global ")
                sb.append(g.name)
                sb.append(": ")
                val gi = g.init
                if (gi == null) {
                    sb.appendLine(g.type.render())
                } else {
                    sb.append(g.type.render())
                    sb.append(" init ")
                    sb.appendLine(gi.render())
                }
            }
            first = false
        }
        for (st in structs) {
            if (!first) sb.append('\n')
            first = false
            if (!st.meta.isEmpty()) sb.appendLine(st.meta.render())
            val generic = !st.typeParams.isEmpty()  // laid out per instantiation
            if (generic) sb.appendLine("struct ${st.name}${renderIrTypeParams(st.typeParams)}")
            else sb.appendLine("struct ${st.name} size ${st.size} align ${st.align}")
            for (f in st.fields) {
                if (!f.meta.isEmpty()) sb.appendLine("  ${f.meta.render()}")
                if (generic) sb.appendLine("  field ${f.name}: ${f.type.render()}")
                else sb.appendLine("  field ${f.name}: ${f.type.render()} at ${f.offset}")
            }
            val se = st.equals
            if (se != null) sb.appendLine("  equals ${se.render()}")
            val sh = st.hash
            if (sh != null) sb.appendLine("  hash ${sh.render()}")
            sb.appendLine("end")
        }
        for (c in classes) {
            if (!first) sb.append('\n')
            first = false
            printClass(sb, c)
        }
        for (fn in functions) {
            if (!first) sb.append('\n')
            first = false
            printFunction(sb, fn)
        }
        return sb.toString()
    }

    private fun printClass(sb: StringBuilder, c: IrClass) {
        if (!c.meta.isEmpty()) sb.appendLine(c.meta.render())
        if (c.isInterface) {
            sb.append("interface ")
            sb.append(c.name)
            sb.append(renderIrTypeParams(c.typeParams))
            if (!c.superInterfaces.isEmpty()) {
                sb.append(" extends ")
                for (i in 0 until c.superInterfaces.size()) {
                    if (i > 0) sb.append(", ")
                    sb.append(c.superInterfaces[i].render())
                }
            }
        } else {
            if (c.isAbstract) sb.append("abstract class ")
            else sb.append("class ")
            sb.append(c.name)
            sb.append(renderIrTypeParams(c.typeParams))
            val cp = c.parent
            if (cp != null) {
                sb.append(" extends ")
                sb.append(cp.render())
            }
        }
        if (c.immortalCount > 0) {
            sb.append(" immortal ${c.immortalCount}")
            val init = c.immortalInit
            if (init != null) sb.append(" init ${init.render()}")
        }
        sb.append('\n')
        val bo = c.boxOf
        if (bo != null) sb.appendLine("  box ${bo.render()} ${c.boxField}")
        for (f in c.fields) {
            if (!f.meta.isEmpty()) sb.appendLine("  ${f.meta.render()}")
            sb.append("  field ")
            sb.append(f.name)
            sb.append(": ")
            sb.append(f.type.render())
            if (f.readonly) sb.append(" readonly")
            if (f.inlineArray) sb.append(" inline")
            sb.append('\n')
        }
        for (vm in c.vdecls) {
            if (!vm.meta.isEmpty()) sb.appendLine("  ${vm.meta.render()}")
            sb.append("  virtual ")
            sb.append(vm.name)
            if (!vm.typeParams.isEmpty()) {
                sb.append("<")
                for (i in 0 until vm.typeParams.size()) {
                    if (i > 0) sb.append(", ")
                    val tp = vm.typeParams[i]
                    sb.append("#${tp.name}")
                    val b = tp.bound
                    if (b != null) sb.append(": ${b.render()}")
                }
                sb.append(">")
            }
            sb.append("(")
            for (i in 0 until vm.params.size()) {
                if (i > 0) sb.append(", ")
                sb.append(vm.params[i].render())
            }
            sb.append(")")
            if (vm.fallible || vm.ret.render() != "void") {
                sb.append(": ")
                if (vm.fallible) sb.append("!")
                sb.append(vm.ret.render())
            }
            val vi = vm.impl
            if (vi != null) {
                sb.append(" = ")
                sb.append(vi.render())
            }
            sb.append('\n')
        }
        for (ov in c.overrides) {
            sb.append("  override ")
            sb.append(ov.cls)
            sb.append("::")
            sb.append(ov.name)
            sb.append(ov.sig.render())
            val oi = ov.impl
            if (oi != null) {
                sb.append(" = ")
                sb.append(oi.render())
            }
            sb.append('\n')
        }
        for (ii in c.ifaceImpls) {
            sb.append("  iface ")
            sb.appendLine(ii.iface.render())
            for (e in ii.entries) {
                sb.append("  implement ")
                sb.append(ii.iface.render())
                sb.append("::")
                sb.append(e.name)
                sb.append(e.sig.render())
                val ei = e.impl
                if (ei != null) {
                    sb.append(" = ")
                    sb.append(ei.render())
                }
                sb.append('\n')
            }
        }
        sb.appendLine("end")
    }

    private fun printFunction(sb: StringBuilder, fn: IrFunction) {
        if (!fn.meta.isEmpty()) sb.appendLine(fn.meta.render())
        if (!fn.native.isEmpty()) sb.appendLine("native ${fn.native}")
        if (fn.isExtern) sb.append("extern fun ")
        else sb.append("fun ")
        sb.append(fn.name)
        sb.append(renderIrTypeParams(fn.typeParams))
        sb.append("(")
        for (i in 0 until fn.params.size()) {
            if (i > 0) sb.append(", ")
            sb.append("%")
            sb.append(fn.params[i].name)
            sb.append(": ")
            sb.append(fn.params[i].type.render())
        }
        sb.append(")")
        if (fn.fallible || fn.ret.render() != "void") {
            sb.append(": ")
            if (fn.fallible) sb.append("!")
            sb.append(fn.ret.render())
        }
        if (!fn.captures.isEmpty()) {
            sb.append(" captures ")
            for (i in 0 until fn.captures.size()) {
                if (i > 0) sb.append(", ")
                sb.append(fn.captures[i].render())
            }
        }
        sb.append('\n')
        if (fn.isExtern) return
        if (!fn.locals.isEmpty()) {
            sb.append("  regs ")
            for (i in 0 until fn.locals.size()) {
                if (i > 0) sb.append(", ")
                sb.append("%")
                sb.append(fn.locals[i].name)
                sb.append(": ")
                sb.append(fn.locals[i].type.render())
            }
            sb.append('\n')
        }
        for (bi in 0 until fn.blocks.size()) {
            val b = fn.blocks[bi]
            sb.append(b.label)
            sb.appendLine(":")
            if (bi == 0) {
                for (ins in fn.entryPrefix) {
                    sb.append("  ")
                    sb.appendLine(ins.renderWithSite())
                }
            }
            for (ins in b.instrs) {
                sb.append("  ")
                sb.appendLine(ins.renderWithSite())
            }
        }
        for (h in fn.handlers) sb.appendLine("  ${h.render()}")
        sb.appendLine("end")
    }
}

// --- Reachability analysis for stdlib tree-shaking ---

fun findIfaceImpl(c: ClassSym, ivs: VSlotSym): FunSym? {
    val m = declaredSame(c, ivs.decl)
    if (m != null) return m
    val defaults = inheritedDefaults(c, ivs.decl)
    // Several only after an error, or for `equals`, where each interface keeps its own.
    if (ivs.impl in defaults) return ivs.impl
    return if (defaults.isEmpty()) null else defaults[0]
}

// The default methods `c` gets from its interfaces for `like`: a declaration is left out if a sub-interface of its
// interface redeclares it, with a body or without.
fun inheritedDefaults(c: ClassSym, like: FunSym): ArrayList<FunSym> {
    val declaring = ArrayList<ClassSym>()
    for (i in c.allInterfaces) if (declaredSame(i, like) != null) declaring.add(i)
    val out = ArrayList<FunSym>()
    for (i in declaring) {
        var redeclared = false
        for (sub in declaring) if (i in sub.allInterfaces) redeclared = true
        if (redeclared) continue
        val m = declaredSame(i, like)!!
        if (!m.isAbstract) out.add(m)
    }
    return out
}

// The method `c` itself declares with the name and parameter types of `like`.
fun declaredSame(c: ClassSym, like: FunSym): FunSym? {
    for (m in c.methods) if (m.name == like.name && sameParams(m, like)) return m
    for (m in c.virtualGenerics) if (m.name == like.name && sameParams(m, like)) return m
    return null
}

class Reachability(val prog: Program) {
    private val classes: HashSet<ClassSym> = HashSet<ClassSym>()
    private val funs: HashSet<FunSym> = HashSet<FunSym>()
    private val boxed: HashSet<ClassSym> = HashSet<ClassSym>()  // primitive classes
    private val globals: HashSet<GlobalSym> = HashSet<GlobalSym>()
    private val funQueue: ArrayList<FunSym> = ArrayList<FunSym>()
    private val globalQueue: ArrayList<GlobalSym> = ArrayList<GlobalSym>()

    var usesCell: Boolean = false

    fun has(c: ClassSym): Boolean = c in classes
    fun has(f: FunSym): Boolean = f in funs
    fun has(g: GlobalSym): Boolean = g in globals

    fun run() {
        if (prog.emitModule != null) {
            // One module of a separate compilation: every declaration is a
            // root.
            for (g in prog.globals) if (prog.emits(g.loc.fileId)) mark(g)
            for (c in prog.classes) {
                if (c.isInstance() || !prog.emits(c.fileId)) continue
                mark(c)
                val ct = c.ctor
                if (ct != null) mark(ct)
                for (m in c.methods) mark(m)
                for (m in c.ctorFuns) mark(m)
            }
            // Functions, and generic methods' definitions (not in `methods`).
            for (fn in prog.funs) {
                val own = fn.owner
                if (fn.isInstance || !prog.emits(fn.fileId)) continue
                if (own == null || !own.isInstance()) mark(fn)
            }
            for (c in prog.primitiveClassList) if (prog.emits(c.fileId)) markPrimitiveBox(c)
        }
        for (g in prog.globals) {
            if (prog.emitModule == null && !prog.isStdlib(g.loc.fileId)) mark(g)
        }
        for (c in prog.classes) {
            if (prog.emitModule == null && !prog.isStdlib(c.fileId)) {
                mark(c)
                val ct = c.ctor
                if (ct != null) mark(ct)
                for (m in c.methods) mark(m)
                for (m in c.ctorFuns) mark(m)
            }
        }
        for (fn in prog.funs) {
            if (prog.emitModule == null && fn.owner == null && !prog.isStdlib(fn.fileId)) mark(fn)
        }
        drain()
    }

    private fun drain() {
        while (!funQueue.isEmpty() || !globalQueue.isEmpty()) {
            while (!globalQueue.isEmpty()) {
                val g = globalQueue.pop()
                mark(g.type)
                val gd = g.decl
                val eo = g.enumOwner
                val obj = g.errorObject
                if (obj != null) {
                    mark(obj)
                    mark(obj.ctor!!)
                } else if (gd != null) {
                    walk(gd.init)
                } else if (eo != null) {
                    mark(eo)
                    val ct = eo.ctor
                    if (ct != null) mark(ct)
                    if (g.isEnumEntriesArray) {
                        for (e in eo.enumEntries) mark(e)
                    } else {
                        for (a in eo.decl.enumEntries[g.enumOrdinal].args) walk(a)
                    }
                }
            }
            while (!funQueue.isEmpty()) {
                val fn = funQueue.pop()
                mark(fn.ret)
                for (p in fn.params) mark(p.type)
                val errs = fn.errorSig()
                if (errs != null) {  // `err` registers are `ref<Error>`
                    mark(prog.errorClass!!)
                    mark(errs.declared)
                }
                val own = fn.owner
                if (own != null) mark(own)
                if (fn.isCtor) {
                    val o = own!!
                    for (m in o.decl.members) {
                        val pd = m.prop
                        val init = if (pd != null) pd.init else null
                        if (init != null) walk(init)
                        if (m.kind == ClassMemberKind.Init) walk(m.initBlock!!)
                    }
                    for (t in o.allInterfaces) {  // the traits it takes on: their arguments and what they run
                        if (o.isDelegated(t)) continue  // its delegate does
                        val targs = o.traitArgs[t]
                        if (targs != null) for (a in targs) walk(a)
                        val tf = t.traitFields
                        if (tf != null) mark(tf)
                        val ti = t.traitInit
                        if (ti != null) mark(ti)
                    }
                } else if (fn.traitRole != 0) {
                    for (m in own!!.decl.members) {
                        val pd = m.prop
                        val init = if (pd != null) pd.init else null
                        if (init != null) walk(init)
                        if (m.kind == ClassMemberKind.Init) walk(m.initBlock!!)
                    }
                } else if (!fn.isExternal && !fn.isAbstract) {
                    val decl = fn.decl
                    val body = if (decl != null) decl.body else null
                    if (body != null) walk(body)
                }
            }
        }
    }

    private fun markEquality(q: Equality?) {
        if (q == null) return
        val fn = q.fn ?: prog.anyEqualsFn!!
        if (!fn.isAbstract) mark(fn)
    }

    // A class of std that code makes without naming it.
    private fun markThrown(c: ClassSym?) {
        if (c == null) return
        mark(c)
        val ct = c.ctor
        if (ct != null) mark(ct)
    }

    // What the runtime makes for a fault, where something could catch it.
    private fun markFaultClasses() {
        for (c in prog.faultClasses) markThrown(c)
    }

    // `call.t Any::...` names it.
    private fun markAny() {
        mark(prog.anyClass!!)
    }

    private fun mark(c: ClassSym) {
        if (!classes.add(c)) return
        if (c.isStruct() && prog.anyClass != null) {
            // Its ValueType methods use `call.t Any::...`, and its own are
            // called by the generated equality functions.
            markAny()
            mark(prog.valueTypeClass!!)  // its box's parent
            mark(prog.types.stringT)     // `toString`
            val text = c.methodsByName["toString"]
            if (text != null) mark(text)
            val eq = c.methodsByName["__equals"]
            if (eq != null) mark(eq)
            val hash = c.methodsByName["hashCode"]
            if (hash != null) mark(hash)
        }
        if (c.isInstance()) {  // emitted as its definition
            mark(c.genericDef!!)
            for (a in c.typeArgs) mark(a)
            return
        }
        // Called by the generated equals(Any).
        val q = c.equality
        if (prog.anyClass != null && !c.isInterface && q != null) {
            mark(q.params[0].type)
            if (!q.isAbstract) mark(q)
        }
        for (iface in c.interfaces) mark(iface)
        for (iface in c.allInterfaces) mark(iface)
        for (p in c.props) mark(p.type)
        for (vs in c.vtable) {
            mark(vs.decl.ret)
            for (p in vs.decl.params) mark(p.type)
            if (!vs.impl.isAbstract) mark(vs.impl)  // an interface's: its default
        }
        if (!c.isInterface) {
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    val imp = findIfaceImpl(c, ivs)
                    if (imp != null && !imp.isAbstract) mark(imp)
                }
            }
        }
    }

    private fun mark(f: FunSym) {
        if (!funs.add(f)) return
        if (f.synthetic) {  // generated with its struct
            mark(f.owner!!)
            return
        }
        if (f.isInstance) {  // a call of its definition
            mark(f.definition())
            val own = f.owner
            if (own != null) mark(own)
            for (a in f.ownTypeArgs) mark(a)
            return
        }
        funQueue.add(f)
    }

    // A property's class, and its accessors: a computed property of a class is read by a direct call (a trait's, by a
    // slot call that the classes that implement it are marked for).
    private fun markProp(p: PropSym) {
        mark(p.owner)
        val g = p.getter
        if (g != null && !g.isAbstract) mark(g)
        val st = p.setter
        if (st != null && !st.isAbstract) mark(st)
    }

    private fun mark(g: GlobalSym) {
        if (!globals.add(g)) return
        globalQueue.add(g)
    }

    private fun mark(tIn: SemType?) {
        val t = tIn ?: return
        when (t) {
            is ArrayType -> mark(t.elem)
            is ClassType -> {
                mark(t.cls)
                val es = t.errors
                if (es != null) for (m in es) mark(m)
            }
            is StructType -> mark(t.cls)
            is FuncType -> {
                for (p in t.params) mark(p)
                mark(t.ret)
                mark(t.errors)
            }
            is SimpleType -> {
                val sc = prog.stringClass
                if (sc != null && t.isKind(SemTypeKind.String)) mark(sc)
            }
            is RangeType, is ParamType -> {}
        }
    }

    private fun walk(s: Stmt) {
        when (s) {
            is ExprStmt -> walk(s.expr)
            is VarDeclStmt -> {
                val sym = s.sym
                if (sym != null) {
                    mark(sym.type)
                    if (sym.boxed) usesCell = true
                }
                walk(s.init)
            }
            is DestructureStmt -> {
                for (n in s.names) {
                    val sym = n.sym ?: continue
                    mark(sym.type)
                    if (sym.boxed) usesCell = true
                    mark(n.prop!!.owner)
                }
                walk(s.init)
            }
            is AssignStmt -> {
                walk(s.target)
                walk(s.value)
                val augCall = s.augCall
                if (augCall != null) walk(augCall)
                val combine = s.combine
                if (combine != null) walk(combine)
            }
            is WhileStmt -> {
                walk(s.cond)
                walk(s.body)
            }
            is DoWhileStmt -> {
                walk(s.body)
                walk(s.cond)
            }
            is ForStmt -> {
                val sym = s.sym
                if (sym != null) mark(sym.type)
                val sz = s.iterSizeFn
                if (sz != null && !sz.isAbstract) mark(sz)
                val gt = s.iterGetFn
                if (gt != null && !gt.isAbstract) mark(gt)
                val io = s.iterOwner
                if (io != null) mark(io)
                walk(s.iterable)
                walk(s.body)
            }
        }
    }

    // A test against `error object`s compares with their singletons.
    private fun markTest(t: SemType?) {
        if (t == null || !isErrorType(t)) return
        for (m in errorMembers(t)) {
            val g = m.errorGlobal
            if (g != null) mark(g)
        }
    }

    private fun markBox(t: SemType?) {
        if (t != null && t.isPrimitiveKind()) markPrimitiveBox(prog.primitiveClasses[t.baseName()]!!)
    }

    private fun markPrimitiveBox(c: ClassSym) {
        if (!boxed.add(c)) return
        markAny()  // the box's parent
        mark(prog.types.stringT)  // `toString`
        for (m in c.methods) mark(m)
    }

    // Whether primitive class `c` needs its box.
    fun boxes(c: ClassSym): Boolean = c in boxed

    private fun walk(e: Expr) {
        mark(e.type)
        markBox(e.unboxed)
        mark(e.adaptFrom)
        when (e) {
            is NameExpr -> {
                val g = e.global
                if (g != null) mark(g)
                val p = e.prop
                if (p != null) markProp(p)
            }
            is TemplateExpr -> walk(e.concat!!)
            is TempExpr -> {}
            is UnaryExpr -> {
                val op = e.opCall
                if (op != null) walk(op) else walk(e.operand)
            }
            is ChainExpr -> {
                for (x in e.operands) walk(x)
                for (c in e.calls) if (c != null) walk(c)
            }
            is BinaryExpr -> {
                val op = e.opCall
                if (op != null) {
                    walk(e.lhs)
                    walk(op)
                    return
                }
                walk(e.lhs)
                walk(e.rhs)
                if (e.op == BinaryOp.Add && e.lhs.type.isKind(SemTypeKind.String)) {
                    val sp = prog.stringPlusFn
                    if (sp != null) mark(sp)
                }
                if ((e.op == BinaryOp.Eq || e.op == BinaryOp.Ne) &&
                    e.lhs.type.isKind(SemTypeKind.String) && e.rhs.type.isKind(SemTypeKind.String)) {
                    val se = prog.stringEqualsFn
                    if (se != null) mark(se)
                }
                if ((e.op == BinaryOp.Eq || e.op == BinaryOp.Ne) && e.lhs.type.isParam() && e.rhs.type.isParam())
                    markAny()
                markEquality(e.equality)
            }
            is IncDecExpr -> walk(e.target)
            is CallExpr -> {
                val op = e.opCall
                if (op != null) {
                    walk(op)
                    return
                }
                val fn = e.fn
                if (fn != null && !fn.isAbstract) mark(fn)
                val cp = e.closureProp
                if (cp != null) mark(cp.owner)
                val cg = e.closureGlobal
                if (cg != null) mark(cg)
                val ho = e.hashOwner
                if (ho != null) mark(ho)
                if (e.builtin == Builtin.HashOf && e.args.size() == 1) {
                    val t = e.args[0].type
                    if (t.isParam() || (e.fn == null && t.isRef() && !t.isKind(SemTypeKind.Null))) markAny()
                }
                val printed = e.printed
                if (printed != null) walk(printed)
                for (a in e.args) walk(a)
            }
            is LambdaExpr -> {
                for (p in e.paramSyms) mark(p.type)
                for (c in e.captures) {
                    mark(c.type)
                    if (c.boxed) usesCell = true
                }
                walk(e.body)
            }
            is InvokeExpr -> {
                val op = e.opCall
                if (op != null) {
                    walk(op)
                    return
                }
                walk(e.target)
                for (a in e.args) walk(a)
            }
            is MemberCallExpr -> {
                val op = e.opCall
                if (op != null) {
                    walk(op)
                    return
                }
                val q = e.qualified
                if (q != null) {
                    walk(q)
                    return
                }
                if (!e.isStaticCall) walk(e.receiver)
                val fn = e.fn
                if (fn != null && !fn.isAbstract) mark(fn)
                val cp = e.prop
                if (cp != null) mark(cp.owner)
                val d = e.dispatchOwner
                if (d != null) mark(d)
                for (a in e.args) walk(a)
            }
            is TupleExpr -> {
                val call = e.ctorCall
                if (call != null) walk(call)
            }
            is ObjectLitExpr -> {
                val c = e.cls
                if (c != null) {
                    mark(c)
                    for (fi in e.fields) {
                        val x = fi.expr
                        val p = fi.prop
                        if (p != null) mark(p.owner)
                        if (x != null && fi !== e.inlineField) walk(x)
                    }
                    for (a in e.inlineArgs) walk(a)
                    for (d in e.defaultInits) walk(d)
                    for (p in e.defaultProps) mark(p.type)
                    for (t in c.allInterfaces) {
                        if (c.isDelegated(t)) continue
                        val ti = t.traitInit
                        if (ti != null) mark(ti)
                    }
                }
            }
            is MemberExpr -> {
                val q = e.qualified
                val eg = e.enumGlobal
                if (q != null) {
                    walk(q)
                } else if (eg != null) {
                    mark(eg)
                } else {
                    walk(e.receiver)
                    val p = e.prop
                    if (p != null) markProp(p)
                }
            }
            is IndexExpr -> {
                walk(e.target)
                for (x in e.args) walk(x)
                val get = e.getCall
                if (get != null) walk(get)
                val set = e.setCall
                if (set != null) walk(set)
            }
            is NotNullExpr -> walk(e.operand)
            is ElvisExpr -> {
                walk(e.lhs)
                walk(e.rhs)
            }
            is IsExpr -> {
                walk(e.operand)
                markTest(e.targetType)
                mark(e.targetType)
                markBox(e.targetType)
            }
            is CastExpr -> {
                walk(e.operand)
                mark(e.targetType)
                markBox(e.targetType)
            }
            is RangeExpr -> {
                walk(e.start)
                walk(e.end)
                val st = e.step
                if (st != null) walk(st)
            }
            is IfExpr -> {
                walk(e.cond)
                walk(e.thenBranch)
                val eb = e.elseBranch
                if (eb != null) walk(eb)
            }
            is WhenExpr -> {
                var st: SemType? = null
                val sub = e.subject
                if (sub != null) {
                    walk(sub)
                    st = sub.type
                }
                val sv = e.subjectVar
                if (sv != null) {
                    walk(sv)
                    val vs = sv.sym
                    if (vs != null) st = vs.type
                }
                if (st != null && st.isKind(SemTypeKind.String)) {
                    val se = prog.stringEqualsFn
                    if (se != null) mark(se)
                }
                if (st != null && st.isParam()) markAny()  // value conditions use `call.t Any::equals`
                for (br in e.branches) {
                    for (c in br.conds) {
                        if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) {
                            markTest(c.resolvedType)
                            mark(c.resolvedType)
                        } else {
                            val ce = c.expr
                            val contains = c.opCall
                            if (contains != null) walk(contains)
                            else if (ce != null) walk(ce)
                        }
                        markEquality(c.equality)
                    }
                    walk(br.body)
                }
            }
            is BlockExpr -> for (s in e.stmts) walk(s)
            is ThrowExpr -> walk(e.value)
            is TryBlockExpr -> {
                markFaultClasses()
                walk(e.body)
                for (clause in e.catches) {
                    mark(clause.sym!!.type)
                    walk(clause.body)
                }
            }
            is TryExpr -> {
                mark(prog.errorClass!!)
                if (e.kind == TryKind.OrTrap) markThrown(prog.unhandledErrorClass)
                walk(e.operand)
                val ex = e.exSym
                if (ex != null) mark(ex.type)
                val h = e.handler
                if (h != null) walk(h)
            }
            is ReturnExpr -> {
                val rv = e.value
                if (rv != null) walk(rv)
            }
            else -> {}
        }
    }
}
