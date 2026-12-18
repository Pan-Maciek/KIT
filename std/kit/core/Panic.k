package kit.core

// Panics: `panic` stops the program by throwing a PanicException with the message.
// std's own bounds checks throw IndexOutOfBoundsException the same way
// (std/kit/core/Exception.k).

@Native("kit.rt.panic")
private external fun rtPanic(msg: ReadOnlyArray<UByte>, len: Int)

@Native("kit.rt.indexOutOfBounds")
private external fun rtOutOfBounds(msg: ReadOnlyArray<UByte>, len: Int)

/// Stops the program by throwing a `PanicException` carrying `message`.
fun panic(message: String): Nothing {
    val raw = message.toByteArray()
    rtPanic(raw, raw.size)
    while (true) {}
}

/// Marks code that is not written yet: panics with "not implemented". `kit todos` lists every call.
fun TODO(): Nothing = panic("not implemented")

/// Marks code that is not written yet: panics with "not implemented: `reason`". `kit todos` lists every call.
fun TODO(reason: String): Nothing = panic("not implemented: " + reason)

internal fun outOfBounds(message: String): Nothing {
    val raw = message.toByteArray()
    rtOutOfBounds(raw, raw.size)
    while (true) {}
}

/// Fails with an `IndexOutOfBoundsException` for `index` and a collection of `size`.
fun indexOutOfBounds(index: Int, size: Int): Nothing =
    outOfBounds("index " + stringOf(index) + " out of bounds for length " + stringOf(size))
