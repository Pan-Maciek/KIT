// The string, type and method-reference pools of the binary module encoder
// (`.kimg`).
//
// All three are interned in first-use order, exactly as the native writer fills
// them while writing the sections (src/image/image.cpp `Tables`), so the Kit
// and native images get the same indices and the same bytes.

// Type tags in the Types section (image.cpp, `TypeTag`). The primitive kinds
// are the plain `TypeKind` numbers from the generated op table (TypeKind.Void,
// TypeKind.I32, ...); Param, Struct and Byref need tags of their own because their
// `TypeKind` values are not the ones stored in the image.

import kit.collection.*
import kit.core.*

internal val kTagClass: Int = 16
internal val kTagString: Int = 17
internal val kTagArray: Int = 18
internal val kTagParam: Int = 19
internal val kTagFunc: Int = 20
internal val kTagImmArray: Int = 21
internal val kTagRoArray: Int = 22
internal val kTagStruct: Int = 23
internal val kTagByref: Int = 24
internal val kTagFuncFallible: Int = 25
internal val kTagNullable: Int = 0x80

// A type is nullable at one place only: the `?` of a ref type or a type
// parameter. In the typed model that is the node that names the referenced
// type (`ref<Foo?>` carries it on `Foo`) or the type parameter itself (`T?`).
// A pool index as a map value: maps cannot hold primitive values (there is no
// nullable UInt), and a class is a reference.
private class PoolIndex(val at: UInt)

private fun nullBit(nullable: Boolean): Int = if (nullable) kTagNullable else 0

// The index of the type parameter named `name` in `tps`. A canonical signature
// already carries the index as text (`#0`); a declaration's own parameters are
// named (`#T`) and resolve against its type-parameter list, as the native
// parser resolves them while parsing the declaration.
private fun paramIndex(name: String, tps: ArrayList<IrTypeParam>): UInt {
    if (isDigits(name)) return (try! parseInt(name)).toUInt()
    val at = paramNameIndex(name, tps)
    if (at == null) panic("image encoder: unknown type parameter #$name")
    return at.toUInt()
}

// The identity the native writer interns types by: the kind, the nullability
// and the target of a reference (image.cpp `Tables::type`). `tps` resolves the
// elements of a declaration's open types.
fun typeKey(t: IrType, tps: ArrayList<IrTypeParam>): String = when (t) {
    is IrNamed -> namedKey(t, tps)
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) {
            if (t.nullable) "ref?" else "ref"
        } else {
            if (t.nullable) panic("image encoder: only the inner type of a ref is nullable")
            typeKey(inner, tps)
        }
    }
    is IrArrayType -> {
        val sb = StringBuilder()
        sb.append("array(")
        sb.append(t.name)
        sb.append(';')
        sb.append(typeKey(t.elem, tps))
        sb.append(')')
        if (t.nullable) sb.append('?')
        sb.toString()
    }
    is IrFuncType -> {
        val sb = StringBuilder()
        sb.append("func((")
        for (i in 0 until t.params.size()) {
            if (i > 0) sb.append(';')
            sb.append(typeKey(t.params[i], tps))
        }
        sb.append(")->")
        if (t.fallible) sb.append('!')
        sb.append(typeKey(t.ret, tps))
        sb.append(')')
        if (t.nullable) sb.append('?')
        sb.toString()
    }
    is IrParamType -> {
        val sb = StringBuilder()
        sb.append("param(")
        sb.append(t.name)
        sb.append('#')
        sb.append(paramIndex(t.name, tps))
        sb.append(')')
        if (t.nullable) sb.append('?')
        sb.toString()
    }
    is IrStructType -> {
        val sb = StringBuilder()
        sb.append("struct(")
        if (t.name.indexOf('<') < 0) {
            sb.append(t.name)
        } else {
            val parts = IrQualName.parse(t.name)
            sb.append(parts.base)
            for (a in parts.args) {
                sb.append(';')
                sb.append(typeKey(a, tps))
            }
        }
        sb.append(')')
        if (t.nullable) sb.append('?')
        sb.toString()
    }
    is IrByrefType -> {
        val sb = StringBuilder()
        sb.append("byref(")
        sb.append(typeKey(t.elem, tps))
        sb.append(')')
        sb.toString()
    }
}

private fun namedKey(t: IrNamed, tps: ArrayList<IrTypeParam>): String {
    val text = t.text
    if (text == "void" || primitiveTypeKind(text) != null) {
        if (t.nullable && text == "void") panic("image encoder: void cannot be nullable")
        return if (t.nullable) "prim($text)?" else "prim($text)"
    }
    if (text == "String") return if (t.nullable) "string?" else "string"
    if (text.indexOf('<') < 0) return if (t.nullable) "class($text)?" else "class($text)"
    val parts = IrQualName.parse(text)
    val sb = StringBuilder()
    sb.append("class(")
    sb.append(parts.base)
    for (a in parts.args) {
        sb.append(';')
        sb.append(typeKey(a, tps))
    }
    sb.append(')')
    if (t.nullable) sb.append('?')
    return sb.toString()
}

// The pools. `type` needs the type parameters of the declaration being written;
// the native writer's keys are already resolved when it writes. `canonicalize`
// is true for whole-program images (matching `parse_module` resolution) and
// false for unlinked module parts (`SaveOptions::part`).
class Tables(val canonicalize: Boolean) {
    private val stringIndex: HashMap<String, PoolIndex> = HashMap<String, PoolIndex>()
    private val stringList: ArrayList<String> = ArrayList<String>()
    private val typeIndex: HashMap<String, PoolIndex> = HashMap<String, PoolIndex>()
    private val typeList: ArrayList<ImmutableArray<UByte>> = ArrayList<ImmutableArray<UByte>>()
    private val refIndex: HashMap<String, PoolIndex> = HashMap<String, PoolIndex>()
    private val refBytes: ByteSink = ByteSink()
    private var refCount: Int = 0
    private var indexedModule: IrModule? = null
    private val fnsByName: HashMap<String, ArrayList<IrFunction>> = HashMap<String, ArrayList<IrFunction>>()
    private val classesByName: HashMap<String, ArrayList<IrClass>> = HashMap<String, ArrayList<IrClass>>()
    private val fnSigCache: HashMap<String, String> = HashMap<String, String>()
    private val declSigCache: HashMap<String, String> = HashMap<String, String>()

    fun indexModule(m: IrModule) {
        if (indexedModule === m) return
        indexedModule = m
        fnsByName.clear()
        classesByName.clear()
        fnSigCache.clear()
        declSigCache.clear()
        for (f in m.functions) {
            var list = fnsByName[f.name]
            if (list == null) {
                list = ArrayList<IrFunction>()
                fnsByName[f.name] = list
            }
            list.add(f)
        }
        for (c in m.classes) {
            var list = classesByName[c.name]
            if (list == null) {
                list = ArrayList<IrClass>()
                classesByName[c.name] = list
            }
            list.add(c)
        }
    }

    fun functionsNamed(name: String): ArrayList<IrFunction>? = fnsByName[name]

    fun classesNamed(name: String): ArrayList<IrClass>? = classesByName[name]

    fun cachedFnSig(key: String): String? = fnSigCache[key]

    fun cacheFnSig(key: String, value: String) {
        fnSigCache[key] = value
    }

    fun cachedDeclSig(key: String): String? = declSigCache[key]

    fun cacheDeclSig(key: String, value: String) {
        declSigCache[key] = value
    }

    // The index of `s` in the string pool, adding it at first use.
    fun str(s: String): UInt {
        val at = stringIndex[s]
        if (at != null) return at.at
        val index = stringList.size().toUInt()
        stringIndex[s] = PoolIndex(index)
        stringList.add(s)
        return index
    }

    // The index of `t` in the type pool, adding it (after its element types,
    // whose indices only point backwards) at first use.
    fun type(t: IrType, tps: ArrayList<IrTypeParam>): UInt {
        // `ref<X>` and the element `X` are the same type: the native `Type`
        // for both refers to X. The wrapper is spelling only.
        if (t is IrRefType) {
            val inner = t.inner
            if (inner != null) {
                if (t.nullable) panic("image encoder: only the inner type of a ref is nullable")
                return type(inner, tps)
            }
        }
        val key = typeKey(t, tps)
        val at = typeIndex[key]
        if (at != null) return at.at
        val sink = ByteSink()
        encodeType(sink, t, tps)
        val index = typeList.size().toUInt()
        typeIndex[key] = PoolIndex(index)
        typeList.add(sink.toImmutableArray())
        return index
    }

    // The Strings section: a count, then each string as a u32 length and its
    // raw bytes (the 8-byte alignment is per section).
    fun stringsSection(): ImmutableArray<UByte> {
        val sink = ByteSink()
        sink.u32(stringList.size().toUInt())
        for (x in stringList) sink.string32(x)
        return sink.toImmutableArray()
    }

    // The Types section: a count, then each type entry (a tag byte and its
    // payload) written back to back, with no per-entry length.
    fun typesSection(): ImmutableArray<UByte> {
        val sink = ByteSink()
        sink.u32(typeList.size().toUInt())
        for (x in typeList) sink.raw(x)
        return sink.toImmutableArray()
    }

    // The index of the method reference `(callee, method, sig)` in the Refs
    // section, adding it at first use; call sites share one entry.
    fun ref(callee: String, method: String, sig: String): UInt {
        val key = callee + "\u0000" + method + "\u0000" + sig
        val at = refIndex[key]
        if (at != null) return at.at
        val index = refCount.toUInt()
        refIndex[key] = PoolIndex(index)
        refBytes.u32(str(callee))
        refBytes.u32(str(method))
        refBytes.u32(str(sig))
        refCount = refCount + 1
        return index
    }

    // The Refs section: a count, then each (callee, method, signature) triple.
    fun refsSection(): ImmutableArray<UByte> {
        val sink = ByteSink()
        sink.u32(refCount.toUInt())
        sink.raw(refBytes.toImmutableArray())
        return sink.toImmutableArray()
    }

    private fun encodeType(sink: ByteSink, t: IrType, tps: ArrayList<IrTypeParam>) {
        when (t) {
            is IrNamed -> encodeNamed(sink, t, tps)
            is IrRefType -> {
                if (t.inner != null) panic("image encoder: only the untyped ref is encoded directly")
                sink.u8(TypeKind.Ref.ordinal or nullBit(t.nullable))
            }
            is IrArrayType -> {
                val elem = type(t.elem, tps)
                val tag = when (t.name) {
                    "Array" -> kTagArray
                    "ImmutableArray" -> kTagImmArray
                    "ReadOnlyArray" -> kTagRoArray
                    else -> panic("image encoder: unknown array type '${t.name}'")
                }
                sink.u8(tag or nullBit(t.nullable))
                sink.u32(elem)
            }
            is IrFuncType -> {
                val params = ArrayList<UInt>()
                for (p in t.params) params.add(type(p, tps))
                val ret = type(t.ret, tps)
                sink.u8((if (t.fallible) kTagFuncFallible else kTagFunc) or nullBit(t.nullable))
                sink.u32(ret)
                sink.u32(params.size().toUInt())
                for (p in params) sink.u32(p)
            }
            is IrParamType -> {
                val index = paramIndex(t.name, tps)
                val name = str(t.name)
                sink.u8(kTagParam or nullBit(t.nullable))
                sink.u32(name)
                sink.u32(index)
            }
            is IrStructType -> {  // like a class: the arguments are registered first
                val parts = IrQualName.parse(t.name)
                val args = ArrayList<UInt>()
                for (a in parts.args) args.add(type(a, tps))
                val name = str(parts.base)
                sink.u8(kTagStruct or nullBit(t.nullable))
                sink.u32(name)
                sink.u32(args.size().toUInt())
                for (a in args) sink.u32(a)
            }
            is IrByrefType -> {
                val elem = type(t.elem, tps)
                sink.u8(kTagByref)
                sink.u32(elem)
            }
        }
    }

    private fun encodeNamed(sink: ByteSink, t: IrNamed, tps: ArrayList<IrTypeParam>) {
        val text = t.text
        if (text == "void") {
            sink.u8(TypeKind.Void.ordinal)
            return
        }
        val kind = primitiveTypeKind(text)
        if (kind != null) {
            sink.u8(kind.ordinal or nullBit(t.nullable))
            return
        }
        if (text == "String") {
            sink.u8(kTagString or nullBit(t.nullable))
            return
        }
        // A class: its type arguments are registered first (they may be used
        // again by the class entry and only point backwards).
        val parts = IrQualName.parse(text)
        val args = ArrayList<UInt>()
        for (a in parts.args) args.add(type(a, tps))
        val name = str(parts.base)
        sink.u8(kTagClass or nullBit(t.nullable))
        sink.u32(name)
        sink.u32(args.size().toUInt())
        for (a in args) sink.u32(a)
    }
}
