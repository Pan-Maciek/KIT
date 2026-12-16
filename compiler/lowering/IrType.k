// Typed IR type spellings. Each `.kir` type is built as one of these values and
// rendered once, so the spelling rules live in one place and a binary encoder
// can read the same values instead of parsing text.

import kit.collection.*
import kit.core.*

sealed trait IrType {
    fun render(): String
}

// A primitive, `void`, `String`, `Any`, a class or a struct name; `?` when nullable.
class IrNamed(val text: String, val nullable: Boolean) : IrType {
    override fun render(): String = if (nullable) "$text?" else text
}

// `ref<inner>`; with no inner type, the bare `ref` or `ref?` (the null type).
class IrRefType(val inner: IrType?, val nullable: Boolean) : IrType {
    override fun render(): String {
        val i = inner ?: return if (nullable) "ref?" else "ref"
        return "ref<${i.render()}>"
    }
}

// `Array<E>`, `ImmutableArray<E>` or `ReadOnlyArray<E>`; `name` is the array's spelling.
class IrArrayType(val name: String, val elem: IrType, val nullable: Boolean) : IrType {
    override fun render(): String = if (nullable) "$name<${elem.render()}>?" else "$name<${elem.render()}>"
}

// `fn<(P, ...) -> R>`, or `fn<(P, ...) -> !R>` when fallible (it may return an error value).
class IrFuncType(val params: ArrayList<IrType>, val ret: IrType, val nullable: Boolean, val fallible: Boolean) : IrType {
    override fun render(): String {
        val sb = StringBuilder()
        sb.append("fn<(")
        for (i in 0 until params.size()) {
            if (i > 0) sb.append(", ")
            sb.append(params[i].render())
        }
        sb.append(") -> ")
        if (fallible) sb.append("!")
        sb.append(ret.render())
        sb.append(">")
        if (nullable) sb.append("?")
        return sb.toString()
    }
}

// A type parameter `#T`.
class IrParamType(val name: String, val nullable: Boolean) : IrType {
    override fun render(): String = if (nullable) "#$name?" else "#$name"
}

// `byref<E>`.
class IrByrefType(val elem: IrType) : IrType {
    override fun render(): String = "byref<${elem.render()}>"
}

// `struct<Name>`: a struct value, stored inline. `struct<Name>?` is an optional one.
class IrStructType(val name: String, val nullable: Boolean) : IrType {
    override fun render(): String = if (nullable) "struct<$name>?" else "struct<$name>"
}

// A class type spelling split into its base name and type arguments:
// `Box` gives no arguments, `Map<String, i32>` two.
class IrClassText(val base: String, val args: ArrayList<IrType>)

// Reads the parts of a class type spelling back. The lowering writes class
// types as `IrQualName` text (`Box`, `Box<i32>`), so a consumer that needs the
// arguments (the binary encoder) parses them here.
fun irClassText(text: String): IrClassText {
    val at = text.indexOf('<')
    if (at < 0) return IrClassText(text, ArrayList<IrType>())
    if (!text.endsWith(">")) panic("malformed class type '$text'")
    val args = ArrayList<IrType>()
    for (p in splitTopLevel(text.substring(at + 1, text.length - 1))) args.add(parseIrType(p))
    return IrClassText(text.substring(0, at), args)
}

// A declaration name with type arguments: `Box<i32>`, or `Box` with none.
class IrQualName(val base: String, val args: ArrayList<IrType>) {
    fun render(): String {
        if (args.isEmpty()) return base
        val sb = StringBuilder()
        sb.append(base)
        sb.append("<")
        for (i in 0 until args.size()) {
            if (i > 0) sb.append(", ")
            sb.append(args[i].render())
        }
        sb.append(">")
        return sb.toString()
    }
}

// A member of a class or interface: `Owner::member`, where `member` is a field
// name or a virtual declaration's name with its open signature.
class IrMemberRef(val owner: String, val member: String) {
    fun render(): String = "$owner::$member"
}

// An open signature `[P, ...]`: the parameter types of a function, closure or
// interface entry, in order.
class IrSignature(val parts: ArrayList<IrType>) {
    fun render(): String {
        val sb = StringBuilder()
        sb.append("[")
        for (i in 0 until parts.size()) {
            if (i > 0) sb.append(", ")
            sb.append(parts[i].render())
        }
        sb.append("]")
        return sb.toString()
    }
}

// What a call names: a declaration (`name[sig]`), a member of a class or
// interface (`Owner::member[sig]`), or a register holding a closure (`%f`).
sealed trait IrCallTarget {
    fun render(): String
}

class IrDeclTarget(val name: IrQualName, val sig: IrSignature) : IrCallTarget {
    override fun render(): String = name.render() + sig.render()
}

class IrMemberTarget(val owner: String, val member: String, val sig: IrSignature) : IrCallTarget {
    // A generic method's type arguments (the owner's are part of `owner`).
    var typeArgs: ArrayList<IrType> = ArrayList<IrType>()

    override fun render(): String {
        if (typeArgs.isEmpty()) return "$owner::$member" + sig.render()
        val sb = StringBuilder()
        for (i in 0 until typeArgs.size()) {
            if (i > 0) sb.append(", ")
            sb.append(typeArgs[i].render())
        }
        return "$owner::$member<${sb.toString()}>" + sig.render()
    }
}

class IrRegTarget(val reg: String) : IrCallTarget {
    override fun render(): String = "%$reg"
}

// `Any` as a parameter type of its own equality and hashing methods.
fun irAnyType(): IrType = IrRefType(IrNamed("Any", false), false)

// `Any::method[params]`: a method the Any class declares.
fun irAnyTarget(method: String, params: ArrayList<IrType>): IrCallTarget =
    IrMemberTarget("Any", method, IrSignature(params))

// `[ref<Any>]`: the parameter list of `Any::equals`.
fun irAnyList(): ArrayList<IrType> {
    val xs = ArrayList<IrType>()
    xs.add(irAnyType())
    return xs
}

// The type arguments of a lambda's enclosing declaration, as type parameters.
fun closureTypeArgs(tps: ArrayList<TypeParamSym>): ArrayList<IrType> {
    val xs = ArrayList<IrType>()
    for (tp in tps) if (!tp.isError) xs.add(IrParamType(tp.name, false))
    return xs
}

// The type of `t` as a value (the same spelling as irTypeOf).
fun irTypeValueOf(t: SemType): IrType = computeIrType(t, null)

// The non-null twin of a type value: `ref<Foo?>` becomes `ref<Foo>`, `ref?` becomes
// `ref`, `T?` becomes `T`; other types are unchanged.
fun irNonNullValue(t: IrType): IrType = when (t) {
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) IrRefType(null, false) else IrRefType(irNonNullValue(inner), false)
    }
    is IrNamed -> IrNamed(t.text, false)
    is IrParamType -> IrParamType(t.name, false)
    else -> t
}

// An array type value, non-null: `ref<Array<E>>`.
fun irArrayValue(elem: SemType, kind: ArrayKind): IrType =
    IrRefType(IrArrayType(kind.typeName, irInnerType(elem), false), false)

// A one-element type argument list, e.g. the element of a cell `Cell<T>`.
fun irOneList(x: IrType): ArrayList<IrType> {
    val xs = ArrayList<IrType>()
    xs.add(x)
    return xs
}

// The IR name of class `c` as a qualified name (`Box`, `Box<i32>`).
fun irClassName(c: ClassSym): IrQualName {
    val gt = c.genericTemplate
    if (gt == null) return IrQualName(c.irBase(), ArrayList<IrType>())
    return IrQualName(c.irBase(), irTypeArgsValue(c.runtimeTypeArgs()))
}

// Reads a canonical type spelling back into its typed form. The lowering keys its
// register pools by spelling, so registers are declared from text; every spelling
// it produces is one of the forms below. Anything else (a class with type
// arguments, `Box<i32>`) stays a named type with the text as is.
fun parseIrType(s: String): IrType {
    var text = s
    var nullable = false
    if (text.length > 1 && text.endsWith("?")) {
        nullable = true
        text = text.substring(0, text.length - 1)
    }
    if (text == "ref") return IrRefType(null, nullable)
    if (text.startsWith("ref<") && text.endsWith(">")) {
        return IrRefType(parseIrType(text.substring(4, text.length - 1)), nullable)
    }
    if (text.startsWith("byref<") && text.endsWith(">")) {
        return IrByrefType(parseIrType(text.substring(6, text.length - 1)))
    }
    if (text.startsWith("struct<") && text.endsWith(">")) {
        return IrStructType(text.substring(7, text.length - 1), nullable)
    }
    if (text.startsWith("#")) return IrParamType(text.substring(1), nullable)
    if (text.startsWith("fn<(") && text.endsWith(">")) {
        val body = text.substring(4, text.length - 1)
        val close = matchingParen(body)
        val params = ArrayList<IrType>()
        for (p in splitTopLevel(body.substring(0, close))) params.add(parseIrType(p))
        var retText = body.substring(close + 5, body.length)
        val fallible = retText.startsWith("!")
        if (fallible) retText = retText.substring(1, retText.length)
        return IrFuncType(params, parseIrType(retText), nullable, fallible)
    }
    for (kind in ArrayKind.entries) {
        val name = kind.typeName
        if (text.startsWith(name + "<") && text.endsWith(">")) {
            return IrArrayType(name, parseIrType(text.substring(name.length + 1, text.length - 1)), nullable)
        }
    }
    return IrNamed(text, nullable)
}

// Index of the `)` closing the parameter list of `fn<(...) -> R>`; `body` starts after `fn<(`.
private fun matchingParen(body: String): Int {
    var depth = 1
    for (i in 0 until body.length) {
        val c = body.byteAt(i).toInt()
        if (c == 40) depth++
        if (c == 41) {
            depth--
            if (depth == 0) return i
        }
    }
    return body.length
}

// Splits `a, b<c, d>, e` at the commas outside any `<>` or `()` (`->` is not `>`).
private fun splitTopLevel(s: String): ArrayList<String> {
    val out = ArrayList<String>()
    if (s.isEmpty()) return out
    var depth = 0
    var start = 0
    for (i in 0 until s.length) {
        val c = s.byteAt(i).toInt()
        if (c == 60 || c == 40) depth++
        if ((c == 62 && (i == 0 || s.byteAt(i - 1).toInt() != 45)) || c == 41) depth--
        if (c == 44 && depth == 0) {
            out.add(s.substring(start, i))
            var next = i + 1
            while (next < s.length && s.byteAt(next).toInt() == 32) next++
            start = next
        }
    }
    out.add(s.substring(start, s.length))
    return out
}
