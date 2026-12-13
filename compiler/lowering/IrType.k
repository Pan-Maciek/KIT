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
