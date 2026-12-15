// Exceptions (docs/design/errors.md §3): unexpected failures. `throw` raises one and
// `try { } catch (e: ...)` takes it. The runtime raises the built-in subclasses for
// its own faults, so it knows these classes by name, and writes `message` and
// `stackTrace` itself (without running a constructor).

open class Exception(val message: String) {
    // The exception this one was raised because of, if any.
    var cause: Exception? = null
    // Where it was first thrown, a line per frame.
    var stackTrace: String = ""

    // Sets `cause`, so that a wrapping exception can be thrown in one expression.
    fun causedBy(cause: Exception): Exception {
        this.cause = cause
        return this
    }

    override fun toString(): String =
        if (message.length == 0) super.toString() else super.toString() + ": " + message
}

// `!!` on null, or a member of null.
open class NullPointerException(message: String) : Exception(message)
// An index or a length outside its bounds.
open class IndexOutOfBoundsException(message: String) : Exception(message)
// A failed `as`.
open class ClassCastException(message: String) : Exception(message)
// An integer division by zero.
open class ArithmeticException(message: String) : Exception(message)
// An argument the callee cannot accept.
open class IllegalArgumentException(message: String) : Exception(message)
// Something is used before, or after, it can be.
open class IllegalStateException(message: String) : Exception(message)
// `panic(...)`, and code that was proved unreachable.
open class PanicException(message: String) : Exception(message)
// `try!` of a call that failed.
open class UnhandledErrorException(val error: Error) : Exception("unhandled error")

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
