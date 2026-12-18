package kit.console

import kit.collection.*
import kit.core.*

// Shell completion: the dynamic walker (`completeWords`), the script entry point
// (`completionScript`) and the helpers the three generators (CompletionBash.k, CompletionZsh.k,
// CompletionFish.k) share. Everything here only reads the command model (Command.k, Arg.k); the
// built-in `completions` and hidden `__complete` commands are attached by `Command.completions()`.

/// A shell that `completionScript` can generate for.
enum class Shell { Bash, Zsh, Fish }

/// The text is not `bash`, `zsh` or `fish`.
error class InvalidShell(val text: String)

/// Parses `bash`, `zsh` or `fish` (case-sensitive).
fun parseShell(text: String): InvalidShell!Shell {
    if (text == "bash") return Shell.Bash
    if (text == "zsh") return Shell.Zsh
    if (text == "fish") return Shell.Fish
    return InvalidShell(text)
}

/// One completion: the whole text that replaces the word being completed, and a short
/// description (empty when there is none).
class Candidate(val value: String, val description: String)

/// The completion script of `root` for `shell`, ending in a newline. It is generated only from the
/// command model, so it lists the visible subcommands (with aliases), the long and short options
/// of every command (own, inherited `global` ones and the built-in `--help`, `-h`, `--version`,
/// `-V` and `--color`), descriptions (zsh and fish show them) and a value hint per argument:
/// `File` and `Dir` use the shell's own file completion, `Choices` are listed in the script, and
/// only `Custom` calls back into the program (`PROGRAM __complete -- WORDS...`, see
/// `Command.completions`). Hidden commands and arguments are left out. The program name in the
/// script is `root.name`.
fun completionScript(root: Command, shell: Shell): String {
    if (shell == Shell.Bash) return bashCompletionScript(root)
    if (shell == Shell.Zsh) return zshCompletionScript(root)
    return fishCompletionScript(root)
}

/// The completions for the word being completed.
///
/// `words` are the command line words after the program name up to and including the word being
/// completed, which is last and may be empty. The walk follows subcommand names and aliases; an
/// option that takes a value consumes the next word (`--opt=value` carries its own); a bare `--`
/// makes everything after it positional. Then, for the last word:
///
/// - after an option that expects a value (`--color`, or `--opt=` in the word itself), the values
///   of its hint: the `Choices`, and for `Custom` also the completer's results, both filtered by
///   the typed prefix. With `--opt=PREFIX` every candidate keeps the `--opt=` prefix, because a
///   candidate replaces the whole word. `File`, `Dir` and `None` give no candidates: the shell
///   completes file names itself, and the generated scripts know the hint statically;
/// - a word starting with `-` completes option names (long, short and `--no-NAME`; the command's
///   own, inherited globals and built-ins), leaving out those already used unless they are `many`;
/// - otherwise the visible subcommand names and aliases when the command has subcommands and no
///   positional was consumed yet, and the values of the next positional.
///
/// Hidden commands and arguments are never offered. Candidates are in declaration order.
fun completeWords(root: Command, words: Array<String>): ArrayList<Candidate> {
    val list = ArrayList<String>()
    for (i in 0..words.size - 1) list.add(words[i])
    return completeWordList(root, list)
}

/// `completeWords` over a list; the endpoint behind `PROGRAM __complete`.
fun completeWordList(root: Command, words: List<String>): ArrayList<Candidate> {
    val w = CompWalker(root)
    val n = words.size()
    if (n == 0) return w.complete("")
    for (i in 0..n - 2) w.feed(words[i])
    return w.complete(words[n - 1])
}

// ---- helpers shared with the generators ----

// The text up to the first line break (a one-line description), trimmed.
internal fun compFirstLine(s: String): String {
    val ls = s.lines()
    if (ls.size() == 0) return ""
    return ls[0].trim()
}

internal fun compReplace(s: String, from: String, to: String): String {
    if (s.indexOf(from) < 0) return s
    val sb = StringBuilder.new()
    var i = 0
    while (true) {
        val j = s.indexOf(from, i)
        if (j < 0) break
        sb.append(s.substring(i, j))
        sb.append(to)
        i = j + from.length
    }
    sb.append(s.substring(i))
    return sb.toString()
}

// `s` as one single-quoted word for bash and zsh.
internal fun compQuoteSh(s: String): String = "'" + compReplace(s, "'", "'\\''") + "'"

// `s` as one single-quoted word for fish (inside single quotes fish only treats `\\` and `\'`).
internal fun compQuoteFish(s: String): String =
    "'" + compReplace(compReplace(s, "\\", "\\\\"), "'", "\\'") + "'"

// `s` with every byte that is not an ASCII letter or digit replaced by `_`: a shell identifier part.
internal fun compIdentPart(s: String): String {
    val sb = StringBuilder.new()
    for (i in 0..s.length - 1) {
        val b = s.byteAt(i)
        val c = b.toInt()
        val ok = c >= 48 && c <= 57 || c >= 65 && c <= 90 || c >= 97 && c <= 122
        if (ok) sb.appendByte(b) else sb.append("_")
    }
    return sb.toString()
}

// The identifier of `c` below `root`: `kit`, `kit__query`, `kit__query__refs`.
internal fun compIdent(c: Command, root: Command): String {
    val p = c.parent
    if (c === root || p == null) return compIdentPart(c.name)
    return compIdent(p, root) + "__" + compIdentPart(c.name)
}

// The command names from below `root` joined with `/`; empty for `root` itself.
internal fun compPathKey(c: Command, root: Command): String {
    val p = c.parent
    if (c === root || p == null) return ""
    val up = compPathKey(p, root)
    if (up.isEmpty()) return c.name
    return up + "/" + c.name
}

private fun compCollect(c: Command, out: ArrayList<Command>) {
    out.add(c)
    val ks = c.children()
    for (i in 0..ks.size() - 1) {
        if (!ks[i].hidden) compCollect(ks[i], out)
    }
}

// `root` and every visible descendant in declaration order (parents before children).
internal fun compCommands(root: Command): ArrayList<Command> {
    val out = ArrayList<Command>()
    compCollect(root, out)
    return out
}

internal fun compVisibleKids(c: Command): ArrayList<Command> {
    val out = ArrayList<Command>()
    val ks = c.children()
    for (i in 0..ks.size() - 1) {
        if (!ks[i].hidden) out.add(ks[i])
    }
    return out
}

// The positionals declared on `c`, hidden ones included (they still take an index).
internal fun compPositionals(c: Command): ArrayList<ArgDef> {
    val out = ArrayList<ArgDef>()
    val ds = c.argDefs()
    for (i in 0..ds.size() - 1) {
        if (ds[i].kind == ArgKind.Positional) out.add(ds[i])
    }
    return out
}

internal fun compColorChoices(): Array<String> = arrayOf("auto", "always", "never")

// The built-in `--color WHEN` as an argument description (id -1).
internal fun compColorDef(): ArgDef {
    val d = ArgDef(-1, "color", "When to use colors (auto, always, never)")
    d.kind = ArgKind.Option
    d.valueName = "WHEN"
    d.hint = ValueHint.Choices
    val cs = compColorChoices()
    for (i in 0..cs.size - 1) d.choices.add(cs[i])
    return d
}

internal fun compHelpDef(c: Command): ArgDef {
    val d = ArgDef(-1, "help", "Print help")
    d.kind = ArgKind.Flag
    if (c.findShort('h') == null) d.short = 'h'
    return d
}

internal fun compVersionDef(c: Command): ArgDef {
    val d = ArgDef(-1, "version", "Print version")
    d.kind = ArgKind.Flag
    if (c.findShort('V') == null) d.short = 'V'
    return d
}

// The built-in options that apply to `c` and that no declared argument shadows.
internal fun compBuiltins(c: Command): ArrayList<ArgDef> {
    val out = ArrayList<ArgDef>()
    if (c.findLong("color") == null) out.add(compColorDef())
    if (c.findLong("help") == null) out.add(compHelpDef(c))
    if (c.parent == null && c.version != null && c.findLong("version") == null) {
        out.add(compVersionDef(c))
    }
    return out
}

// The options and flags of `c` that are offered: its own, inherited globals, then the built-ins.
internal fun compOptions(c: Command): ArrayList<ArgDef> {
    val out = ArrayList<ArgDef>()
    val ds = c.visibleDefs()
    for (i in 0..ds.size() - 1) {
        val d = ds[i]
        if (d.kind != ArgKind.Positional && !d.hidden) out.add(d)
    }
    val bs = compBuiltins(c)
    for (i in 0..bs.size() - 1) out.add(bs[i])
    return out
}

// The word forms of an option, in the order they are listed: `-p`, `--path`, `--no-path`.
internal fun compForms(d: ArgDef): ArrayList<String> {
    val out = ArrayList<String>()
    val sh = d.short
    if (sh != null) out.add("-" + "${sh}")
    out.add("--" + d.name)
    if (d.negatable) out.add("--no-" + d.name)
    return out
}

// The `Custom` values go through the program, the `Choices` are static.
internal fun compIsCustom(d: ArgDef): Boolean = d.hint == ValueHint.Custom

// The choices a script lists statically: only for the `Choices` hint.
internal fun compStaticChoices(d: ArgDef): ArrayList<String> {
    if (d.hint == ValueHint.Choices) return d.choices
    return ArrayList<String>()
}

internal fun compJoin(parts: List<String>, sep: String): String = joinToString(parts, sep)

// ---- the dynamic walker ----

private class CompWalker(val root: Command) {
    var cur: Command = root
    var posIdx: Int = 0
    var posConsumed: Boolean = false
    var dashdash: Boolean = false
    // The long names of the options seen so far.
    val used: ArrayList<String> = ArrayList<String>()
    // The option that expects the next word as its value, or `--color` (`pendingColor`).
    var pending: ArgDef? = null
    var pendingColor: Boolean = false

    fun isUsed(d: ArgDef): Boolean {
        if (d.many) return false
        for (i in 0..used.size() - 1) {
            if (used[i] == d.name) return true
        }
        return false
    }

    // Consumes one completed word.
    fun feed(w: String) {
        if (pending != null || pendingColor) {
            pending = null
            pendingColor = false
            return
        }
        if (dashdash) {
            positional()
            return
        }
        if (w == "--") {
            dashdash = true
        } else if (w.startsWith("--")) {
            longOption(w)
        } else if (w.startsWith("-") && w.length > 1) {
            shortOptions(w)
        } else {
            plainWord(w)
        }
    }

    fun longOption(w: String) {
        val body = w.substring(2)
        val eq = body.indexOf('=')
        val name = if (eq >= 0) body.substring(0, eq) else body
        val d = cur.findLong(name)
        if (d != null) {
            used.add(d.name)
            if (d.kind == ArgKind.Option && eq < 0) pending = d
            return
        }
        if (name.startsWith("no-")) {
            val neg = cur.findLong(name.substring(3))
            if (neg != null) used.add(neg.name)
            return
        }
        if (name == "color") {
            used.add("color")
            if (eq < 0) pendingColor = true
        }
    }

    fun shortOptions(w: String) {
        val body = w.substring(1)
        var j = 0
        while (j < body.length) {
            val b = body.byteAt(j).toInt()
            if (b >= 128) return
            val d = cur.findShort(b.toChar())
            j += 1
            if (d == null) continue
            used.add(d.name)
            if (d.kind == ArgKind.Option) {
                // The rest of the cluster is the value; otherwise the next word is.
                if (j >= body.length) pending = d
                return
            }
        }
    }

    fun plainWord(w: String) {
        if (!posConsumed && cur.children().size() > 0) {
            val child = cur.findChild(w)
            if (child != null) {
                cur = child
                posIdx = 0
                return
            }
        }
        positional()
    }

    fun positional() {
        posConsumed = true
        val defs = compPositionals(cur)
        if (posIdx < defs.size() && !defs[posIdx].many) posIdx += 1
    }

    fun addChoice(out: ArrayList<Candidate>, value: String, prefix: String, keep: String) {
        if (value.startsWith(prefix)) out.add(Candidate(keep + value, ""))
    }

    // The values of `d` that start with `prefix`; each candidate is prefixed with `keep`.
    fun addValues(out: ArrayList<Candidate>, d: ArgDef, prefix: String, keep: String) {
        if (d.hint != ValueHint.Choices && d.hint != ValueHint.Custom) return
        for (i in 0..d.choices.size() - 1) addChoice(out, d.choices[i], prefix, keep)
        if (d.hint != ValueHint.Custom) return
        val f = d.completer
        if (f == null) return
        val rs = f(prefix)
        for (i in 0..rs.size() - 1) addChoice(out, rs[i], prefix, keep)
    }

    fun addColor(out: ArrayList<Candidate>, prefix: String, keep: String) {
        val cs = compColorChoices()
        for (i in 0..cs.size - 1) addChoice(out, cs[i], prefix, keep)
    }

    fun addOptions(out: ArrayList<Candidate>, word: String) {
        val ds = compOptions(cur)
        for (i in 0..ds.size() - 1) {
            val d = ds[i]
            if (isUsed(d)) continue
            val forms = compForms(d)
            val about = compFirstLine(d.about)
            for (k in 0..forms.size() - 1) {
                if (forms[k].startsWith(word)) out.add(Candidate(forms[k], about))
            }
        }
    }

    fun addCommands(out: ArrayList<Candidate>, prefix: String) {
        val ks = compVisibleKids(cur)
        for (i in 0..ks.size() - 1) {
            val k = ks[i]
            val about = compFirstLine(k.about)
            if (k.name.startsWith(prefix)) out.add(Candidate(k.name, about))
            val al = k.aliases()
            for (j in 0..al.size() - 1) {
                if (al[j].startsWith(prefix)) out.add(Candidate(al[j], about))
            }
        }
    }

    fun complete(word: String): ArrayList<Candidate> {
        val out = ArrayList<Candidate>()
        val p = pending
        if (p != null) {
            addValues(out, p, word, "")
            return out
        }
        if (pendingColor) {
            addColor(out, word, "")
            return out
        }
        if (!dashdash && word.startsWith("--")) {
            val eq = word.indexOf('=')
            if (eq >= 0) {
                val name = word.substring(2, eq)
                val value = word.substring(eq + 1)
                val keep = word.substring(0, eq + 1)
                val d = cur.findLong(name)
                if (d != null) {
                    if (d.kind == ArgKind.Option) addValues(out, d, value, keep)
                } else if (name == "color") {
                    addColor(out, value, keep)
                }
                return out
            }
        }
        if (!dashdash && word.startsWith("-")) {
            addOptions(out, word)
            return out
        }
        if (dashdash && cur.trailingName != null) return out
        if (!dashdash && !posConsumed) addCommands(out, word)
        val defs = compPositionals(cur)
        if (posIdx < defs.size()) addValues(out, defs[posIdx], word, "")
        return out
    }
}
