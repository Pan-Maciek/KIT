// Binary module image reader (`.kimg`), mirroring `src/image/image.cpp`
// (`Reader`, `Loader`, `load_impl`) into a decoded model (`ImgImage`) for
// inspection and round-trip checks without touching the C++ loader.

import kit.collection.*
import kit.core.*
import kit.io.*

val kImgNoReg: Int = -1
private val kMaxImgRegs: Int = 65535
private val kMaxImgBlocks: Int = 65535

class ImgSectionEntry(val kind: Int, val offset: ULong, val size: ULong)

class ImgModuleDef(
    val name: String,
    val version: String,
    val implicit: Boolean,
    val deps: ArrayList<String>
)

class ImgGlobal(val name: String, val type: IrType, val init: String, val meta: IrMeta)

class ImgField(val name: String, val type: IrType, val readonly: Boolean, val meta: IrMeta, val inlineArray: Boolean)

class ImgVMethod(
    val name: String,
    val impl: String,
    val ret: IrType,
    val params: ArrayList<IrType>,
    val meta: IrMeta,
    val typeParams: ArrayList<IrTypeParam>,
    val fallible: Boolean
)

class ImgOverride(val cls: String, val name: String, val sig: String, val impl: String)

class ImgIfaceEntry(val name: String, val sig: String, val impl: String)

class ImgIfaceImpl(val iface: String, val ifaceArgs: ArrayList<IrType>, val entries: ArrayList<ImgIfaceEntry>)

class ImgClass(
    val name: String,
    val isInterface: Boolean,
    val isAbstract: Boolean,
    val parent: String,
    val superInterfaces: ArrayList<String>,
    val fields: ArrayList<ImgField>,
    val vdecls: ArrayList<ImgVMethod>,
    val overrides: ArrayList<ImgOverride>,
    val ifaceImpls: ArrayList<ImgIfaceImpl>,
    val typeParams: ArrayList<IrTypeParam>,
    val parentArgs: ArrayList<IrType>,
    val superInterfaceArgs: ArrayList<ArrayList<IrType>>,
    val meta: IrMeta
) {
    // A box: the struct or primitive it holds in its field `boxField`.
    var boxOf: IrType? = null
    var boxField: String = ""
    // An immortal class: the number of instances (0: a normal class) and their initializer ("" for none).
    var immortalCount: Int = 0
    var immortalInit: String = ""
}

// The most instances an immortal class has (`kMaxImmortal`, src/ir/ir.h).
val kMaxImmortal: Int = 65535

class ImgStructField(val name: String, val type: IrType, val offset: UInt, val meta: IrMeta)

class ImgStruct(
    val name: String,
    val size: UInt,
    val align: UInt,
    val equalsFn: String,
    val hashFn: String,
    val fields: ArrayList<ImgStructField>,
    val meta: IrMeta
) {
    // A generic struct's parameters (unbounded); its size, alignment and offsets are 0.
    var typeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()
}

class ImgMethodRef(val callee: String, val method: String, val sig: String)

class ImgCall(
    val refIndex: Int,
    val callee: String,
    val method: String,
    val sig: String,
    val args: ArrayList<Int>,
    val typeArgs: ArrayList<IrType>,
    // A `.try` call: the error register and the two successor blocks; `errReg` is null for every other call.
    val errReg: Int?,
    val okBlock: Int,
    val errBlock: Int
)

class ImgMember(val cls: String, val field: String, val typeArgs: ArrayList<IrType>)

class ImgSwitchCase(val value: Int, val target: Int)

class ImgSwitch(val defaultBlock: Int, val cases: ArrayList<ImgSwitchCase>)

class ImgInstr(
    val op: Opcode,
    val mod: TypeKind,
    val info: IrOpInfo,
    val dst: Int,
    val a: Int,
    val b: Int,
    val c: Int,
    val imm: Int,
    val immB: Boolean
)

// The source position of a block's instructions from `instr` (an index in the block) up to its next mark. `file`
// indexes the function's `sources`. In a position table being written `instr` is counted through the function.
class ImgMark(val instr: Int, val file: Int, val line: Int, val column: Int)

class ImgBlock(val label: String, val instrs: ArrayList<ImgInstr>) {
    val marks: ArrayList<ImgMark> = ArrayList<ImgMark>()
}

// An exception handler: blocks startBlock until endBlock, the handler block and its register.
class ImgHandler(val startBlock: Int, val endBlock: Int, val catchClass: String, val handlerBlock: Int, val exReg: Int)

class ImgFunction(
    val name: String,
    val ret: IrType,
    val numParams: Int,
    val bindingKind: BindingKind,
    val fallible: Boolean,
    val numThisTparams: Int,
    val typeParams: ArrayList<IrTypeParam>,
    val captures: ArrayList<IrType>,
    val regs: ArrayList<IrReg>,
    val strings: ArrayList<String>,
    val bindingName: String,
    val meta: IrMeta,
    val calls: ArrayList<ImgCall>,
    val members: ArrayList<ImgMember>,
    val globals: ArrayList<String>,
    val typeOps: ArrayList<IrType>,
    val consts: ArrayList<Long>,
    val switches: ArrayList<ImgSwitch>,
    val handlers: ArrayList<ImgHandler>,
    val blocks: ArrayList<ImgBlock>,
    val sources: ArrayList<String>
) {
    val isExtern: Boolean = bindingKind != BindingKind.None
    fun binding(): String = if (bindingName.isEmpty()) name else bindingName
}

class ImgImage(
    val version: UInt,
    val flags: UInt,
    val checksum: ULong,
    val checksumOk: Boolean,
    val sections: ArrayList<ImgSectionEntry>,
    val strings: ArrayList<String>,
    val types: ArrayList<IrType>,
    val refs: ArrayList<ImgMethodRef>,
    val modules: ArrayList<ImgModuleDef>,
    val globals: ArrayList<ImgGlobal>,
    val entry: String,
    val classes: ArrayList<ImgClass>,
    val structs: ArrayList<ImgStruct>,
    val functions: ArrayList<ImgFunction>
)

// Why an image could not be read, as a message for the user ("corrupt image: ...").
error class ImageError(val message: String)

// Raised where the bytes of an image make no sense, deep inside the readers; `readImage`
// is the only place that catches it, and reports it as an `ImageError`.
private class CorruptImageException(val message: String) : Exception

private fun corrupt(message: String): Nothing = throw CorruptImageException(message)

// Bounds-checked cursor over a byte slice (mirrors `Reader` in `image.cpp`).
private class ImgReader(
    val data: ReadOnlyArray<UByte>,
    var pos: Int,
    val end: Int,
    val what: String
) {
    fun remaining(): Int = end - pos
    fun atEnd(): Boolean = pos >= end

    private fun need(n: Int) {
        if (n !in 0..remaining()) corrupt("$what: unexpected end of section")
    }

    fun u8(): Int {
        need(1)
        val v = data[pos].toInt()
        pos = pos + 1
        return v
    }

    fun u16(): Int {
        need(2)
        val v = readUShort(data, pos).toInt()
        pos += 2
        return v
    }

    fun u32(): UInt {
        need(4)
        val v = readUInt(data, pos)
        pos += 4
        return v
    }

    fun u64(): ULong {
        need(8)
        val v = readULong(data, pos)
        pos += 8
        return v
    }

    // Unsigned LEB128, at most 5 bytes and 32 bits.
    fun uvarint(): UInt {
        var v = 0u
        var shift = 0
        while (shift < 32) {
            val b = u8()
            if (shift == 28 && (b and 0xF0) != 0) {
                corrupt("$what: varint overflow")
            }
            v = v or ((b and 0x7F).toUInt() shl shift)
            if ((b and 0x80) == 0) return v
            shift = shift + 7
        }
        corrupt("$what: varint overflow")
    }

    fun svarint(): Int {
        val u = uvarint()
        if ((u and 1u) != 0u) return ((u shr 1) xor 4294967295u).toInt()
        return (u shr 1).toInt()
    }

    fun sub(n: Int, subWhat: String): ImgReader {
        need(n)
        val out = ImgReader(data, pos, pos + n, subWhat)
        pos = pos + n
        return out
    }

    fun readUtf8(n: Int): String {
        need(n)
        if (n == 0) return ""
        val slice = copyOfRange(data, pos, pos + n)
        pos = pos + n
        return try stringFromBytes(slice, n) catch { else -> corrupt("$what: invalid UTF-8 string") }
    }

    fun count(minSize: Int, of: String): Int {
        val n = u32()
        if (minSize != 0 && n > (remaining() / minSize).toUInt()) {
            corrupt("$what: $of count $n exceeds the section size")
        }
        if (n > 2147483647u) {
            corrupt("$what: $of count $n exceeds range")
        }
        return n.toInt()
    }

    fun expectEnd() {
        if (!atEnd()) corrupt("trailing bytes in a section")
    }
}

private fun imageChecksum(bytes: ReadOnlyArray<UByte>): ULong {
    var h = 14695981039346656037uL
    for (i in 0 until bytes.size) {
        val b = if (i in kChecksumAt..<kChecksumAt + 8) 0uL else bytes[i].toULong()
        h = (h xor b) * 1099511628211uL
    }
    return h
}

private fun isValidMagic(bytes: ReadOnlyArray<UByte>): Boolean {
    if (bytes.size < 8) return false
    return bytes[0].toInt() == 'K'.code &&
        bytes[1].toInt() == 'I'.code &&
        bytes[2].toInt() == 'T'.code &&
        bytes[3].toInt() == 'I'.code &&
        bytes[4].toInt() == 'M'.code &&
        bytes[5].toInt() == 'G'.code &&
        bytes[6].toInt() == 0 &&
        bytes[7].toInt() == 0
}

private fun isIdentStartByte(b: Int): Boolean =
    (b in 97..122) || (b in 65..90) || b == 95

private fun isDigitByte(b: Int): Boolean = b in 48..57

private fun isIdentByte(b: Int): Boolean =
    isIdentStartByte(b) || isDigitByte(b) || b == 46 || b == 36

private fun isModuleByte(b: Int): Boolean =
    isIdentStartByte(b) || isDigitByte(b) || b == 46 || b == 45

private fun isIrIdentifier(s: String): Boolean {
    if (s.isEmpty()) return false
    var i = 0
    if (s.byteAt(0).toInt() == 91) {
        var j = 1
        if (j >= s.length || !isIdentStartByte(s.byteAt(j).toInt())) return false
        while (j < s.length && isModuleByte(s.byteAt(j).toInt())) j = j + 1
        if (j + 1 >= s.length || s.byteAt(j).toInt() != 93 || !isIdentStartByte(s.byteAt(j + 1).toInt())) return false
        i = j + 1
    }
    if (i >= s.length || !isIdentStartByte(s.byteAt(i).toInt())) return false
    while (i < s.length) {
        val c = s.byteAt(i).toInt()
        if (isIdentByte(c)) {
            i = i + 1
        } else if (i + 2 < s.length && c == 58 && s.byteAt(i + 1).toInt() == 58 &&
            isIdentStartByte(s.byteAt(i + 2).toInt())) {
            i = i + 2
        } else {
            return false
        }
    }
    return true
}

private fun isReservedTypeName(name: String): Boolean = when (name) {
    "void", "i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64",
    "f64", "bool", "char", "ref", "fn", "struct", "byref",
    "Array", "ImmutableArray", "ReadOnlyArray" -> true
    else -> false
}

private fun validClassName(name: String): Boolean = !isReservedTypeName(name) && isIrIdentifier(name)

// The spelling of the type a tag stands for, when it is `void` or a primitive.
private fun primitiveName(tag: Int): String? {
    if (tag !in 0..<TypeKind.entries.size) return null
    val kind = TypeKind.entries[tag]
    return if (kind == TypeKind.Void || primitiveTypeKind(kind.text) != null) kind.text else null
}

private fun isVoidType(t: IrType): Boolean = t is IrNamed && t.text == "void"

private fun isRegisterType(t: IrType): Boolean = !isVoidType(t) && !(t is IrByrefType)

fun imgUnwrapRef(t: IrType): IrType {
    if (t is IrRefType) {
        val inner = t.inner
        if (inner != null) return inner
    }
    return t
}

internal fun imgSetNullable(t: IrType, nullable: Boolean): IrType {
    if (!nullable) return t
    return when (t) {
        is IrRefType -> {
            val inner = t.inner
            if (inner == null) IrRefType(null, true)
            else IrRefType(imgSetNullable(inner, true), false)
        }
        is IrNamed -> IrNamed(t.text, true)
        is IrArrayType -> IrArrayType(t.name, t.elem, true)
        is IrFuncType -> IrFuncType(t.params, t.ret, true, t.fallible)
        is IrParamType -> IrParamType(t.name, true)
        else -> t
    }
}

private class ImgLoader(val bytes: ReadOnlyArray<UByte>) {
    val strings: ArrayList<String> = ArrayList<String>()
    val types: ArrayList<IrType> = ArrayList<IrType>()
    val refs: ArrayList<ImgMethodRef> = ArrayList<ImgMethodRef>()
    var entry: String = ""

    private fun str(i: UInt): String {
        if (i >= strings.size().toUInt()) corrupt("string index $i out of range")
        return strings[i.toInt()]
    }

    private fun type(i: UInt): IrType {
        if (i >= types.size().toUInt()) corrupt("type index $i out of range")
        return types[i.toInt()]
    }

    private fun sectionReader(sec: ImgSectionEntry, what: String): ImgReader {
        val start = sec.offset.toInt()
        val end = start + sec.size.toInt()
        return ImgReader(bytes, start, end, what)
    }

    fun readStrings(sec: ImgSectionEntry) {
        val r = sectionReader(sec, "strings")
        val n = r.count(4, "string")
        for (i in 0 until n) {
            val lenU = r.u32()
            if (lenU > 2147483647u) {
                corrupt("strings: string length $lenU exceeds range")
            }
            strings.add(r.readUtf8(lenU.toInt()))
        }
        r.expectEnd()
    }

    fun readTypes(sec: ImgSectionEntry) {
        val r = sectionReader(sec, "types")
        val n = r.count(1, "type")
        for (i in 0 until n) {
            val rawTag = r.u8()
            val nullable = (rawTag and kTagNullable) != 0
            val tag = rawTag and 0x7F
            if (nullable && (tag == TypeKind.Void.ordinal || tag == kTagByref)) {
                corrupt("types: type $i cannot be nullable")
            }
            if (tag == kTagStruct || tag == kTagClass) {
                val name = str(r.u32())
                if (!validClassName(name)) {
                    val kind = if (tag == kTagStruct) "struct" else "class"
                    corrupt("types: invalid $kind name in type $i")
                }
                val args = ArrayList<IrType>()
                val argCount = r.count(4, "type argument")
                for (k in 0 until argCount) {
                    val ai = r.u32()
                    if (ai >= types.size().toUInt()) {
                        corrupt("types: argument of type $i is not an earlier type")
                    }
                    val a = types[ai.toInt()]
                    if (!isRegisterType(a)) {
                        corrupt("types: invalid type argument in type $i")
                    }
                    args.add(imgUnwrapRef(a))
                }
                val qualified = IrQualName(name, args).render()
                if (tag == kTagStruct) types.add(IrStructType(qualified, nullable))
                else types.add(IrRefType(IrNamed(qualified, nullable), false))
                continue
            }
            if (tag == kTagByref) {
                val elemIdx = r.u32()
                if (elemIdx >= types.size().toUInt()) {
                    corrupt("types: target of type $i is not an earlier type")
                }
                val e = types[elemIdx.toInt()]
                if (isVoidType(e) || e is IrByrefType) {
                    corrupt("types: invalid byref target in type $i")
                }
                types.add(IrByrefType(e))
                continue
            }
            if (tag == kTagParam) {
                val name = str(r.u32())
                val index = r.u32()
                if (!validClassName(name) || index > 65535u) {
                    corrupt("types: invalid type parameter in type $i")
                }
                types.add(IrParamType(name, nullable))
                continue
            }
            if (tag == TypeKind.Ref.ordinal) {
                types.add(IrRefType(null, nullable))
                continue
            }
            val prim = primitiveName(tag)
            if (prim != null) {
                types.add(IrNamed(prim, nullable))
                continue
            }
            if (tag == kTagString) {
                types.add(IrRefType(IrNamed("String", nullable), false))
                continue
            }
            if (tag == kTagArray || tag == kTagImmArray || tag == kTagRoArray) {
                val elemIdx = r.u32()
                if (elemIdx >= types.size().toUInt()) {
                    corrupt("types: element of type $i is not an earlier type")
                }
                val e = types[elemIdx.toInt()]
                if (isVoidType(e)) {
                    corrupt("types: invalid array element type in type $i")
                }
                val arrName = when (tag) {
                    kTagArray -> "Array"
                    kTagImmArray -> "ImmutableArray"
                    else -> "ReadOnlyArray"
                }
                types.add(IrRefType(IrArrayType(arrName, imgUnwrapRef(e), nullable), false))
                continue
            }
            if (tag == kTagFunc || tag == kTagFuncFallible) {
                val ri = r.u32()
                if (ri >= types.size().toUInt()) {
                    corrupt("types: return type of type $i is not an earlier type")
                }
                val ret = types[ri.toInt()]
                if (!isVoidType(ret) && !isRegisterType(ret)) {
                    corrupt("types: invalid return type in function type $i")
                }
                val paramCount = r.count(4, "function parameter")
                val params = ArrayList<IrType>()
                for (k in 0 until paramCount) {
                    val pi = r.u32()
                    if (pi >= types.size().toUInt()) {
                        corrupt("types: parameter of type $i is not an earlier type")
                    }
                    val p = types[pi.toInt()]
                    if (!isRegisterType(p)) {
                        corrupt("types: invalid parameter type in function type $i")
                    }
                    params.add(p)
                }
                types.add(IrRefType(IrFuncType(params, ret, nullable, tag == kTagFuncFallible), false))
                continue
            }
            corrupt("types: unknown type tag $tag")
        }
        r.expectEnd()
    }

    fun readRefs(sec: ImgSectionEntry) {
        val r = sectionReader(sec, "references")
        val n = r.count(12, "reference")
        for (i in 0 until n) {
            val callee = str(r.u32())
            val method = str(r.u32())
            val sig = str(r.u32())
            if (!sig.isEmpty() && !(sig.length >= 2 && sig.startsWith("[") && sig.endsWith("]"))) {
                corrupt("references: malformed signature '$sig'")
            }
            refs.add(ImgMethodRef(callee, method, sig))
        }
        r.expectEnd()
    }

    private fun readMeta(r: ImgReader): IrMeta {
        val b = r.u8()
        val visibility = b and 3
        val generated = (b shr 2) and 31
        if (visibility >= Visibility.entries.size) {
            corrupt("invalid visibility $visibility")
        }
        if (generated >= GeneratedKind.entries.size) {
            corrupt("invalid generated kind $generated")
        }
        var owner = ""
        var file = ""
        if ((b and 0x80) != 0) {
            owner = str(r.u32())
            file = str(r.u32())
        }
        return IrMeta(Visibility.entries[visibility], GeneratedKind.entries[generated], owner, file)
    }

    private fun readTypeList(r: ImgReader): ArrayList<IrType> {
        val n = r.count(4, "type")
        val out = ArrayList<IrType>()
        for (i in 0 until n) {
            out.add(type(r.u32()))
        }
        return out
    }

    private fun readTypeParams(r: ImgReader, numThis: Int): ArrayList<IrTypeParam> {
        val n = r.count(8, "type parameter")
        val out = ArrayList<IrTypeParam>()
        for (i in 0 until n) {
            val name = str(r.u32())
            val b = r.u32()
            val bound: IrType? = if (b == kNoBound) null else type(b)
            out.add(IrTypeParam(name, bound, i < numThis))
        }
        return out
    }

    fun readModules(sec: ImgSectionEntry): ArrayList<ImgModuleDef> {
        val r = sectionReader(sec, "modules")
        val n = r.count(13, "module")
        val out = ArrayList<ImgModuleDef>()
        val seen = HashSet<String>()
        for (i in 0 until n) {
            val name = str(r.u32())
            val version = str(r.u32())
            val imp = r.u8()
            if (imp > 1) {
                corrupt("module '$name': invalid flags")
            }
            val depCount = r.count(4, "dependency")
            val deps = ArrayList<String>()
            for (k in 0 until depCount) {
                deps.add(str(r.u32()))
            }
            if (name.isEmpty() || !seen.add(name)) {
                corrupt("duplicate or empty module '$name'")
            }
            out.add(ImgModuleDef(name, version, imp != 0, deps))
        }
        r.expectEnd()
        return out
    }

    fun readGlobals(sec: ImgSectionEntry): ArrayList<ImgGlobal> {
        val r = sectionReader(sec, "globals")
        val n = r.count(12, "global")
        val out = ArrayList<ImgGlobal>()
        for (i in 0 until n) {
            val name = str(r.u32())
            val ty = type(r.u32())
            val init = str(r.u32())
            val meta = readMeta(r)
            out.add(ImgGlobal(name, ty, init, meta))
        }
        entry = str(r.u32())
        r.expectEnd()
        return out
    }

    fun readClasses(sec: ImgSectionEntry): ArrayList<ImgClass> {
        val r = sectionReader(sec, "classes")
        val n = r.count(42, "class")
        val out = ArrayList<ImgClass>()
        for (i in 0 until n) {
            val name = str(r.u32())
            val flags = r.u8()
            if ((flags and 15.inv()) != 0) {
                corrupt("class '$name': invalid class flags")
            }
            val parent = str(r.u32())
            val siCount = r.count(4, "super-interface")
            val superIfaces = ArrayList<String>()
            for (k in 0 until siCount) superIfaces.add(str(r.u32()))
            val fieldCount = r.count(9, "field")
            val fields = ArrayList<ImgField>()
            for (k in 0 until fieldCount) {
                val fn = str(r.u32())
                val ft = type(r.u32())
                val fieldFlags = r.u8()
                if ((fieldFlags and 3.inv()) != 0) corrupt("class '$name': invalid field flags")
                val ro = (fieldFlags and 1) != 0
                val fm = readMeta(r)
                fields.add(ImgField(fn, ft, ro, fm, (fieldFlags and 2) != 0))
            }
            val vdCount = r.count(16, "virtual method")
            val vdecls = ArrayList<ImgVMethod>()
            for (k in 0 until vdCount) {
                val vn = str(r.u32())
                val impl = str(r.u32())
                val ret = type(r.u32())
                val params = readTypeList(r)
                val own = readTypeParams(r, 0)
                val vm = readMeta(r)
                val vmFlags = r.u8()
                if ((vmFlags and 1.inv()) != 0) {
                    corrupt("class '$name': invalid virtual method flags")
                }
                vdecls.add(ImgVMethod(vn, impl, ret, params, vm, own, (vmFlags and 1) != 0))
            }
            val ovCount = r.count(16, "override")
            val overrides = ArrayList<ImgOverride>()
            for (k in 0 until ovCount) {
                overrides.add(ImgOverride(str(r.u32()), str(r.u32()), str(r.u32()), str(r.u32())))
            }
            val iiCount = r.count(12, "iface impl")
            val ifaceImpls = ArrayList<ImgIfaceImpl>()
            for (k in 0 until iiCount) {
                val iface = str(r.u32())
                val ifaceArgs = readTypeList(r)
                val entryCount = r.count(12, "iface entry")
                val entries = ArrayList<ImgIfaceEntry>()
                for (j in 0 until entryCount) {
                    entries.add(ImgIfaceEntry(str(r.u32()), str(r.u32()), str(r.u32())))
                }
                ifaceImpls.add(ImgIfaceImpl(iface, ifaceArgs, entries))
            }
            val tps = readTypeParams(r, 0)
            val parentArgs = readTypeList(r)
            val saCount = r.count(4, "super-interface argument list")
            val superIfaceArgs = ArrayList<ArrayList<IrType>>()
            for (k in 0 until saCount) {
                superIfaceArgs.add(readTypeList(r))
            }
            val meta = readMeta(r)
            val c = ImgClass(
                name, (flags and 1) != 0, (flags and 2) != 0, parent, superIfaces,
                fields, vdecls, overrides, ifaceImpls, tps, parentArgs, superIfaceArgs, meta
            )
            if ((flags and 4) != 0) {
                c.boxOf = type(r.u32())
                c.boxField = str(r.u32())
            }
            if ((flags and 8) != 0) {
                val count = r.u32()
                c.immortalInit = str(r.u32())
                if (count == 0u || count > kMaxImmortal.toUInt()) corrupt("class '$name': invalid immortal instance count")
                c.immortalCount = count.toInt()
            }
            out.add(c)
        }
        r.expectEnd()
        return out
    }

    fun readStructs(sec: ImgSectionEntry): ArrayList<ImgStruct> {
        val r = sectionReader(sec, "structs")
        val n = r.count(24, "struct")
        val out = ArrayList<ImgStruct>()
        for (i in 0 until n) {
            val name = str(r.u32())
            val size = r.u32()
            val align = r.u32()
            val equalsFn = str(r.u32())
            val hashFn = str(r.u32())
            val fieldCount = r.count(12, "struct field")
            val fields = ArrayList<ImgStructField>()
            for (k in 0 until fieldCount) {
                val fn = str(r.u32())
                val ft = type(r.u32())
                val offset = r.u32()
                val fm = readMeta(r)
                fields.add(ImgStructField(fn, ft, offset, fm))
            }
            val meta = readMeta(r)
            val st = ImgStruct(name, size, align, equalsFn, hashFn, fields, meta)
            st.typeParams = readTypeParams(r, 0)
            out.add(st)
        }
        r.expectEnd()
        return out
    }

    fun readFunctions(sec: ImgSectionEntry): ArrayList<ImgFunction> {
        val r = sectionReader(sec, "functions")
        val n = r.count(55, "function")
        val out = ArrayList<ImgFunction>()
        for (i in 0 until n) {
            val name = str(r.u32())
            val ret = type(r.u32())
            val numParamsU = r.u32()
            val fnFlags = r.u8()
            if ((fnFlags and 7.inv()) != 0) {
                corrupt("function '$name': invalid function flags")
            }
            val bindingKind = when (fnFlags and 5) {
                0 -> BindingKind.None
                1 -> BindingKind.Native
                4 -> BindingKind.C
                else -> BindingKind.Intrinsic
            }
            val fallible = (fnFlags and 2) != 0
            val numThisTparams = r.u16()
            val tps = readTypeParams(r, numThisTparams)
            val captures = readTypeList(r)
            val regCount = r.count(8, "register")
            if (regCount > kMaxImgRegs) {
                corrupt("function '$name': too many registers")
            }
            if (numParamsU > regCount.toUInt()) {
                corrupt("function '$name': more parameters than registers")
            }
            val regs = ArrayList<IrReg>()
            for (k in 0 until regCount) {
                regs.add(IrReg(str(r.u32()), type(r.u32())))
            }
            val strCount = r.count(4, "string literal")
            val fnStrings = ArrayList<String>()
            for (k in 0 until strCount) fnStrings.add(str(r.u32()))
            val bindingName = str(r.u32())
            if ((!bindingName.isEmpty() && (bindingKind == BindingKind.None || !isIrIdentifier(bindingName))) ||
                ((bindingKind == BindingKind.C || bindingKind == BindingKind.Intrinsic) && bindingName.isEmpty())) {
                corrupt("function '$name': invalid native binding")
            }
            val meta = readMeta(r)
            val callCount = r.count(12, "call")
            val calls = ArrayList<ImgCall>()
            for (k in 0 until callCount) {
                val refIdx = r.u32()
                if (refIdx >= refs.size().toUInt()) {
                    corrupt("function '$name': reference index $refIdx out of range")
                }
                val mr = refs[refIdx.toInt()]
                val argCount = r.count(2, "argument")
                val args = ArrayList<Int>()
                for (j in 0 until argCount) args.add(r.u16())
                val typeArgs = readTypeList(r)
                var errReg: Int? = null
                var okBlock = 0
                var errBlock = 0
                val e = r.u16()
                if (e != 65535) {
                    errReg = e
                    okBlock = r.u16()
                    errBlock = r.u16()
                }
                calls.add(ImgCall(refIdx.toInt(), mr.callee, mr.method, mr.sig, args, typeArgs, errReg, okBlock, errBlock))
            }
            val memberCount = r.count(12, "member")
            val members = ArrayList<ImgMember>()
            for (k in 0 until memberCount) {
                members.add(ImgMember(str(r.u32()), str(r.u32()), readTypeList(r)))
            }
            val globalCount = r.count(4, "global ref")
            val fnGlobals = ArrayList<String>()
            for (k in 0 until globalCount) fnGlobals.add(str(r.u32()))
            val typeOps = readTypeList(r)
            val constCount = r.count(8, "constant")
            val consts = ArrayList<Long>()
            for (k in 0 until constCount) consts.add(r.u64().toLong())
            val swCount = r.count(6, "switch")
            val switches = ArrayList<ImgSwitch>()
            for (k in 0 until swCount) {
                val defBlock = r.u16()
                val caseCount = r.count(6, "switch case")
                val cases = ArrayList<ImgSwitchCase>()
                for (j in 0 until caseCount) {
                    val v = r.u32().toInt()
                    val t = r.u16()
                    cases.add(ImgSwitchCase(v, t))
                }
                switches.add(ImgSwitch(defBlock, cases))
            }
            val handlers = ArrayList<ImgHandler>()
            val handlerCount = r.count(12, "exception handler")
            for (k in 0 until handlerCount) {
                val start = r.u16()
                val end = r.u16()
                val cls = str(r.u32())
                val handlerBlock = r.u16()
                val exReg = r.u16()
                handlers.add(ImgHandler(start, end, cls, handlerBlock, exReg))
            }
            val blockCount = r.count(8, "block")
            if (blockCount > kMaxImgBlocks) {
                corrupt("function '$name': too many blocks")
            }
            val blocks = ArrayList<ImgBlock>()
            for (k in 0 until blockCount) {
                val label = str(r.u32())
                val instrCount = r.count(1, "instruction")
                val byteLenU = r.u32()
                if (byteLenU > 2147483647u) {
                    corrupt("function '$name': instruction stream length overflow")
                }
                val code = r.sub(byteLenU.toInt(), "function '$name': instruction stream")
                val instrs = ArrayList<ImgInstr>()
                for (j in 0 until instrCount) {
                    instrs.add(readInstr(code, name))
                }
                code.expectEnd()
                blocks.add(ImgBlock(label, instrs))
            }
            val sources = readSourcePositions(r, name, blocks)
            out.add(
                ImgFunction(
                    name, ret, numParamsU.toInt(), bindingKind, fallible, numThisTparams,
                    tps, captures, regs, fnStrings, bindingName, meta,
                    calls, members, fnGlobals, typeOps, consts, switches, handlers, blocks, sources
                )
            )
        }
        r.expectEnd()
        return out
    }

    // The function's source files, and its position table into the marks of `blocks` (writeSourcePositions).
    private fun readSourcePositions(r: ImgReader, fnName: String, blocks: ArrayList<ImgBlock>): ArrayList<String> {
        val count = r.count(4, "source file")
        val sources = ArrayList<String>()
        for (k in 0 until count) sources.add(str(r.u32()))
        if (count > 65536) corrupt("function '$fnName': too many source files")
        val byteLen = r.u32()
        if (byteLen > 2147483647u) corrupt("function '$fnName': position table length overflow")
        val table = r.sub(byteLen.toInt(), "function '$fnName': source positions")
        var block = 0
        var start = 0  // the number of `block`'s first instruction
        var at = 0L
        var file = 0u
        var line = 0L
        var first = true
        while (!table.atEnd()) {
            val head = table.uvarint()
            val step = head shr 1
            if (!first && step == 0u) corrupt("function '$fnName': source positions: marks out of order")
            first = false
            at += step.toLong()
            while (block < blocks.size() && at >= (start + blocks[block].instrs.size()).toLong()) {
                start += blocks[block].instrs.size()
                block++
            }
            if (block == blocks.size()) corrupt("function '$fnName': source positions: instruction out of range")
            if ((head and 1u) != 0u) file = table.uvarint()
            line += table.svarint().toLong()
            val column = table.uvarint()
            if (file >= count.toUInt()) corrupt("function '$fnName': source positions: file out of range")
            if (line !in 0L..2147483647L) corrupt("function '$fnName': source positions: line out of range")
            if (column > 65535u) corrupt("function '$fnName': source positions: column out of range")
            blocks[block].marks.add(ImgMark(at.toInt() - start, file.toInt(), line.toInt(), column.toInt()))
        }
        return sources
    }

    private fun readInstr(r: ImgReader, fnName: String): ImgInstr {
        val opcode = r.u8()
        val code = opcode and 0x7F
        if (code >= Opcode.entries.size || isInternalOp(Opcode.entries[code])) {
            corrupt("function '$fnName': invalid opcode $code")
        }
        val mod = if ((opcode and 0x80) != 0) r.u8() else 0
        val info = if (mod < TypeKind.entries.size) irOpLookup(Opcode.entries[code], TypeKind.entries[mod]) else null
        if (info == null) {
            corrupt("function '$fnName': invalid opcode modifier $mod")
        }
        var dst = kImgNoReg
        var a = kImgNoReg
        var b = kImgNoReg
        var c = kImgNoReg
        var imm = 0
        var immB = false

        val shape = info.shape
        when (shape) {
            Shape.Const -> {
                dst = readReg(r, fnName)
                if (info.op != Opcode.ConstNull && info.op != Opcode.Default && info.op != Opcode.OptNone) {
                    imm = if (usesConstPool(info, false)) readIndex(r, fnName) else r.svarint()
                }
            }
            Shape.Mov, Shape.Unary -> {
                dst = readReg(r, fnName)
                a = readReg(r, fnName)
            }
            Shape.Binary -> {
                dst = readReg(r, fnName)
                a = readReg(r, fnName)
                val v = r.uvarint()
                if (v != 0u) {
                    b = regFrom(r, v, fnName)
                } else {
                    immB = true
                    imm = if (usesConstPool(info, true)) readIndex(r, fnName) else r.svarint()
                }
            }
            Shape.Store -> {
                a = readReg(r, fnName)
                val v = r.uvarint()
                if (v != 0u) {
                    b = regFrom(r, v, fnName)
                } else {
                    immB = true
                    imm = if (usesConstPool(info, true)) readIndex(r, fnName) else r.svarint()
                }
                c = readReg(r, fnName)
            }
            Shape.Call, Shape.ClosureNew -> {
                dst = readReg(r, fnName)
                imm = readIndex(r, fnName)
            }
            Shape.Jmp -> {
                b = readBlock(r, fnName)
            }
            Shape.Br -> {
                a = readReg(r, fnName)
                b = readBlock(r, fnName)
                c = readBlock(r, fnName)
            }
            Shape.Switch -> {
                a = readReg(r, fnName)
                imm = readIndex(r, fnName)
            }
            Shape.Ret -> {
                a = readReg(r, fnName)
            }
            Shape.Trap -> {
                imm = readIndex(r, fnName)
            }
            Shape.ConstStr, Shape.New, Shape.GlobalLoad -> {
                dst = readReg(r, fnName)
                imm = readIndex(r, fnName)
                if (info.op == Opcode.ConstObj) {  // the instance index
                    val k = r.uvarint()
                    if (k >= kMaxImmortal.toUInt()) corrupt("function '$fnName': instance index out of range")
                    a = k.toInt()
                }
            }
            Shape.FieldLoad, Shape.TypeOp, Shape.ClosureCap, Shape.ClosureCall -> {
                dst = readReg(r, fnName)
                a = readReg(r, fnName)
                imm = readIndex(r, fnName)
            }
            Shape.FieldStore -> {
                a = readReg(r, fnName)
                imm = readIndex(r, fnName)
                c = readReg(r, fnName)
            }
            Shape.GlobalStore -> {
                a = readReg(r, fnName)
                imm = readIndex(r, fnName)
            }
            Shape.Effect -> {
                a = readReg(r, fnName)
            }
            Shape.RefStore -> {
                a = readReg(r, fnName)
                c = readReg(r, fnName)
            }
        }
        return ImgInstr(info.op, info.mod, info, dst, a, b, c, imm, immB)
    }

    private fun readReg(r: ImgReader, fnName: String): Int {
        val v = r.uvarint()
        if (v > 65535u) {
            corrupt("function '$fnName': register index out of range")
        }
        return if (v == 0u) kImgNoReg else (v - 1u).toInt()
    }

    private fun regFrom(r: ImgReader, v: UInt, fnName: String): Int {
        if (v == 0u || v > 65535u) {
            corrupt("function '$fnName': register index out of range")
        }
        return (v - 1u).toInt()
    }

    private fun readIndex(r: ImgReader, fnName: String): Int {
        val v = r.uvarint()
        if (v > 2147483647u) {
            corrupt("function '$fnName': side-table index out of range")
        }
        return v.toInt()
    }

    private fun readBlock(r: ImgReader, fnName: String): Int {
        val v = r.uvarint()
        if (v > 65535u) {
            corrupt("function '$fnName': block index out of range")
        }
        return v.toInt()
    }
}

fun readImage(bytes: ReadOnlyArray<UByte>): ImageError!ImgImage = try readImage(bytes, true)

fun readImage(bytes: ReadOnlyArray<UByte>, verifyChecksum: Boolean): ImageError!ImgImage {
    if (bytes.size < kHeaderSize) return ImageError("corrupt image: truncated header")
    if (!isValidMagic(bytes)) return ImageError("not a kit image (bad magic)")
    try {
        return try decodeImage(bytes, verifyChecksum)
    } catch (e: CorruptImageException) {
        return ImageError("corrupt image: ${e.message}")
    }
}

// The decoded image. A damaged section throws; the problems found before any section is
// read are reported by their full message.
private fun decodeImage(bytes: ReadOnlyArray<UByte>, verifyChecksum: Boolean): ImageError!ImgImage {
    val h = ImgReader(bytes, 8, kHeaderSize, "header")
    val version = h.u32()
    val flags = h.u32()
    val sectionCount = h.u32()
    val reserved = h.u32()
    val checksum = h.u64()

    if (version != kFormatVersion) {
        return ImageError("unsupported image format version $version (this kit reads version $kFormatVersion)")
    }
    val checksumOk = checksum == imageChecksum(bytes)
    if (verifyChecksum && !checksumOk) return ImageError("corrupt image: checksum mismatch")
    if ((flags and kFlagPart.inv()) != 0u || reserved != 0u) return ImageError("corrupt image: unknown header flags")
    val maxSections = ((bytes.size - kHeaderSize) / kSectionEntrySize).toUInt()
    if (sectionCount > maxSections) return ImageError("corrupt image: section table out of bounds")

    val tableEnd = kHeaderSize + sectionCount.toInt() * kSectionEntrySize
    val table = ImgReader(bytes, kHeaderSize, tableEnd, "section table")
    val sections = ArrayList<ImgSectionEntry>()
    val known = arrayOfNulls<ImgSectionEntry>(SectionKind.entries.size)
    for (i in 0 until sectionCount.toInt()) {
        val kindU = table.u32()
        val secFlags = table.u32()
        if (secFlags != 0u) return ImageError("corrupt image: unknown section flags")
        val offset = table.u64()
        val size = table.u64()
        if (offset > bytes.size.toULong() || size > bytes.size.toULong() - offset) {
            return ImageError("corrupt image: section $i out of bounds")
        }
        val kind = if (kindU > 2147483647u) -1 else kindU.toInt()
        val entry = ImgSectionEntry(kind, offset, size)
        sections.add(entry)
        // Unknown kinds, Resources (optional) and Code are skipped here.
        if (kind !in 1..SectionKind.entries.size) continue
        val section = SectionKind.entries[kind - 1]
        if (section == SectionKind.Code || section == SectionKind.Resources) continue
        if (known[section.ordinal] != null) return ImageError("corrupt image: duplicate section kind $kind")
        known[section.ordinal] = entry
    }
    for (section in SectionKind.entries) {
        if (section != SectionKind.Code && section != SectionKind.Resources && known[section.ordinal] == null) {
            return ImageError("corrupt image: missing section kind ${section.id()}")
        }
    }

    val loader = ImgLoader(bytes)
    loader.readStrings(known[SectionKind.Strings.ordinal]!!)
    loader.readTypes(known[SectionKind.Types.ordinal]!!)
    loader.readRefs(known[SectionKind.Refs.ordinal]!!)
    val modules = loader.readModules(known[SectionKind.Modules.ordinal]!!)
    val structs = loader.readStructs(known[SectionKind.Structs.ordinal]!!)
    val globals = loader.readGlobals(known[SectionKind.Globals.ordinal]!!)
    val classes = loader.readClasses(known[SectionKind.Classes.ordinal]!!)
    val functions = loader.readFunctions(known[SectionKind.Functions.ordinal]!!)

    return ImgImage(
        version, flags, checksum, checksumOk, sections,
        loader.strings, loader.types, loader.refs, modules,
        globals, loader.entry, classes, structs, functions
    )
}
