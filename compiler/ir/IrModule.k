// Declarations, function bodies and module metadata shared by both IR writers.

import kit.collection.*
import kit.core.*

// `init`: the function that initializes the global lazily ("" for none).
// `meta`: the `meta` line before a declaration (docs/internals/ir.md "Modules and
// metadata"), "" for a public source declaration.
class IrGlobal(val name: String, val type: IrType, val init: IrCallTarget?) {
    var meta: IrMeta = IrMeta.source()
}

class IrField(val name: String, val type: IrType, val readonly: Boolean) {
    var meta: IrMeta = IrMeta.source()
    // The class's dynamic trailing inline array (docs/design/inline-fields.md): `type` is a primitive-element
    // `Array` or `ImmutableArray`, but its elements live in the object itself, after the fixed fields.
    var inlineArray: Boolean = false
}

// `field name: type at offset`, with its own `meta` line.
class IrStructField(val name: String, val type: IrType, val offset: Int) {
    var meta: IrMeta = IrMeta.source()
}

// `equals` and `hash` name the struct's own equality and hashing functions, if custom.
class IrStruct(val name: String, val size: Int, val align: Int) {
    var meta: IrMeta = IrMeta.source()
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
    var meta: IrMeta = IrMeta.source()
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
    var meta: IrMeta = IrMeta.source()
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

// Who can use a declaration; the ordinal is its code in the image (ir.h Visibility).
enum class Visibility(val text: String) { Public("public"), Internal("internal"), Private("private") }

// Why the compiler generated a declaration; the ordinal is its code in the image
// (ir.h GeneratedKind). `Source` is one written by hand.
enum class GeneratedKind(val text: String) {
    Source(""), Tuple("tuple"), Cell("cell"), Lambda("lambda"), StructBox("structBox"),
    StructMethod("structMethod"), StructEquals("structEquals"), StructHash("structHash"),
    EqualityDispatch("equalityDispatch"), GlobalInit("globalInit"),
    TraitGetter("traitGetter"), TraitSetter("traitSetter"), TraitInit("traitInit")
}

// A declaration's metadata: visibility, the generated kind, and for generated
// declarations the owner and, for a file-private one, its file.
class IrMeta {
    val visibility: Visibility
    val kind: GeneratedKind
    val owner: String
    val file: String

    constructor fun new(visibility: Visibility, kind: GeneratedKind, owner: String, file: String): IrMeta =
        IrMeta { visibility, kind, owner, file }

    // The metadata of a public source declaration.
    constructor fun source(): IrMeta =
        IrMeta { visibility = Visibility.Public, kind = GeneratedKind.Source, owner = "", file = "" }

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

// Source and image checks share the intrinsic registry. Nothing erases to void in IR.
enum class Intrinsic(val symbol: String, val parameter: String, val result: String) {
    Exit("exit", "i32", "void")
}

fun lookupIntrinsic(name: String): Intrinsic? = when (name) {
    Intrinsic.Exit.symbol -> Intrinsic.Exit
    else -> null
}

class IrFunction(
    val name: String,
    val ret: IrType,
    val bindingKind: BindingKind
) {
    var typeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()
    var meta: IrMeta = IrMeta.source()
    val isExtern: Boolean = bindingKind != BindingKind.None
    var bindingName: String = ""
    var fallible: Boolean = false  // may return an error value (`ret.err`); printed `: !R`
    val params: ArrayList<IrReg> = ArrayList<IrReg>()
    val captures: ArrayList<IrType> = ArrayList<IrType>()
    val locals: ArrayList<IrReg> = ArrayList<IrReg>()
    val blocks: ArrayList<IrBlock> = ArrayList<IrBlock>()
    val entryPrefix: ArrayList<IrInstr> = ArrayList<IrInstr>()
    val handlers: ArrayList<IrHandler> = ArrayList<IrHandler>()

    // Both the image encoder and the text printer see the entry prefix exactly once.
    fun instructions(index: Int): ArrayList<IrInstr> {
        val body = blocks[index].instrs
        if (index != 0 || entryPrefix.isEmpty()) return body
        val out = ArrayList<IrInstr>()
        out.addAll(entryPrefix)
        out.addAll(body)
        return out
    }
}

// A source file that instructions' `loc`s point into, and how stack traces name it.
class IrSource(val text: SourceText?, val name: String)

class IrModule {
    // By `Span.fileId`.
    val sources: ArrayList<IrSource> = ArrayList<IrSource>()
    var entry: IrCallTarget? = null
    val modules: ArrayList<IrModuleDecl> = ArrayList<IrModuleDecl>()
    val globals: ArrayList<IrGlobal> = ArrayList<IrGlobal>()
    val classes: ArrayList<IrClass> = ArrayList<IrClass>()
    val structs: ArrayList<IrStruct> = ArrayList<IrStruct>()
    val functions: ArrayList<IrFunction> = ArrayList<IrFunction>()
}
