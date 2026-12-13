// Typed IR type spellings. Each `.kir` type is built as one of these values and
// rendered once, so the spelling rules live in one place and a binary encoder
// can read the same values instead of parsing text.

sealed class IrType {
    abstract fun render(): String
}

// A primitive, `void`, `String`, `Any`, a class or a struct name; `?` when nullable.
class IrNamed(val text: String, val nullable: Boolean) : IrType() {
    override fun render(): String = if (nullable) "$text?" else text
}

// `ref<inner>`; with no inner type, the bare `ref` or `ref?` (the null type).
class IrRefType(val inner: IrType?, val nullable: Boolean) : IrType() {
    override fun render(): String {
        val i = inner ?: return if (nullable) "ref?" else "ref"
        return "ref<${i.render()}>"
    }
}

// `Array<E>`, `ImmutableArray<E>` or `ReadOnlyArray<E>`; `name` is the array's spelling.
class IrArrayType(val name: String, val elem: IrType, val nullable: Boolean) : IrType() {
    override fun render(): String = if (nullable) "$name<${elem.render()}>?" else "$name<${elem.render()}>"
}

// `fn<(P, ...) -> R>`.
class IrFuncType(val params: ArrayList<IrType>, val ret: IrType, val nullable: Boolean) : IrType() {
    override fun render(): String {
        val sb = StringBuilder()
        sb.append("fn<(")
        for (i in 0 until params.size()) {
            if (i > 0) sb.append(", ")
            sb.append(params[i].render())
        }
        sb.append(") -> ")
        sb.append(ret.render())
        sb.append(">")
        if (nullable) sb.append("?")
        return sb.toString()
    }
}

// A type parameter `#T`.
class IrParamType(val name: String, val nullable: Boolean) : IrType() {
    override fun render(): String = if (nullable) "#$name?" else "#$name"
}

// `byref<E>`.
class IrByrefType(val elem: IrType) : IrType() {
    override fun render(): String = "byref<${elem.render()}>"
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
sealed class IrCallTarget {
    abstract fun render(): String
}

class IrDeclTarget(val name: IrQualName, val sig: IrSignature) : IrCallTarget() {
    override fun render(): String = name.render() + sig.render()
}

class IrMemberTarget(val owner: String, val member: String, val sig: IrSignature) : IrCallTarget() {
    override fun render(): String = "$owner::$member" + sig.render()
}

class IrRegTarget(val reg: String) : IrCallTarget() {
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
    for (tp in tps) xs.add(IrParamType(tp.name, false))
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
    IrRefType(IrArrayType(arrayTypeName(kind), irInnerType(elem), false), false)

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
    return IrQualName(c.irBase(), irTypeArgsValue(c.typeArgs))
}
