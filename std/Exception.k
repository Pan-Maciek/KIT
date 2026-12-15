// Exceptions (docs/design/errors.md §3): unexpected failures. `throw` raises one and
// `try { } catch (e: ...)` takes it. The runtime raises the built-in subclasses for
// its own faults, so it knows these classes by name, and writes `message` and
// `stackTrace` itself (without running a constructor).

trait Exception {
    val message: String
    // The exception this one was raised because of, if any.
    var cause: Exception? = null
    // Where it was first thrown, a line per frame.
    var stackTrace: String = ""

    // Sets `cause`, so that a wrapping exception can be thrown in one expression.
    final fun causedBy(cause: Exception): Exception {
        this.cause = cause
        return this
    }

    override fun toString(): String =
        if (message.length == 0) typeName(this) else typeName(this) + ": " + message
}

// `!!` on null, or a member of null.
class NullPointerException(val message: String) : Exception
// An index or a length outside its bounds.
class IndexOutOfBoundsException(val message: String) : Exception
// A failed `as`.
class ClassCastException(val message: String) : Exception
// An integer division by zero.
class ArithmeticException(val message: String) : Exception
// An argument the callee cannot accept.
class IllegalArgumentException(val message: String) : Exception
// Something is used before, or after, it can be.
class IllegalStateException(val message: String) : Exception
// `panic(...)`, and code that was proved unreachable.
class PanicException(val message: String) : Exception
// `try!` of a call that failed.
class UnhandledErrorException(val error: Error) : Exception {
    val message: String = "unhandled error"
}

// Preconditions: `require` checks an argument, `check` checks the state.
fun require(condition: Boolean, message: String) {
    if (!condition) throw IllegalArgumentException(message)
}

fun require(condition: Boolean) {
    if (!condition) throw IllegalArgumentException("failed requirement")
}

fun check(condition: Boolean, message: String) {
    if (!condition) throw IllegalStateException(message)
}

fun check(condition: Boolean) {
    if (!condition) throw IllegalStateException("check failed")
}
