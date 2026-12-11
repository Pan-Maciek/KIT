// Fatal errors, until kit has exceptions: panic stops the program with a
// runtime error carrying the message (and a stack trace).

@Native("kit.rt.panic")
private external fun rtPanic(msg: ReadOnlyArray<UByte>, len: Int)

fun panic(message: String): Nothing {
    val raw = message.toByteArray()
    rtPanic(raw, raw.size)
    while (true) {}
}

fun indexOutOfBounds(index: Int, size: Int): Nothing =
    panic("index " + stringOf(index) + " out of bounds for length " + stringOf(size))
