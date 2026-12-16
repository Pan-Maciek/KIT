package kit.core

// Exceptions (docs/design/errors.md §3): unexpected failures. `throw` raises one and
// `try { } catch (e: ...)` takes it. The runtime raises the built-in subclasses for
// its own faults, so it knows these classes by name, and writes `message` and
// `stackTrace` itself (without running a constructor).

/// An unexpected failure or runtime fault (`docs/design/errors.md` §3). `throw`
/// raises one and `try { } catch (e: ...)` catches it.
trait Exception {
    /// A human-readable description of the failure.
    val message: String

    /// The exception this one was raised because of, if any.
    var cause: Exception? = null

    /// Where the exception was first thrown, a line per frame.
    var stackTrace: String = ""

    /// Sets `cause`, so that a wrapping exception can be thrown in one expression.
    final fun causedBy(cause: Exception): Exception {
        this.cause = cause
        return this
    }

    /// The exception's class name, followed by `: message` when the message is non-empty.
    override fun toString(): String =
        if (message.length == 0) typeName(this) else typeName(this) + ": " + message
}

/// Thrown when a null value is used as `!!` or as a member receiver.
class NullPointerException(val message: String) : Exception

/// Thrown when an index or a length is outside its bounds.
class IndexOutOfBoundsException(val message: String) : Exception

/// Thrown when a runtime `as` cast fails.
class ClassCastException(val message: String) : Exception

/// Thrown for integer division by zero.
class ArithmeticException(val message: String) : Exception

/// Thrown for an argument the callee cannot accept.
class IllegalArgumentException(val message: String) : Exception

/// Thrown when something is used before, or after, it can be.
class IllegalStateException(val message: String) : Exception

/// Thrown by `panic(...)`, and when code proved unreachable is reached.
class PanicException(val message: String) : Exception

/// Thrown by `try!` when a fallible call fails.
class UnhandledErrorException(val error: Error) : Exception {
    /// The fixed message `"unhandled error"`.
    val message: String = "unhandled error"
}

/// Fails with `IllegalArgumentException(message)` unless `condition` is true.
fun require(condition: Boolean, message: String) {
    if (!condition) throw IllegalArgumentException(message)
}

/// Fails with `IllegalArgumentException("failed requirement")` unless `condition` is true.
fun require(condition: Boolean) {
    if (!condition) throw IllegalArgumentException("failed requirement")
}

/// Fails with `IllegalStateException(message)` unless `condition` is true.
fun check(condition: Boolean, message: String) {
    if (!condition) throw IllegalStateException(message)
}

/// Fails with `IllegalStateException("check failed")` unless `condition` is true.
fun check(condition: Boolean) {
    if (!condition) throw IllegalStateException("check failed")
}
