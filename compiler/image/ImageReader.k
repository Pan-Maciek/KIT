// Binary module image reader (`.kimg`), mirroring `src/image/image.cpp`
// (`Reader`, `Loader`, `load_impl`) into a decoded model (`ImgImage`) for
// inspection and round-trip checks without touching the C++ loader.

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

class ImgField(val name: String, val type: IrType, val readonly: Boolean, val meta: IrMeta)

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
}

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

class ImgBlock(val label: String, val instrs: ArrayList<ImgInstr>)

// An exception handler (version 28): blocks startBlock until endBlock, the handler block and its register.
class ImgHandler(val startBlock: Int, val endBlock: Int, val catchClass: String, val handlerBlock: Int, val exReg: Int)

class ImgFunction(
    val name: String,
    val ret: IrType,
    val numParams: Int,
    val isExtern: Boolean,
    val fallible: Boolean,
    val numThisTparams: Int,
    val typeParams: ArrayList<IrTypeParam>,
    val captures: ArrayList<IrType>,
    val regs: ArrayList<IrReg>,
    val strings: ArrayList<String>,
    val nativeName: String,
    val meta: IrMeta,
    val calls: ArrayList<ImgCall>,
    val members: ArrayList<ImgMember>,
    val globals: ArrayList<String>,
    val typeOps: ArrayList<IrType>,
    val consts: ArrayList<Long>,
    val switches: ArrayList<ImgSwitch>,
    val handlers: ArrayList<ImgHandler>,
    val blocks: ArrayList<ImgBlock>
)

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

class ImgReadResult(val image: ImgImage?, val error: String?)

private class ImgReadState {
    var error: String? = null

    fun failed(): Boolean = error != null

    fun fail(msg: String) {
        if (error == null) error = msg
    }
}

// Bounds-checked cursor over a byte slice (mirrors `Reader` in `image.cpp`).
private class ImgReader(
    val data: ReadOnlyArray<UByte>,
    var pos: Int,
    val end: Int,
    val what: String,
    val state: ImgReadState
) {
    fun remaining(): Int = end - pos
    fun atEnd(): Boolean = pos >= end
    fun failed(): Boolean = state.failed()

    fun fail(msg: String) {
        state.fail(msg)
        pos = end
    }

    private fun need(n: Int): Boolean {
        if (failed()) return false
        if (n !in 0..remaining()) {
            fail("$what: unexpected end of section")
            return false
        }
        return true
    }

    fun u8(): Int {
        if (!need(1)) return 0
        val v = data[pos].toInt()
        pos = pos + 1
        return v
    }

    fun u16(): Int {
        if (!need(2)) return 0
        val v = data[pos].toInt() or (data[pos + 1].toInt() shl 8)
        pos = pos + 2
        return v
    }

    fun u32(): UInt {
        if (!need(4)) return 0u
        val b0 = data[pos].toUInt()
        val b1 = data[pos + 1].toUInt() shl 8
        val b2 = data[pos + 2].toUInt() shl 16
        val b3 = data[pos + 3].toUInt() shl 24
        pos = pos + 4
        return b0 or b1 or b2 or b3
    }

    fun u64(): ULong {
        val lo = u32().toULong()
        val hi = u32().toULong()
        return lo or (hi shl 32)
    }

    // Unsigned LEB128, at most 5 bytes and 32 bits.
    fun uvarint(): UInt {
        var v = 0u
        var shift = 0
        while (shift < 32) {
            val b = u8()
            if (failed()) return 0u
            if (shift == 28 && (b and 0xF0) != 0) {
                fail("$what: varint overflow")
                return 0u
            }
            v = v or ((b and 0x7F).toUInt() shl shift)
            if ((b and 0x80) == 0) return v
            shift = shift + 7
        }
        fail("$what: varint overflow")
        return 0u
    }

    fun svarint(): Int {
        val u = uvarint()
        if ((u and 1u) != 0u) return ((u shr 1) xor 4294967295u).toInt()
        return (u shr 1).toInt()
    }

    fun sub(n: Int, subWhat: String): ImgReader {
        if (!need(n)) return ImgReader(data, end, end, subWhat, state)
        val out = ImgReader(data, pos, pos + n, subWhat, state)
        pos = pos + n
        return out
    }

    fun readUtf8(n: Int): String {
        if (!need(n)) return ""
        if (n == 0) return ""
        val slice = copyOfRange(data, pos, pos + n)
        pos = pos + n
        val s = stringFromBytes(slice, n)
        if (s == null) {
            fail("$what: invalid UTF-8 string")
            return ""
        }
        return s
    }

    fun count(minSize: Int, of: String): Int {
        val n = u32()
        if (failed()) return 0
        if (minSize != 0 && n > (remaining() / minSize).toUInt()) {
            fail("$what: $of count $n exceeds the section size")
            return 0
        }
        if (n > 2147483647u) {
            fail("$what: $of count $n exceeds range")
            return 0
        }
        return n.toInt()
    }

    fun expectEnd() {
        if (!failed() && !atEnd()) fail("trailing bytes in a section")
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

private class ImgLoader(val bytes: ReadOnlyArray<UByte>, val state: ImgReadState, val version: UInt) {
    val strings: ArrayList<String> = ArrayList<String>()
    val types: ArrayList<IrType> = ArrayList<IrType>()
    val refs: ArrayList<ImgMethodRef> = ArrayList<ImgMethodRef>()
    var entry: String = ""

    private fun fail(msg: String) {
        state.fail(msg)
    }

    private fun str(i: UInt): String {
        if (state.failed()) return ""
        if (i >= strings.size().toUInt()) {
            fail("string index $i out of range")
            return ""
        }
        return strings[i.toInt()]
    }

    private fun type(i: UInt): IrType {
        if (state.failed()) return IrNamed("void", false)
        if (i >= types.size().toUInt()) {
            fail("type index $i out of range")
            return IrNamed("void", false)
        }
        return types[i.toInt()]
    }

    private fun sectionReader(sec: ImgSectionEntry, what: String): ImgReader {
        val start = sec.offset.toInt()
        val end = start + sec.size.toInt()
        return ImgReader(bytes, start, end, what, state)
    }

    fun readStrings(sec: ImgSectionEntry) {
        val r = sectionReader(sec, "strings")
        val n = r.count(4, "string")
        for (i in 0 until n) {
            if (state.failed()) return
            val lenU = r.u32()
            if (lenU > 2147483647u) {
                r.fail("strings: string length $lenU exceeds range")
                return
            }
            strings.add(r.readUtf8(lenU.toInt()))
        }
        r.expectEnd()
    }

    fun readTypes(sec: ImgSectionEntry) {
        val r = sectionReader(sec, "types")
        val n = r.count(1, "type")
        for (i in 0 until n) {
            if (state.failed()) return
            val rawTag = r.u8()
            if (state.failed()) return
            val nullable = (rawTag and kTagNullable) != 0
            val tag = rawTag and 0x7F
            if (nullable && (tag == TypeKind.Void.ordinal || tag == kTagByref)) {
                fail("types: type $i cannot be nullable")
                return
            }
            if (tag == kTagStruct) {
                val name = str(r.u32())
                if (state.failed()) return
                if (!validClassName(name)) {
                    fail("types: invalid struct name in type $i")
                    return
                }
                val args = ArrayList<IrType>()
                if (version >= 26u) {
                    val argCount = r.count(4, "type argument")
                    for (k in 0 until argCount) {
                        val ai = r.u32()
                        if (state.failed()) return
                        if (ai >= types.size().toUInt()) {
                            fail("types: argument of type $i is not an earlier type")
                            return
                        }
                        val a = types[ai.toInt()]
                        if (!isRegisterType(a)) {
                            fail("types: invalid type argument in type $i")
                            return
                        }
                        args.add(imgUnwrapRef(a))
                    }
                }
                types.add(IrStructType(IrQualName(name, args).render(), nullable))
                continue
            }
            if (tag == kTagByref) {
                val elemIdx = r.u32()
                if (state.failed()) return
                if (elemIdx >= types.size().toUInt()) {
                    fail("types: target of type $i is not an earlier type")
                    return
                }
                val e = types[elemIdx.toInt()]
                if (isVoidType(e) || e is IrByrefType) {
                    fail("types: invalid byref target in type $i")
                    return
                }
                types.add(IrByrefType(e))
                continue
            }
            if (tag == kTagParam) {
                val name = str(r.u32())
                val index = r.u32()
                if (state.failed()) return
                if (!validClassName(name) || index > 65535u) {
                    fail("types: invalid type parameter in type $i")
                    return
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
            if (tag == kTagClass) {
                val name = str(r.u32())
                if (state.failed()) return
                if (!validClassName(name)) {
                    fail("types: invalid class name in type $i")
                    return
                }
                val argCount = r.count(4, "type argument")
                val args = ArrayList<IrType>()
                for (k in 0 until argCount) {
                    val ai = r.u32()
                    if (state.failed()) return
                    if (ai >= types.size().toUInt()) {
                        fail("types: argument of type $i is not an earlier type")
                        return
                    }
                    val a = types[ai.toInt()]
                    if (!isRegisterType(a)) {
                        fail("types: invalid type argument in type $i")
                        return
                    }
                    args.add(imgUnwrapRef(a))
                }
                types.add(IrRefType(IrNamed(IrQualName(name, args).render(), nullable), false))
                continue
            }
            if (tag == kTagArray || tag == kTagImmArray || tag == kTagRoArray) {
                val elemIdx = r.u32()
                if (state.failed()) return
                if (elemIdx >= types.size().toUInt()) {
                    fail("types: element of type $i is not an earlier type")
                    return
                }
                val e = types[elemIdx.toInt()]
                if (isVoidType(e)) {
                    fail("types: invalid array element type in type $i")
                    return
                }
                val arrName = when (tag) {
                    kTagArray -> "Array"
                    kTagImmArray -> "ImmutableArray"
                    else -> "ReadOnlyArray"
                }
                types.add(IrRefType(IrArrayType(arrName, imgUnwrapRef(e), nullable), false))
                continue
            }
            if (tag == kTagFunc || (tag == kTagFuncFallible && version >= 27u)) {
                val ri = r.u32()
                if (state.failed()) return
                if (ri >= types.size().toUInt()) {
                    fail("types: return type of type $i is not an earlier type")
                    return
                }
                val ret = types[ri.toInt()]
                if (!isVoidType(ret) && !isRegisterType(ret)) {
                    fail("types: invalid return type in function type $i")
                    return
                }
                val paramCount = r.count(4, "function parameter")
                val params = ArrayList<IrType>()
                for (k in 0 until paramCount) {
                    val pi = r.u32()
                    if (state.failed()) return
                    if (pi >= types.size().toUInt()) {
                        fail("types: parameter of type $i is not an earlier type")
                        return
                    }
                    val p = types[pi.toInt()]
                    if (!isRegisterType(p)) {
                        fail("types: invalid parameter type in function type $i")
                        return
                    }
                    params.add(p)
                }
                types.add(IrRefType(IrFuncType(params, ret, nullable, tag == kTagFuncFallible), false))
                continue
            }
            fail("types: unknown type tag $tag")
            return
        }
        r.expectEnd()
    }

    fun readRefs(sec: ImgSectionEntry) {
        val r = sectionReader(sec, "references")
        val n = r.count(12, "reference")
        for (i in 0 until n) {
            if (state.failed()) return
            val callee = str(r.u32())
            val method = str(r.u32())
            val sig = str(r.u32())
            if (state.failed()) return
            if (!sig.isEmpty() && !(sig.length >= 2 && sig.startsWith("[") && sig.endsWith("]"))) {
                fail("references: malformed signature '$sig'")
                return
            }
            refs.add(ImgMethodRef(callee, method, sig))
        }
        r.expectEnd()
    }

    private fun readMeta(r: ImgReader): IrMeta {
        val b = r.u8()
        if (state.failed()) return publicMeta()
        val visibility = b and 3
        val generated = (b shr 2) and 31
        if (visibility >= Visibility.entries.size) {
            fail("invalid visibility $visibility")
            return publicMeta()
        }
        if (generated >= GeneratedKind.entries.size) {
            fail("invalid generated kind $generated")
            return publicMeta()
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
            if (state.failed()) return out
            out.add(type(r.u32()))
        }
        return out
    }

    private fun readTypeParams(r: ImgReader, numThis: Int): ArrayList<IrTypeParam> {
        val n = r.count(8, "type parameter")
        val out = ArrayList<IrTypeParam>()
        for (i in 0 until n) {
            if (state.failed()) return out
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
            if (state.failed()) return out
            val name = str(r.u32())
            val version = str(r.u32())
            val imp = r.u8()
            if (imp > 1) {
                fail("module '$name': invalid flags")
                return out
            }
            val depCount = r.count(4, "dependency")
            val deps = ArrayList<String>()
            for (k in 0 until depCount) {
                if (state.failed()) return out
                deps.add(str(r.u32()))
            }
            if (name.isEmpty() || !seen.add(name)) {
                fail("duplicate or empty module '$name'")
                return out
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
            if (state.failed()) return out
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
            if (state.failed()) return out
            val name = str(r.u32())
            val flags = r.u8()
            if ((flags and (if (version >= 25u) 7 else 3).inv()) != 0) {
                fail("class '$name': invalid class flags")
                return out
            }
            val parent = str(r.u32())
            val siCount = r.count(4, "super-interface")
            val superIfaces = ArrayList<String>()
            for (k in 0 until siCount) superIfaces.add(str(r.u32()))
            val fieldCount = r.count(9, "field")
            val fields = ArrayList<ImgField>()
            for (k in 0 until fieldCount) {
                if (state.failed()) return out
                val fn = str(r.u32())
                val ft = type(r.u32())
                val ro = r.u8() != 0
                val fm = readMeta(r)
                fields.add(ImgField(fn, ft, ro, fm))
            }
            val vdCount = r.count(16, "virtual method")
            val vdecls = ArrayList<ImgVMethod>()
            for (k in 0 until vdCount) {
                if (state.failed()) return out
                val vn = str(r.u32())
                val impl = str(r.u32())
                val ret = type(r.u32())
                val params = readTypeList(r)
                val own = if (version >= 24u) readTypeParams(r, 0) else ArrayList<IrTypeParam>()
                val vm = readMeta(r)
                var vmFlags = 0
                if (version >= 27u) vmFlags = r.u8()
                if ((vmFlags and 1.inv()) != 0) {
                    fail("class '$name': invalid virtual method flags")
                    return out
                }
                vdecls.add(ImgVMethod(vn, impl, ret, params, vm, own, (vmFlags and 1) != 0))
            }
            val ovCount = r.count(16, "override")
            val overrides = ArrayList<ImgOverride>()
            for (k in 0 until ovCount) {
                if (state.failed()) return out
                overrides.add(ImgOverride(str(r.u32()), str(r.u32()), str(r.u32()), str(r.u32())))
            }
            val iiCount = r.count(12, "iface impl")
            val ifaceImpls = ArrayList<ImgIfaceImpl>()
            for (k in 0 until iiCount) {
                if (state.failed()) return out
                val iface = str(r.u32())
                val ifaceArgs = readTypeList(r)
                val entryCount = r.count(12, "iface entry")
                val entries = ArrayList<ImgIfaceEntry>()
                for (j in 0 until entryCount) {
                    if (state.failed()) return out
                    entries.add(ImgIfaceEntry(str(r.u32()), str(r.u32()), str(r.u32())))
                }
                ifaceImpls.add(ImgIfaceImpl(iface, ifaceArgs, entries))
            }
            val tps = readTypeParams(r, 0)
            val parentArgs = readTypeList(r)
            val saCount = r.count(4, "super-interface argument list")
            val superIfaceArgs = ArrayList<ArrayList<IrType>>()
            for (k in 0 until saCount) {
                if (state.failed()) return out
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
            if (state.failed()) return out
            val name = str(r.u32())
            val size = r.u32()
            val align = r.u32()
            val equalsFn = str(r.u32())
            val hashFn = str(r.u32())
            val fieldCount = r.count(12, "struct field")
            val fields = ArrayList<ImgStructField>()
            for (k in 0 until fieldCount) {
                if (state.failed()) return out
                val fn = str(r.u32())
                val ft = type(r.u32())
                val offset = r.u32()
                val fm = readMeta(r)
                fields.add(ImgStructField(fn, ft, offset, fm))
            }
            val meta = readMeta(r)
            val st = ImgStruct(name, size, align, equalsFn, hashFn, fields, meta)
            if (version >= 26u) st.typeParams = readTypeParams(r, 0)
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
            if (state.failed()) return out
            val name = str(r.u32())
            val ret = type(r.u32())
            val numParamsU = r.u32()
            val fnFlags = r.u8()
            if ((fnFlags and (if (version >= 27u) 3 else 1).inv()) != 0) {
                fail("function '$name': invalid function flags")
                return out
            }
            val isExtern = (fnFlags and 1) != 0
            val fallible = (fnFlags and 2) != 0
            val numThisTparams = r.u16()
            val tps = readTypeParams(r, numThisTparams)
            val captures = readTypeList(r)
            val regCount = r.count(8, "register")
            if (regCount > kMaxImgRegs) {
                fail("function '$name': too many registers")
                return out
            }
            if (numParamsU > regCount.toUInt()) {
                fail("function '$name': more parameters than registers")
                return out
            }
            val regs = ArrayList<IrReg>()
            for (k in 0 until regCount) {
                if (state.failed()) return out
                regs.add(IrReg(str(r.u32()), type(r.u32())))
            }
            val strCount = r.count(4, "string literal")
            val fnStrings = ArrayList<String>()
            for (k in 0 until strCount) fnStrings.add(str(r.u32()))
            val nativeName = str(r.u32())
            if (!nativeName.isEmpty() && (!isExtern || !isIrIdentifier(nativeName))) {
                fail("function '$name': invalid native binding")
                return out
            }
            val meta = readMeta(r)
            val callCount = r.count(12, "call")
            val calls = ArrayList<ImgCall>()
            for (k in 0 until callCount) {
                if (state.failed()) return out
                val refIdx = r.u32()
                if (refIdx >= refs.size().toUInt()) {
                    fail("function '$name': reference index $refIdx out of range")
                    return out
                }
                val mr = refs[refIdx.toInt()]
                val argCount = r.count(2, "argument")
                val args = ArrayList<Int>()
                for (j in 0 until argCount) args.add(r.u16())
                val typeArgs = readTypeList(r)
                var errReg: Int? = null
                var okBlock = 0
                var errBlock = 0
                if (version >= 27u) {  // the error edge of a `.try` call
                    val e = r.u16()
                    if (e != 65535) {
                        errReg = e
                        okBlock = r.u16()
                        errBlock = r.u16()
                    }
                }
                calls.add(ImgCall(refIdx.toInt(), mr.callee, mr.method, mr.sig, args, typeArgs, errReg, okBlock, errBlock))
            }
            val memberCount = r.count(12, "member")
            val members = ArrayList<ImgMember>()
            for (k in 0 until memberCount) {
                if (state.failed()) return out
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
                if (state.failed()) return out
                val defBlock = r.u16()
                val caseCount = r.count(6, "switch case")
                val cases = ArrayList<ImgSwitchCase>()
                for (j in 0 until caseCount) {
                    if (state.failed()) return out
                    val v = r.u32().toInt()
                    val t = r.u16()
                    cases.add(ImgSwitchCase(v, t))
                }
                switches.add(ImgSwitch(defBlock, cases))
            }
            val handlers = ArrayList<ImgHandler>()
            if (version >= 28u) {
                val handlerCount = r.count(12, "exception handler")
                for (k in 0 until handlerCount) {
                    if (state.failed()) return out
                    val start = r.u16()
                    val end = r.u16()
                    val cls = str(r.u32())
                    val handlerBlock = r.u16()
                    val exReg = r.u16()
                    handlers.add(ImgHandler(start, end, cls, handlerBlock, exReg))
                }
            }
            val blockCount = r.count(8, "block")
            if (blockCount > kMaxImgBlocks) {
                fail("function '$name': too many blocks")
                return out
            }
            val blocks = ArrayList<ImgBlock>()
            for (k in 0 until blockCount) {
                if (state.failed()) return out
                val label = str(r.u32())
                val instrCount = r.count(1, "instruction")
                val byteLenU = r.u32()
                if (byteLenU > 2147483647u) {
                    r.fail("function '$name': instruction stream length overflow")
                    return out
                }
                val code = r.sub(byteLenU.toInt(), "function '$name': instruction stream")
                val instrs = ArrayList<ImgInstr>()
                for (j in 0 until instrCount) {
                    if (state.failed()) return out
                    instrs.add(readInstr(code, name))
                }
                code.expectEnd()
                blocks.add(ImgBlock(label, instrs))
            }
            out.add(
                ImgFunction(
                    name, ret, numParamsU.toInt(), isExtern, fallible, numThisTparams,
                    tps, captures, regs, fnStrings, nativeName, meta,
                    calls, members, fnGlobals, typeOps, consts, switches, handlers, blocks
                )
            )
        }
        r.expectEnd()
        return out
    }

    private fun readInstr(r: ImgReader, fnName: String): ImgInstr {
        val opcode = r.u8()
        if (state.failed()) return dummyInstr()
        val code = opcode and 0x7F
        if (code >= Opcode.entries.size || isInternalOp(Opcode.entries[code])) {
            r.fail("function '$fnName': invalid opcode $code")
            return dummyInstr()
        }
        val mod = if ((opcode and 0x80) != 0) r.u8() else 0
        val info = if (mod < TypeKind.entries.size) irOpLookup(Opcode.entries[code], TypeKind.entries[mod]) else null
        if (info == null) {
            r.fail("function '$fnName': invalid opcode modifier $mod")
            return dummyInstr()
        }
        var dst = kImgNoReg
        var a = kImgNoReg
        var b = kImgNoReg
        var c = kImgNoReg
        var imm = 0
        var immB = false

        if ((version < 27u && (info.op == Opcode.RetErr || isTryCall(info.op))) ||
            (version < 28u && info.op == Opcode.Throw)) {
            r.fail("function '$fnName': invalid opcode $code")
            return dummyInstr()
        }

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

    private fun dummyInstr(): ImgInstr =
        ImgInstr(Opcode.ConstNull, TypeKind.Void, irOpInfo("const.null"), kImgNoReg, kImgNoReg, kImgNoReg, kImgNoReg, 0, false)

    private fun readReg(r: ImgReader, fnName: String): Int {
        val v = r.uvarint()
        if (v > 65535u) {
            r.fail("function '$fnName': register index out of range")
            return kImgNoReg
        }
        return if (v == 0u) kImgNoReg else (v - 1u).toInt()
    }

    private fun regFrom(r: ImgReader, v: UInt, fnName: String): Int {
        if (v == 0u || v > 65535u) {
            r.fail("function '$fnName': register index out of range")
            return kImgNoReg
        }
        return (v - 1u).toInt()
    }

    private fun readIndex(r: ImgReader, fnName: String): Int {
        val v = r.uvarint()
        if (v > 2147483647u) {
            r.fail("function '$fnName': side-table index out of range")
            return 0
        }
        return v.toInt()
    }

    private fun readBlock(r: ImgReader, fnName: String): Int {
        val v = r.uvarint()
        if (v > 65535u) {
            r.fail("function '$fnName': block index out of range")
            return 0
        }
        return v.toInt()
    }
}

fun readImage(bytes: ReadOnlyArray<UByte>): ImgReadResult = readImage(bytes, true)

fun readImage(bytes: ReadOnlyArray<UByte>, verifyChecksum: Boolean): ImgReadResult {
    if (bytes.size < kHeaderSize) return ImgReadResult(null, "corrupt image: truncated header")
    if (!isValidMagic(bytes)) return ImgReadResult(null, "not a kit image (bad magic)")

    val state = ImgReadState()
    val h = ImgReader(bytes, 8, kHeaderSize, "header", state)
    val version = h.u32()
    val flags = h.u32()
    val sectionCount = h.u32()
    val reserved = h.u32()
    val checksum = h.u64()

    if (version !in kMinFormatVersion..kFormatVersion) {
        return ImgReadResult(null, "unsupported image format version $version (this kit reads version $kFormatVersion)")
    }
    val checksumOk = checksum == imageChecksum(bytes)
    if (verifyChecksum && !checksumOk) {
        return ImgReadResult(null, "corrupt image: checksum mismatch")
    }
    if ((flags and kFlagPart.inv()) != 0u || reserved != 0u) {
        return ImgReadResult(null, "corrupt image: unknown header flags")
    }
    val maxSections = ((bytes.size - kHeaderSize) / kSectionEntrySize).toUInt()
    if (sectionCount > maxSections) {
        return ImgReadResult(null, "corrupt image: section table out of bounds")
    }

    val tableEnd = kHeaderSize + sectionCount.toInt() * kSectionEntrySize
    val table = ImgReader(bytes, kHeaderSize, tableEnd, "section table", state)
    val sections = ArrayList<ImgSectionEntry>()
    val known = arrayOfNulls<ImgSectionEntry>(SectionKind.entries.size)
    for (i in 0 until sectionCount.toInt()) {
        val kindU = table.u32()
        val secFlags = table.u32()
        if (secFlags != 0u) return ImgReadResult(null, "corrupt image: unknown section flags")
        val offset = table.u64()
        val size = table.u64()
        if (offset > bytes.size.toULong() || size > bytes.size.toULong() - offset) {
            return ImgReadResult(null, "corrupt image: section $i out of bounds")
        }
        val kind = if (kindU > 2147483647u) -1 else kindU.toInt()
        val entry = ImgSectionEntry(kind, offset, size)
        sections.add(entry)
        // Unknown kinds, Resources (optional) and Code are skipped here.
        if (kind !in 1..SectionKind.entries.size) continue
        val section = SectionKind.entries[kind - 1]
        if (section == SectionKind.Code || section == SectionKind.Resources) continue
        if (known[section.ordinal] != null) return ImgReadResult(null, "corrupt image: duplicate section kind $kind")
        known[section.ordinal] = entry
    }
    for (section in SectionKind.entries) {
        if (section != SectionKind.Code && section != SectionKind.Resources && known[section.ordinal] == null) {
            return ImgReadResult(null, "corrupt image: missing section kind ${section.id()}")
        }
    }

    val loader = ImgLoader(bytes, state, version)
    loader.readStrings(known[SectionKind.Strings.ordinal]!!)
    if (state.failed()) return ImgReadResult(null, "corrupt image: ${state.error!!}")
    loader.readTypes(known[SectionKind.Types.ordinal]!!)
    if (state.failed()) return ImgReadResult(null, "corrupt image: ${state.error!!}")
    loader.readRefs(known[SectionKind.Refs.ordinal]!!)
    if (state.failed()) return ImgReadResult(null, "corrupt image: ${state.error!!}")
    val modules = loader.readModules(known[SectionKind.Modules.ordinal]!!)
    if (state.failed()) return ImgReadResult(null, "corrupt image: ${state.error!!}")
    val structs = loader.readStructs(known[SectionKind.Structs.ordinal]!!)
    if (state.failed()) return ImgReadResult(null, "corrupt image: ${state.error!!}")
    val globals = loader.readGlobals(known[SectionKind.Globals.ordinal]!!)
    if (state.failed()) return ImgReadResult(null, "corrupt image: ${state.error!!}")
    val classes = loader.readClasses(known[SectionKind.Classes.ordinal]!!)
    if (state.failed()) return ImgReadResult(null, "corrupt image: ${state.error!!}")
    val functions = loader.readFunctions(known[SectionKind.Functions.ordinal]!!)
    if (state.failed()) return ImgReadResult(null, "corrupt image: ${state.error!!}")

    val img = ImgImage(
        version, flags, checksum, checksumOk, sections,
        loader.strings, loader.types, loader.refs, modules,
        globals, loader.entry, classes, structs, functions
    )
    return ImgReadResult(img, null)
}
