package kit.console

import kit.collection.*
import kit.core.*

// Argument declarations: a shared mutable `ArgDef` plus typed handles over it. Depends on
// ArgIds.k and Matches.k only (Matches only names the `Arg` trait, no top-level values).

/// What kind of command-line argument an `ArgDef` describes.
enum class ArgKind { Flag, Option, Positional }

/// A hint for shell completion of an argument's value.
enum class ValueHint { None, File, Dir, Choices, Custom }

/// The non-generic, mutable description of one argument. The parser, help and completion
/// read it; handles mutate it while the command is being declared.
class ArgDef(val id: Int, val name: String, val about: String) {
    /// The one-letter form (`-p`), or `null`.
    var short: Char? = null
    /// The placeholder shown in help (`--path <PATH>`).
    var valueName: String = "VALUE"
    var kind: ArgKind = ArgKind.Option
    /// Repeatable (`Opt.many()`, `Positional.many()`).
    var many: Boolean = false
    var required: Boolean = false
    /// The default value as text, or `null`.
    var default: String? = null
    /// Also accepts `--no-name` (flags only).
    var negatable: Boolean = false
    /// Left out of help and completion.
    var hidden: Boolean = false
    var hint: ValueHint = ValueHint.None
    /// The allowed values when `hint` is `Choices` (also offered first for `Custom`).
    var choices: ArrayList<String> = ArrayList<String>()
    /// The values to offer for a prefix when `hint` is `Custom`, or `null`. It runs inside the
    /// program (`PROGRAM __complete -- WORDS...`), so keep it fast.
    var completer: ((String) -> ArrayList<String>)? = null
    /// An erased validator over raw text: true when the typed parser accepts it. `null`
    /// means every text is valid (flags).
    var check: ((String) -> Boolean)? = null
    /// Why the typed parser rejects a raw text: the end of "invalid value 'x' for '--port': ...",
    /// or `null` when it accepts it (and for flags).
    var explain: ((String) -> String?)? = null
    /// Inherited by every subcommand of the command that declares it.
    var global: Boolean = false
}

/// A declared argument of any type; what `Command.arg` and `Command.args` take.
trait ArgSpec {
    /// The shared description of this argument.
    val def: ArgDef
}

/// A typed handle: `read` extracts the argument's value from `Matches`.
trait Arg<T> : ArgSpec {
    /// The value of this argument in `m`. Values were validated by `parse`, so this does not
    /// fail for a `Matches` that came from a successful parse.
    fun read(m: Matches): T
}

// Parsers are stored erased to `(String) -> T?` (null: rejected), so handles need no error
// type parameter.

/// The last value of `d` in `m`, falling back to the default text; `null` if neither exists
/// or the text does not parse.
private fun <T> lastValue(d: ArgDef, parse: (String) -> T?, m: Matches): T? {
    val vs = m.values(d.id)
    if (vs.size() > 0) return parse(vs[vs.size() - 1])
    val dflt = d.default
    if (dflt != null) return parse(dflt)
    return null
}

/// Every value of `d` in `m` parsed; texts that do not parse are skipped (cannot happen
/// after `parse`). With no occurrence the default text, if any, is used.
private fun <T> allValues(d: ArgDef, parse: (String) -> T?, m: Matches): List<T> {
    val out = ArrayList<T>()
    val vs = m.values(d.id)
    if (vs.size() == 0) {
        val dflt = d.default
        if (dflt != null) {
            val v = parse(dflt)
            if (v != null) out.add(v!!)
        }
        return out
    }
    for (i in 0..vs.size() - 1) {
        val v = parse(vs[i])
        if (v != null) out.add(v!!)
    }
    return out
}

private fun <T> validator(parse: (String) -> T?): (String) -> Boolean = { s -> parse(s) != null }

// The explanation of a rejected text; `parser` is the typed parser before erasure.
private fun <T, error E = {}> explainer(parser: (String) -> E!T): (String) -> String? = { s ->
    val r: Result<T, E> = resultOf { try parser(s) }
    val e = r.errorOrNull()
    if (e == null) null else describeValueError(e)
}

// The names a parser built with `choiceValue` allows, learned by feeding it a text no name can be:
// the `InvalidChoice` it fails with lists them. Sets `choices` and the `Choices` hint on `d`, so
// such arguments complete their names without an explicit `.choices(names)`. Other parsers are
// left alone (the probe text is rejected or accepted without any effect).
private fun <T, error E = {}> probeChoices(d: ArgDef, parser: (String) -> E!T) {
    val r: Result<T, E> = resultOf { try parser(" kit probe ") }
    val e = r.errorOrNull()
    if (e == null) return
    val names = allowedNames(e)
    if (names == null) return
    for (i in 0..names.size - 1) d.choices.add(names[i])
    d.hint = ValueHint.Choices
}

private fun allowedNames(e: Error): Array<String>? = when (e) {
    is InvalidChoice -> e.allowed
    else -> null
}

/// A boolean switch. `read` is true when it occurred (the last occurrence wins for a
/// negatable flag, where `--no-name` is stored as `"0"`).
class Flag(val def: ArgDef) : Arg<Boolean> {
    /// Sets the one-letter form.
    fun short(c: Char): Flag {
        def.short = c
        return this
    }

    /// Also accepts `--no-name`.
    fun negatable(): Flag {
        def.negatable = true
        return this
    }

    /// Inherits into subcommands.
    fun global(): Flag {
        def.global = true
        return this
    }

    /// Leaves it out of help and completion.
    fun hidden(): Flag {
        def.hidden = true
        return this
    }

    override fun read(m: Matches): Boolean {
        val vs = m.values(def.id)
        if (vs.size() == 0) return false
        return vs[vs.size() - 1] != "0"
    }
}

/// An optional `--name value` argument of type `T`; `read` gives `T?` (`null` when absent).
class Opt<T>(val def: ArgDef, val parse: (String) -> T?) : Arg<T?> {
    fun short(c: Char): Opt<T> {
        def.short = c
        return this
    }

    /// Sets the placeholder shown in help.
    fun value(name: String): Opt<T> {
        def.valueName = name
        return this
    }

    fun hidden(): Opt<T> {
        def.hidden = true
        return this
    }

    fun global(): Opt<T> {
        def.global = true
        return this
    }

    /// Restricts the shown/completed values and sets the `Choices` hint.
    fun choices(values: Array<String>): Opt<T> {
        def.choices.clear()
        for (i in 0..values.size - 1) def.choices.add(values[i])
        def.hint = ValueHint.Choices
        return this
    }

    fun hint(h: ValueHint): Opt<T> {
        def.hint = h
        return this
    }

    /// Completes the value with `f(prefix)` (the values that start with `prefix`; the result is
    /// filtered by the prefix anyway) and sets the `Custom` hint. The completer is only called
    /// through the program's hidden `__complete` command (see `Command.completions`).
    fun complete(f: (String) -> ArrayList<String>): Opt<T> {
        def.completer = f
        def.hint = ValueHint.Custom
        return this
    }

    /// Uses `text` (run through the parser) when the option is absent; read gives `T`.
    fun default(text: String): OptDefault<T> {
        def.default = text
        return OptDefault<T>(def, parse)
    }

    /// Makes the option mandatory; read gives `T`.
    fun required(): OptRequired<T> {
        def.required = true
        return OptRequired<T>(def, parse)
    }

    /// Allows repetition; read gives every value in order.
    fun many(): OptMany<T> {
        def.many = true
        return OptMany<T>(def, parse)
    }

    override fun read(m: Matches): T? = lastValue(def, parse, m)
}

/// An option with a default; `read` always gives a value.
class OptDefault<T>(val def: ArgDef, val parse: (String) -> T?) : Arg<T> {
    /// The option's value, or the default parsed. Traps if the default text itself does not
    /// parse (a declaration bug).
    override fun read(m: Matches): T = lastValue(def, parse, m)!!
}

/// A mandatory option; `read` always gives a value after a successful parse.
class OptRequired<T>(val def: ArgDef, val parse: (String) -> T?) : Arg<T> {
    /// Traps if the option is absent (cannot happen after a successful parse).
    override fun read(m: Matches): T = lastValue(def, parse, m)!!
}

/// A repeatable option; `read` gives all values in order (empty when absent).
class OptMany<T>(val def: ArgDef, val parse: (String) -> T?) : Arg<List<T>> {
    override fun read(m: Matches): List<T> = allValues(def, parse, m)
}

/// An optional positional argument; `read` gives `T?`.
class Positional<T>(val def: ArgDef, val parse: (String) -> T?) : Arg<T?> {
    /// Sets the placeholder shown in help.
    fun value(name: String): Positional<T> {
        def.valueName = name
        return this
    }

    fun hidden(): Positional<T> {
        def.hidden = true
        return this
    }

    fun hint(h: ValueHint): Positional<T> {
        def.hint = h
        return this
    }

    /// Restricts the shown/completed values and sets the `Choices` hint.
    fun choices(values: Array<String>): Positional<T> {
        def.choices.clear()
        for (i in 0..values.size - 1) def.choices.add(values[i])
        def.hint = ValueHint.Choices
        return this
    }

    /// Completes the value with `f(prefix)` and sets the `Custom` hint; see `Opt.complete`.
    fun complete(f: (String) -> ArrayList<String>): Positional<T> {
        def.completer = f
        def.hint = ValueHint.Custom
        return this
    }

    /// Uses `text` (run through the parser) when absent; read gives `T`.
    fun default(text: String): PositionalDefault<T> {
        def.default = text
        return PositionalDefault<T>(def, parse)
    }

    /// Makes the positional mandatory; read gives `T`.
    fun required(): PositionalRequired<T> {
        def.required = true
        return PositionalRequired<T>(def, parse)
    }

    /// Collects every remaining positional; read gives them in order.
    fun many(): PositionalMany<T> {
        def.many = true
        return PositionalMany<T>(def, parse)
    }

    override fun read(m: Matches): T? = lastValue(def, parse, m)
}

/// A positional with a default; `read` always gives a value.
class PositionalDefault<T>(val def: ArgDef, val parse: (String) -> T?) : Arg<T> {
    /// Traps if the default text does not parse (a declaration bug).
    override fun read(m: Matches): T = lastValue(def, parse, m)!!
}

/// A mandatory positional; `read` always gives a value after a successful parse.
class PositionalRequired<T>(val def: ArgDef, val parse: (String) -> T?) : Arg<T> {
    /// Traps if absent (cannot happen after a successful parse).
    override fun read(m: Matches): T = lastValue(def, parse, m)!!
}

/// A repeatable positional; `read` gives all values in order.
class PositionalMany<T>(val def: ArgDef, val parse: (String) -> T?) : Arg<List<T>> {
    override fun read(m: Matches): List<T> = allValues(def, parse, m)
}

/// Declares a boolean switch `--name`.
fun flag(name: String, about: String): Flag {
    val d = ArgDef(nextArgId(), name, about)
    d.kind = ArgKind.Flag
    return Flag(d)
}

/// Declares an option `--name <VALUE>` whose text is converted by `parser`.
fun <T, error E = {}> option(name: String, about: String, parser: (String) -> E!T): Opt<T> {
    val erased: (String) -> T? = { s -> try? parser(s) }
    val d = ArgDef(nextArgId(), name, about)
    d.kind = ArgKind.Option
    d.check = validator(erased)
    d.explain = explainer(parser)
    probeChoices(d, parser)
    return Opt<T>(d, erased)
}

/// Declares a positional argument `<name>` whose text is converted by `parser`.
fun <T, error E = {}> positional(
    name: String, about: String, parser: (String) -> E!T
): Positional<T> {
    val erased: (String) -> T? = { s -> try? parser(s) }
    val d = ArgDef(nextArgId(), name, about)
    d.kind = ArgKind.Positional
    d.valueName = name
    d.check = validator(erased)
    d.explain = explainer(parser)
    probeChoices(d, parser)
    return Positional<T>(d, erased)
}
