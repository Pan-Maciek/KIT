package kit.collection

// Result: the outcome of a fallible call as a value, for storing in lists or
// passing around (docs/design/errors.md §2.3).

/// A value of `T`, or an error of `E`.
///
/// A failure holds `defaultValue<T>()`, so the error alone tells the two
/// apart: `null` is a success when `T` is nullable.
struct Result<T, error E>(private val value: T, private var err: E?) {
    /// Whether this result holds a value.
    fun isOk(): Boolean = err == null

    /// Whether this result holds an error.
    fun isError(): Boolean = err != null

    /// The value; fails with the stored error when this result failed.
    fun unwrap(): E!T {
        val e = err
        if (e != null) return e
        return value
    }

    /// The stored error, or null when this result succeeded.
    fun errorOrNull(): E? = err

    /// The value, or null for a failure and also for a success holding null.
    fun valueOrNull(): T? = if (err == null) value else null

    // For `resultErr`: a `default` value can only be had inside a whole
    // defaulted struct, so a failure is one with the error written to it.
    internal fun setError(error: E) {
        err = error
    }

    // The members of ValueType, which must not read the value of a failure.

    /// Two results are equal when both hold equal values or both hold equal errors.
    operator fun equals(other: Result<T, E>): Boolean {
        if (err != null || other.err != null) return err == other.err
        return value == other.value
    }

    /// The hash code matching `equals`. All failures share one hash.
    override fun hashCode(): ULong = if (err != null) 0uL else hashOf(value)
}

/// A successful `Result` holding `value`.
fun <T, error E = {}> resultOk(value: T): Result<T, E> = Result<T, E>(value, null)

/// A failed `Result` holding `error`.
fun <T, error E> resultErr(error: E): Result<T, E> {
    var result = defaultValue<Result<T, E>>()
    result.setError(error)
    return result
}

/// Runs `body` and keeps what it returns or fails with: `resultOf { try f() }`.
fun <T, error E = {}> resultOf(body: () -> E!T): Result<T, E> {
    val value = try body() catch {
        else -> return resultErr<T, E>(ex)
    }
    return Result<T, E>(value, null)
}
