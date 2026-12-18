package kit.console

import kit.collection.*
import kit.core.*

// Ready-made value parsers for `option(name, about, parser)`. A parser is a `(String) -> E!T`;
// Kit has no `::fn` references, so the fixed parsers are top-level vals holding lambdas and the
// parameterised ones are functions returning a lambda.

/// The text of an option value was empty where a path was required.
error object EmptyPath

/// The text is not `true`, `false`, `yes`, `no`, `1` or `0` (any case).
error class InvalidBool(val text: String)

/// The text is not an integer in `min..max` (it is not a number, or it is outside the range).
error class RangeError(val text: String, val min: Int, val max: Int)

/// The text is none of the allowed names.
error class InvalidChoice(val text: String, val allowed: Array<String>)

/// The error of an application's own value parser: `expected` completes "invalid value 'x' for
/// '--size': ...", for example `a number of bytes`.
error class InvalidValue(val text: String, val expected: String)

/// The `String` itself; never fails.
val stringValue: (String) -> String = { s -> s }

/// A decimal `Int` (`kit.core.parseInt`); fails with `ParseError`.
val intValue: (String) -> ParseError!Int = { s -> try parseInt(s) }

/// A decimal `Long` (`kit.core.parseLong`); fails with `ParseError`.
val longValue: (String) -> ParseError!Long = { s -> try parseLong(s) }

/// A `Double` (`kit.core.parseDouble`); fails with `ParseError`.
val doubleValue: (String) -> ParseError!Double = { s -> try parseDouble(s) }

/// A non-empty path text, returned unchanged. The path is not checked for existence or
/// validity; fails with `EmptyPath` on empty text.
val pathValue: (String) -> EmptyPath!String = { s -> if (s.isEmpty()) return EmptyPath else s }

// ASCII-lowercases `s`; other bytes (and so all UTF-8 sequences) are kept.
private fun asciiLower(s: String): String = String.create(s.length) { i ->
    val b = s.byteAt(i)
    val c = b.toInt()
    if (c >= 65 && c <= 90) (c + 32).toUByte() else b
}

/// A boolean: `true`/`yes`/`1` give true, `false`/`no`/`0` give false, compared ASCII
/// case-insensitively. Anything else fails with `InvalidBool`.
val boolValue: (String) -> InvalidBool!Boolean = { s ->
    val t = asciiLower(s)
    if (t == "true" || t == "yes" || t == "1") true
    else if (t == "false" || t == "no" || t == "0") false
    else return InvalidBool(s)
}

/// A parser for an `Int` between `min` and `max` inclusive (for example a port:
/// `intRange(1, 65535)`). Non-numeric text and out-of-range numbers both fail with
/// `RangeError`, carrying the text and the bounds.
fun intRange(min: Int, max: Int): (String) -> RangeError!Int = { s ->
    val n = try? parseInt(s)
    if (n == null || n < min || n > max) return RangeError(s, min, max)
    n
}

/// A parser mapping an exact (case-sensitive) name from `names` to the value at the same
/// index in `values`. Unknown text fails with `InvalidChoice`, which lists `names`.
/// `names` and `values` must have the same size.
fun <T> choiceValue(names: Array<String>, values: Array<T>): (String) -> InvalidChoice!T = { s ->
    var found = -1
    for (i in 0..names.size - 1) {
        if (found < 0 && names[i] == s) found = i
    }
    if (found < 0) return InvalidChoice(s, names)
    values[found]
}

/// The allowed names of an `InvalidChoice`, comma separated, for example `a, b, c`.
fun describeAllowed(e: InvalidChoice): String {
    val parts = ArrayList<String>()
    for (n in e.allowed) parts.add(n)
    return joinToString(parts, ", ")
}

/// A message fragment describing what a failed parse expected, to complete
/// `invalid value 'x' for --port: ...`. Covers `ParseError`, `EmptyPath`, `InvalidBool`,
/// `RangeError` and `InvalidChoice`; any other error gives `a valid value`.
fun describeValueError(e: Error): String = when (e) {
    is InvalidNumber -> "expected a number"
    is NumberOverflow -> "number out of range"
    is EmptyPath -> "expected a non-empty path"
    is InvalidBool -> "expected true, false, yes, no, 1 or 0"
    is RangeError -> "expected an integer between ${e.min} and ${e.max}"
    is InvalidChoice -> "expected one of: ${describeAllowed(e)}"
    is InvalidValue -> "expected ${e.expected}"
    else -> "a valid value"
}
