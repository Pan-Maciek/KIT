// The field layout of structs.

import kit.core.*

class StructLayout(val checker: Checker) {
    private val tc: TypeContext = checker.prog.types

    // The size of a primitive struct field of type `t`, which is also its
    // alignment; 0 if not a primitive.
    private fun fieldSize(t: SemType): Int {
        if (t.nullable) return 0
        return when (t.kind) {
            SemTypeKind.Byte, SemTypeKind.UByte, SemTypeKind.Boolean -> 1
            SemTypeKind.Short, SemTypeKind.UShort -> 2
            SemTypeKind.Int, SemTypeKind.UInt, SemTypeKind.Char -> 4
            SemTypeKind.Long, SemTypeKind.ULong, SemTypeKind.Double -> 8
            else -> 0
        }
    }

    // The bytes a struct field of type `t` takes.
    private fun storedSize(t: SemType): Int = when {
        t is StructType -> if (t.nullable) optStructSize(t.cls) else t.cls.structSize
        t.isValueOptional() -> 2 * fieldSize(tc.nonNull(t))
        isRefField(t) -> 8
        else -> fieldSize(t)
    }

    // A reference a struct field may hold: a class, interface, String, array or
    // function, nullable or not. Not a type parameter, which may be a value.
    private fun isRefField(t: SemType): Boolean = t.isRef() && !t.isParam() && !t.isKind(SemTypeKind.Null)

    // The size of `P?`: the struct, with a presence byte in the first byte no
    // field covers, else after it (the runtime's opt_struct_layout).
    private fun optStructSize(c: ClassSym): Int {
        var free = 0
        var moved = true
        while (moved) {
            moved = false
            for (p in c.props) {
                if (p.isAccessor()) continue  // computed: not stored
                val at = c.structOffsets[p.index]
                val end = at + storedSize(p.type!!)
                if (free in at..<end) {
                    free = end
                    moved = true
                }
            }
        }
        if (free < c.structSize) return c.structSize
        return (c.structSize + c.structAlign) / c.structAlign * c.structAlign
    }

    // C# layout rules: fields in order, each aligned to its size (sequential),
    // or at their `@FieldOffset`s (explicit; they may overlap). The struct's
    // alignment is its widest field's, and its size a multiple of that.
    internal fun layoutStruct(c: ClassSym) {
        if (c.layout != CheckState.Pending) return
        c.layout = CheckState.InProgress
        val decl = c.decl
        var end = 0
        var align = 1
        var hasRefs = false
        var zeroValid = true
        for (param in decl.params) {
            val p = c.propsByName[param.name] ?: continue
            val t = p.type!!
            var size = fieldSize(t)
            var fieldAlign = size
            if (t is StructType && !t.nullable) {
                val inner = t.cls
                layoutStruct(inner)
                if (inner.layout == CheckState.InProgress) {
                    checker.error(param.typeNode.loc, "struct '${c.prettyName()}' cannot contain itself")
                } else {
                    size = inner.structSize
                    fieldAlign = inner.structAlign
                    hasRefs = hasRefs || inner.structHasRefs
                    zeroValid = zeroValid && inner.structZeroValid
                }
            } else if (t is StructType) {  // `P?`: absent while zero, so valid whatever it holds
                val inner = t.cls
                layoutStruct(inner)
                if (inner.layout == CheckState.InProgress) {
                    checker.error(param.typeNode.loc, "struct '${c.prettyName()}' cannot contain itself")
                } else {
                    size = optStructSize(inner)
                    fieldAlign = inner.structAlign
                    hasRefs = hasRefs || inner.structHasRefs
                }
            } else if (isRefField(t)) {  // one GC-scanned slot
                size = 8
                fieldAlign = 8
                hasRefs = true
                if (!t.nullable) zeroValid = false
                if (decl.explicitLayout && param.offset % 8 != 0)
                    checker.error(param.typeNode.loc, "reference field '${param.name}' must be at a multiple of 8")
            } else if (t.isParam()) {  // a generic struct's, laid out per instantiation: maybe a reference
                size = 8
                fieldAlign = 8
                hasRefs = true
            } else if (t.isValueOptional()) {  // a presence byte, then the payload at half the size
                val payload = fieldSize(tc.nonNull(t))
                size = 2 * payload
                fieldAlign = payload
            } else if (size == 0 && !t.isError()) {
                checker.error(param.typeNode.loc,
                    "a struct field must have a primitive, reference or struct type, not ${t.name()}")
            }
            if (size == 0) {
                size = 1
                fieldAlign = 1
            }
            if (fieldAlign > align) align = fieldAlign
            val at = if (decl.explicitLayout) param.offset else (end + fieldAlign - 1) / fieldAlign * fieldAlign
            while (c.structOffsets.size() <= p.index) c.structOffsets.add(0)
            c.structOffsets[p.index] = at
            if (at + size > end) end = at + size
        }
        if (decl.params.isEmpty()) checker.error(decl.loc, "a struct needs at least one field")
        if (decl.explicitLayout && hasRefs) checkRefOverlaps(c)
        c.structHasRefs = hasRefs
        c.structZeroValid = zeroValid
        c.structAlign = align
        c.structSize = (end + align - 1) / align * align
        if (c.structSize > 4096) checker.error(decl.loc, "struct '${c.prettyName()}' is larger than 4096 bytes")
        c.layout = CheckState.Done
    }

    // In an explicit layout nothing may overlap a reference, so the GC never
    // reads other bytes as a reference, and no write tears one.
    private fun checkRefOverlaps(c: ClassSym) {
        val ps = c.decl.params
        for (i in 0 until ps.size()) {
            val a = c.propsByName[ps[i].name] ?: continue
            val aAt = c.structOffsets[a.index]
            val aEnd = aAt + storedSize(a.type!!)
            for (k in 0 until ps.size()) {
                if (k == i) continue
                val b = c.propsByName[ps[k].name] ?: continue
                if (!refsInside(a.type!!) && !refsInside(b.type!!)) continue
                val bAt = c.structOffsets[b.index]
                if (k > i && aAt < bAt + storedSize(b.type!!) && bAt < aEnd)
                    checker.error(ps[k].typeNode.loc,
                        "field '${ps[k].name}' overlaps field '${ps[i].name}', and one of them holds a reference")
            }
        }
    }

    private fun refsInside(t: SemType): Boolean = isRefField(t) || (t is StructType && t.cls.structHasRefs)
}
