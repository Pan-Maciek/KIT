package kit.core

import kit.text.*

// The root trait of every class; arrays and function values are `Any` too.

/// The root trait of every class. Arrays and function values are `Any` too.
trait Any {
    /// Identity: whether `other` is the same object as this one.
    ///
    /// A class with `operator fun equals(other: ItsName)` gets a generated
    /// override that calls it.
    fun equals(other: Any): Boolean = this === other

    /// A hash code matching `equals`. Objects have no identity hash: a class
    /// used as a hash key overrides this; the default traps.
    fun hashCode(): ULong = panic("hashCode() is not implemented for " + typeName(this))

    /// The class name without module or type arguments, e.g. `Node`.
    fun toString(): String = typeName(this)
}

/// The marker trait of every struct. A struct converted to `Any` or `ValueType` is
/// boxed: copied into an object of a class implementing this trait, whose `equals`,
/// `hashCode` and `toString` are the struct's.
trait ValueType

/// The base trait of every tuple. `(1, 2)` and `(x = 1, y = 2)` print as written;
/// the elements are read by reflection, which cannot tell a `Char` from an
/// `Int`. A struct element prints as its type name.
trait Tuple {
    /// Formats the tuple's elements in order.
    override fun toString(): String {
        // `__tuple.2` for an unnamed shape, `__tuple.x.y` for a named one.
        val shape = typeName(this)
        var dot = shape.indexOf('.')
        val named = !isAsciiDigit(shape.byteAt(dot + 1).toInt())
        val sb = StringBuilder()
        sb.append('(')
        var i = 0
        var kind = rtFieldKind(this, 0)
        while (kind >= 0) {
            if (i > 0) sb.append(", ")
            if (named) {
                val next = shape.indexOf(".", dot + 1)
                val end = if (next < 0) shape.length else next
                sb.append(shape.substring(dot + 1, end)).append(" = ")
                dot = end
            }
            if (kind == 0) {
                val element = rtFieldRef(this, i)
                if (element == null) sb.append("null") else sb.append(element.toString())
            } else if (kind == 1) {
                sb.append(rtFieldLong(this, i))
            } else if (kind == 2) {
                sb.append(rtFieldDouble(this, i))
            } else if (kind == 4) {
                sb.append(shortName(rtFieldStructName(this, i)))
            } else {
                sb.append(rtFieldLong(this, i) != 0L)
            }
            i++
            kind = rtFieldKind(this, i)
        }
        return sb.append(')').toString()
    }
}

// Reflection. The name of the object's class without module or type arguments.
internal fun typeName(o: Any): String = shortName(rtTypeName(o))

private fun shortName(raw: ImmutableArray<UByte>): String {
    var from = 0
    if (raw.size > 0 && raw[0] == 91.toUByte()) {  // '['module']'
        while (raw[from] != 93.toUByte()) from++
        from++
    }
    var to = from
    while (to < raw.size && raw[to] != 60.toUByte()) to++  // '<'
    return makeString(raw, from, to - from)
}

@Native("kit.rt.typeName")
private external fun rtTypeName(o: Any): ImmutableArray<UByte>

// Of the class's own field `index`: -1 if there is none, 0 a reference, 1 an
// integer, 2 a Double, 3 a Boolean, 4 a struct.
@Native("kit.rt.fieldKind")
private external fun rtFieldKind(o: Any, index: Int): Int

@Native("kit.rt.fieldStructName")
private external fun rtFieldStructName(o: Any, index: Int): ImmutableArray<UByte>

@Native("kit.rt.fieldRef")
private external fun rtFieldRef(o: Any, index: Int): Any?

@Native("kit.rt.fieldLong")
private external fun rtFieldLong(o: Any, index: Int): Long

@Native("kit.rt.fieldDouble")
private external fun rtFieldDouble(o: Any, index: Int): Double

/// `==` on references whose class is not known statically (used by the compiler).
fun anyEquals(a: Any?, b: Any?): Boolean =
    if (a === b) true else if (a == null || b == null) false else a.equals(b)
