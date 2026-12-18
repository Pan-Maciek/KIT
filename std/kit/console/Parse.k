package kit.console

import kit.collection.*
import kit.core.*

// The command-line parser: turns an argument array into a `ParseOutcome` using the command
// model (Command.k, Arg.k). Pure: it prints nothing and never exits; `Run.k` acts on the outcome.

/// What a successful parse decided. `colorMode` is the value of the global `--color=` option
/// when it was given, else `null`.
sealed trait ParseOutcome {
    /// The command the outcome is about (the selected one, or the help target).
    val command: Command
    /// The `--color` choice, or `null` when it was not given.
    val colorMode: ColorMode?
}

/// Run `command` with the parsed `matches`.
class Run(val command: Command, val matches: Matches, val colorMode: ColorMode?) : ParseOutcome

/// Show the help of `command`: the long form (`--help`) when `long`, else the short form (`-h`).
/// Also produced by `help [SUBCOMMAND...]` (short) and by a command that has subcommands but no
/// action.
class ShowHelp(val command: Command, val long: Boolean, val colorMode: ColorMode?) : ParseOutcome

/// Show the version of `command` (the root, which has a version).
class ShowVersion(val command: Command, val colorMode: ColorMode?) : ParseOutcome

/// The arguments were invalid. `message` is complete user-facing text without an `error:` prefix;
/// `command` is the command whose usage applies (the deepest one selected).
error class UsageError(val command: Command, val message: String)

// Decoded UTF-8 helpers for clustered short options.
private fun cpLength(b: Int): Int {
    if (b >= 240) return 4
    if (b >= 224) return 3
    if (b >= 192) return 2
    return 1
}

private fun cpAt(s: String, i: Int, len: Int): Int {
    val b = s.byteAt(i).toInt()
    if (len == 1) return b
    var cp = if (len == 4) b and 7 else if (len == 3) b and 15 else b and 31
    for (k in 1..len - 1) cp = cp shl 6 or (s.byteAt(i + k).toInt() and 63)
    return cp
}

private fun joinNames(names: ArrayList<String>): String = joinToString(names, ", ")

private class ArgParser(val root: Command, val args: Array<String>) {
    var cur: Command = root
    val matches: Matches = Matches()
    val path: ArrayList<String> = ArrayList<String>()
    var color: ColorMode? = null
    // 0: none, 1: -h, 2: --help
    var helpKind: Int = 0
    var wantVersion: Boolean = false
    var helpMode: Boolean = false
    var posIdx: Int = 0
    var posConsumed: Boolean = false
    var dashdash: Boolean = false
    var at: Int = 0

    // The next argument as an option value, or null when none is left.
    fun nextValue(): String? {
        if (at >= args.size) return null
        val v = args[at]
        at += 1
        return v
    }

    fun positionalDefs(c: Command): ArrayList<ArgDef> {
        val out = ArrayList<ArgDef>()
        val ds = c.argDefs()
        for (i in 0..ds.size() - 1) {
            if (ds[i].kind == ArgKind.Positional) out.add(ds[i])
        }
        return out
    }

    fun versionAllowed(): Boolean = cur.parent == null && cur.version != null

    fun invalidValue(def: ArgDef, display: String, text: String): String {
        var msg = "invalid value '${text}' for '${display}'"
        val ex = def.explain
        val why = if (ex != null) ex(text) else null
        if (why != null) {
            msg = msg + ": " + why
        } else if (def.choices.size() > 0) {
            msg = msg + ": expected one of: ${joinNames(def.choices)}"
        }
        return msg
    }

    // Records `text` for `def` after validation; non-many arguments may occur once.
    fun store(def: ArgDef, display: String, text: String): String? {
        if (!def.many && matches.has(def.id)) {
            return "the argument '${display}' cannot be used multiple times"
        }
        val chk = def.check
        if (chk != null && !chk(text)) return invalidValue(def, display, text)
        matches.addValue(def.id, text)
        return null
    }

    // A flag occurrence; repeats are harmless (read() is the last occurrence).
    fun storeFlag(def: ArgDef, text: String) {
        matches.addValue(def.id, text)
    }

    fun descend(child: Command) {
        cur = child
        path.add(child.name)
        posIdx = 0
    }

    fun unknownCommand(word: String): String {
        val cands = ArrayList<String>()
        val kids = cur.children()
        for (i in 0..kids.size() - 1) {
            val k = kids[i]
            if (k.hidden) continue
            cands.add(k.name)
            val al = k.aliases()
            for (j in 0..al.size() - 1) cands.add(al[j])
        }
        cands.add("help")
        val s = suggest(word, cands)
        if (s != null) return "unknown command '${word}'; did you mean '${s}'?"
        return "unknown command '${word}'"
    }

    fun unknownOption(shown: String, name: String): String {
        val cands = ArrayList<String>()
        val ds = cur.visibleDefs()
        for (i in 0..ds.size() - 1) {
            val d = ds[i]
            if (d.kind == ArgKind.Positional || d.hidden) continue
            cands.add(d.name)
            if (d.negatable) cands.add("no-" + d.name)
        }
        cands.add("help")
        cands.add("color")
        if (versionAllowed()) cands.add("version")
        val s = suggest(name, cands)
        if (s != null) return "unknown option '${shown}'; did you mean '--${s}'?"
        return "unknown option '${shown}'"
    }

    fun setColor(display: String, text: String?): String? {
        if (text == null) return "option '${display}' requires a value"
        val m = try? parseColorMode(text)
        if (m == null) {
            return "invalid value '${text}' for '${display}': expected one of: auto, always, never"
        }
        color = m
        return null
    }

    // Applies a declared flag or option given as `--name`/`-c` (`display`), with an optional
    // inline value (`--name=value`).
    fun applyDef(def: ArgDef, display: String, inline: String?): String? {
        if (def.kind == ArgKind.Flag) {
            if (inline != null) return "option '${display}' does not take a value"
            storeFlag(def, "1")
            return null
        }
        var v = inline
        if (v == null) v = nextValue()
        if (v == null) return "option '${display}' requires a value"
        return store(def, display, v)
    }

    fun handleLong(a: String): String? {
        val body = a.substring(2)
        val eq = body.indexOf('=')
        var name = body
        var inline: String? = null
        if (eq >= 0) {
            name = body.substring(0, eq)
            inline = body.substring(eq + 1)
        }
        val shown = "--" + name
        val def = cur.findLong(name)
        if (def != null) return applyDef(def, shown, inline)
        if (name.startsWith("no-")) {
            val pos = cur.findLong(name.substring(3))
            if (pos != null && pos.kind == ArgKind.Flag && pos.negatable) {
                if (inline != null) return "option '${shown}' does not take a value"
                storeFlag(pos, "0")
                return null
            }
        }
        if (name == "help") {
            if (inline != null) return "option '--help' does not take a value"
            helpKind = 2
            return null
        }
        if (name == "version" && versionAllowed()) {
            if (inline != null) return "option '--version' does not take a value"
            wantVersion = true
            return null
        }
        if (name == "color") {
            var v = inline
            if (v == null) v = nextValue()
            return setColor("--color", v)
        }
        return unknownOption(shown, name)
    }

    fun handleShort(a: String): String? {
        val body = a.substring(1)
        var j = 0
        while (j < body.length) {
            val len = cpLength(body.byteAt(j).toInt())
            val ch = cpAt(body, j, len).toChar()
            val shown = "-" + body.substring(j, j + len)
            val def = cur.findShort(ch)
            j += len
            if (def == null) {
                if (shown == "-h") {
                    helpKind = 1
                } else if (shown == "-V" && versionAllowed()) {
                    wantVersion = true
                } else {
                    return "unknown option '${shown}'"
                }
            } else if (def.kind == ArgKind.Flag) {
                storeFlag(def, "1")
            } else {
                // An option takes the rest of the cluster (`-xv`) or the next argument.
                var v: String? = null
                if (j < body.length) v = body.substring(j) else v = nextValue()
                if (v == null) return "option '${shown}' requires a value"
                return store(def, shown, v)
            }
        }
        return null
    }

    fun handlePositional(a: String): String? {
        if (dashdash && cur.trailingName != null) {
            matches.addTrailing(a)
            return null
        }
        posConsumed = true
        val defs = positionalDefs(cur)
        if (posIdx >= defs.size()) return "unexpected argument '${a}'"
        val d = defs[posIdx]
        val shown = "<" + d.valueName + ">"
        val chk = d.check
        if (chk != null && !chk(a)) return invalidValue(d, shown, a)
        matches.addValue(d.id, a)
        if (!d.many) posIdx += 1
        return null
    }

    fun handleWord(a: String): String? {
        if (!posConsumed && !dashdash && cur.children().size() > 0) {
            val child = cur.findChild(a)
            if (child != null) {
                descend(child)
                return null
            }
            if (helpMode) return unknownCommand(a)
            if (a == "help" && positionalDefs(cur).size() == 0) {
                helpMode = true
                return null
            }
            if (positionalDefs(cur).size() == 0) return unknownCommand(a)
        }
        return handlePositional(a)
    }

    // The first error message, or null. Stops at the first error.
    fun scan(): String? {
        while (at < args.size) {
            val a = args[at]
            at += 1
            var err: String? = null
            if (dashdash) {
                err = handlePositional(a)
            } else if (a == "--") {
                dashdash = true
            } else if (a.startsWith("--")) {
                err = handleLong(a)
            } else if (a.startsWith("-") && a.length > 1) {
                err = handleShort(a)
            } else {
                err = handleWord(a)
            }
            if (err != null) return err
        }
        return null
    }

    fun missingRequired(): String? {
        var c: Command? = cur
        while (c != null) {
            val ds = c.argDefs()
            for (i in 0..ds.size() - 1) {
                val d = ds[i]
                if (d.required && !matches.has(d.id)) {
                    if (d.kind == ArgKind.Positional)
                        return "missing required argument '<${d.valueName}>'"
                    return "missing required option '--${d.name}'"
                }
            }
            c = c.parent
        }
        return null
    }
}

/// Parses `args` (the program arguments without the program name) against the command tree under
/// `root`.
///
/// Syntax: `--x=v`, `--x v`, `-x v`, `-xv`, clustered short flags (`-abc`; the last may take a
/// value), `--no-x` for a negatable flag (stored as `"0"`; a flag occurrence is stored as `"1"`),
/// `--` (everything after it is positional, or collected by `Command.trailing`) and a bare `-`
/// (a positional). An option's value is always the next argument, even if it starts with `-`.
/// Values are validated with `ArgDef.check` before they are stored; defaults are not stored
/// (`read` falls back to them).
///
/// A bare word selects a subcommand (name or alias) while no positional has been consumed. Global
/// options of ancestors are accepted anywhere below them. `help [SUBCOMMAND...]` yields
/// `ShowHelp` for the target. The built-ins `-h`/`--help`, `-V`/`--version` (root with a version
/// only) and `--color=auto|always|never` are accepted everywhere unless the app declares an
/// argument with the same name; `--help`/`-h` take precedence over usage errors found later (or
/// earlier) in the same argument list, then `--version`.
///
/// Repetition: a flag may be repeated (the last occurrence wins); any other non-`many` option given
/// twice is a `UsageError`. Required options and positionals that are missing are a `UsageError`.
/// Ending on a command that has subcommands but no action gives `ShowHelp` (short form).
///
/// `Matches.path()` is the command names from the root: `["kit", "check"]`.
fun parse(root: Command, args: Array<String>): UsageError!ParseOutcome = try parseArgs(root, args)

/// The implementation of `parse`; also what `Command.parse` calls (a member named `parse` cannot
/// call the top-level `parse` by name).
fun parseArgs(root: Command, args: Array<String>): UsageError!ParseOutcome {
    val p = ArgParser(root, args)
    p.path.add(root.name)
    val err = p.scan()
    p.matches.setPath(p.path)
    if (err != null) {
        // Scanning stopped at the first error: a later `-h`/`--help` still wins.
        var i = p.at
        while (i < args.size && args[i] != "--") {
            if (args[i] == "-h" && p.helpKind == 0) p.helpKind = 1
            if (args[i] == "--help") p.helpKind = 2
            i += 1
        }
    }
    if (p.helpKind != 0) return ShowHelp(p.cur, p.helpKind == 2, p.color)
    if (err != null) return UsageError(p.cur, err)
    if (p.wantVersion) return ShowVersion(root, p.color)
    if (p.helpMode) return ShowHelp(p.cur, false, p.color)
    if (p.cur.children().size() > 0 && p.cur.action == null) return ShowHelp(p.cur, false, p.color)
    val missing = p.missingRequired()
    if (missing != null) return UsageError(p.cur, missing)
    return Run(p.cur, p.matches, p.color)
}
