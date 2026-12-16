// Typed IR type spellings. Each `.kir` type is built as one of these values and
// rendered once, so the spelling rules live in one place and a binary encoder
// can read the same values instead of parsing text.

import kit.collection.*
import kit.core.*

sealed trait IrType {
    fun render(): String

    // The non-null twin of a type: `ref<Foo?>` becomes `ref<Foo>`, `ref?` becomes
    // `ref`, `T?` becomes `T`; other types are unchanged.
    fun nonNull(): IrType = this
}

// A primitive, `void`, `String`, `Any`, a class or a struct name; `?` when nullable.
class IrNamed(val text: String, val nullable: Boolean) : IrType {
    override fun nonNull(): IrType = IrNamed(text, false)
    override fun render(): String = if (nullable) "$text?" else text
}

// `ref<inner>`; with no inner type, the bare `ref` or `ref?` (the null type).
class IrRefType : IrType {
    val inner: IrType?
    val nullable: Boolean

    constructor fun new(inner: IrType?, nullable: Boolean): IrRefType =
        IrRefType { inner, nullable }

    // `ref<Any>`, the parameter type of `Any`'s own equality and hashing methods.
    constructor fun any(): IrRefType =
        IrRefType { inner = IrNamed("Any", false), nullable = false }

    // An array type value, non-null: `ref<Array<E>>`.
    constructor fun array(elem: IrType, kind: ArrayKind): IrRefType =
        IrRefType { inner = IrArrayType(kind.typeName, elem, false), nullable = false }

    override fun nonNull(): IrType {
        val i = inner
        return if (i == null) IrRefType(null, false) else IrRefType(i.nonNull(), false)
    }

    override fun render(): String {
        val i = inner ?: return if (nullable) "ref?" else "ref"
        return "ref<${i.render()}>"
    }
}

enum class ArrayKind(val typeName: String) {
    Mutable("Array"), Immutable("ImmutableArray"), ReadOnly("ReadOnlyArray")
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
    override fun nonNull(): IrType = IrParamType(name, false)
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

// A declaration name with type arguments: `Box<i32>`, or `Box` with none.
class IrQualName {
    val base: String
    val args: ArrayList<IrType>

    constructor fun new(base: String, args: ArrayList<IrType>): IrQualName =
        IrQualName { base, args }

    // Reads a class type spelling (`Box`, `Map<String, i32>`) back into its
    // base name and type arguments.
    constructor fun parse(text: String): IrQualName {
        val at = text.indexOf('<')
        if (at < 0) return IrQualName.simple(text)
        if (!text.endsWith(">")) panic("malformed class type '$text'")
        val args = ArrayList<IrType>()
        for (p in splitTopLevel(text.substring(at + 1, text.length - 1))) args.add(IrTypes.parse(p))
        return IrQualName { base = text.substring(0, at), args }
    }

    constructor fun simple(base: String): IrQualName =
        IrQualName { base, args = ArrayList<IrType>() }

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
class IrSignature {
    val parts: ArrayList<IrType>

    constructor fun new(parts: ArrayList<IrType>): IrSignature =
        IrSignature { parts }

    constructor fun one(part: IrType): IrSignature {
        val parts = ArrayList<IrType>()
        parts.add(part)
        return IrSignature { parts }
    }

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

class IrMemberTarget : IrCallTarget {
    val owner: String
    val member: String
    val sig: IrSignature
    // A generic method's type arguments (the owner's are part of `owner`).
    var typeArgs: ArrayList<IrType> = ArrayList<IrType>()

    constructor fun new(owner: String, member: String, sig: IrSignature): IrMemberTarget =
        IrMemberTarget { owner, member, sig }

    // `Any::equals[ref<Any>]`
    constructor fun anyEquals(): IrMemberTarget =
        IrMemberTarget { owner = "Any", member = "equals", sig = IrSignature.one(IrRefType.any()) }

    // `Any::hashCode[]`
    constructor fun anyHashCode(): IrMemberTarget =
        IrMemberTarget { owner = "Any", member = "hashCode", sig = IrSignature(ArrayList<IrType>()) }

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

// Read canonical KIR types from register and signature spellings.
object IrTypes {
    // Reads a canonical type spelling back into its typed form. The lowering keys its
    // register pools by spelling, so registers are declared from text; every spelling
    // it produces is one of the forms below. Anything else (a class with type
    // arguments, `Box<i32>`) stays a named type with the text as is.
    fun parse(s: String): IrType {
        var text = s
        var nullable = false
        if (text.length > 1 && text.endsWith("?")) {
            nullable = true
            text = text.substring(0, text.length - 1)
        }
        if (text == "ref") return IrRefType(null, nullable)
        if (text.startsWith("ref<") && text.endsWith(">")) {
            return IrRefType(parse(text.substring(4, text.length - 1)), nullable)
        }
        if (text.startsWith("byref<") && text.endsWith(">")) {
            return IrByrefType(parse(text.substring(6, text.length - 1)))
        }
        if (text.startsWith("struct<") && text.endsWith(">")) {
            return IrStructType(text.substring(7, text.length - 1), nullable)
        }
        if (text.startsWith("#")) return IrParamType(text.substring(1), nullable)
        if (text.startsWith("fn<(") && text.endsWith(">")) {
            val body = text.substring(4, text.length - 1)
            val close = matchingParen(body)
            val params = ArrayList<IrType>()
            for (p in splitTopLevel(body.substring(0, close))) params.add(parse(p))
            var retText = body.substring(close + 5, body.length)
            val fallible = retText.startsWith("!")
            if (fallible) retText = retText.substring(1, retText.length)
            return IrFuncType(params, parse(retText), nullable, fallible)
        }
        for (kind in ArrayKind.entries) {
            val name = kind.typeName
            if (text.startsWith(name + "<") && text.endsWith(">")) {
                return IrArrayType(name, parse(text.substring(name.length + 1, text.length - 1)), nullable)
            }
        }
        return IrNamed(text, nullable)
    }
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
