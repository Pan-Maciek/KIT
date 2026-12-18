package kit.console

import kit.collection.*
import kit.core.*

// The help renderer: turns a `Command` tree into clap/cargo-style help text. It only reads the
// model (Command.k, Arg.k) and paints through a `Stream` (Stream.k), so it cannot drift from the
// parser. Nothing here prints; callers print the returned string.

// Section headings and the `Usage:` word are bold and underlined; option and command names are
// cyan. Both become plain text when the stream has colour off.
private val helpHeadingStyle: Style = bold + underline
private val helpNameStyle: Style = cyan

// The widest name column (in characters) before a description moves to its own line.
private val helpMaxNameColumn: Int = 28

private fun helpPad(n: Int): String {
    val sb = StringBuilder.new()
    var i = 0
    while (i < n) {
        sb.append(" ")
        i += 1
    }
    return sb.toString()
}

// ASCII-uppercases `s`; other bytes are kept.
private fun helpUpper(s: String): String = String.create(s.length) { i ->
    val b = s.byteAt(i)
    val c = b.toInt()
    if (c >= 97 && c <= 122) (c - 32).toUByte() else b
}

// The text up to the first line break (a one-line `about`).
private fun helpFirstLine(s: String): String {
    val ls = s.lines()
    if (ls.size() == 0) return ""
    return ls[0].trim()
}

// How an argument appears in usage and in the `Arguments:` section: `<FILE>`, `[FILE]...`.
private fun helpPositional(d: ArgDef): String {
    val n = helpUpper(d.valueName)
    val base = if (d.required) "<" + n + ">" else "[" + n + "]"
    return if (d.many) base + "..." else base
}

// The left column of an option or flag: `-p, --path <PATH>`, `    --json`, `--[no-]color`.
private fun helpOptionLeft(d: ArgDef): String {
    val sh = d.short
    val prefix = if (sh != null) "-" + "${sh}" + ", " else "    "
    val long = if (d.negatable) "--[no-]" + d.name else "--" + d.name
    if (d.kind == ArgKind.Flag) return prefix + long
    val v = long + " <" + d.valueName + ">"
    return prefix + if (d.many) v + "..." else v
}

// The description of an argument with its annotations. Required and default are always shown;
// the possible values only in the long form.
private fun helpDescription(d: ArgDef, long: Boolean): String {
    val sb = StringBuilder.new()
    sb.append(if (long) d.about else helpFirstLine(d.about))
    if (d.required) sb.append(" [required]")
    val dflt = d.default
    if (dflt != null) sb.append(" [default: " + dflt + "]")
    if (long && d.choices.size() > 0) {
        sb.append(" [possible values: " + joinToString(d.choices, ", ") + "]")
    }
    return sb.toString().trim()
}

// One heading with aligned `left  description` rows, descriptions wrapped to `width` with a
// hanging indent. A name wider than the name column keeps its row and the description starts
// on the next line.
private fun helpSection(
    s: Stream, title: String, lefts: List<String>, descs: List<String>, width: Int
): String {
    var w = 0
    for (i in 0..lefts.size() - 1) {
        if (lefts[i].length > w) w = lefts[i].length
    }
    if (w > helpMaxNameColumn) w = helpMaxNameColumn
    val col = 2 + w + 2
    val sb = StringBuilder.new()
    sb.append(s.paint(helpHeadingStyle, title))
    for (i in 0..lefts.size() - 1) {
        val left = lefts[i]
        val desc = descs[i]
        sb.append("\n  ")
        sb.append(s.paint(helpNameStyle, left))
        if (desc.isEmpty()) continue
        val wrapped = wrapText(desc, width, col)
        if (left.length > w) {
            sb.append("\n")
            sb.append(wrapped)
        } else {
            sb.append(helpPad(w - left.length + 2))
            sb.append(wrapped.substring(col))
        }
    }
    return sb.toString()
}

private fun helpVisibleChildren(cmd: Command): List<Command> {
    val out = ArrayList<Command>()
    val ks = cmd.children()
    for (i in 0..ks.size() - 1) {
        if (!ks[i].hidden) out.add(ks[i])
    }
    return out
}

private fun helpVisibleDefs(cmd: Command): List<ArgDef> {
    val out = ArrayList<ArgDef>()
    val ds = cmd.visibleDefs()
    for (i in 0..ds.size() - 1) {
        if (!ds[i].hidden) out.add(ds[i])
    }
    return out
}

/// The unstyled usage text of `cmd`, for example `Usage: kit check [OPTIONS] [FILE]...`.
///
/// `[OPTIONS]` is always present (`--help` exists on every command). Then come the visible
/// positionals (`<ARG>` required, `[ARG]` optional, `...` for many), `[-- <NAME>...]` when the
/// command collects trailing arguments, and `<COMMAND>` when it has visible subcommands and no
/// action or `[COMMAND]` when it has both.
fun usageLine(cmd: Command): String {
    val sb = StringBuilder.new()
    sb.append("Usage: ")
    sb.append(cmd.path())
    sb.append(" [OPTIONS]")
    val ds = helpVisibleDefs(cmd)
    for (i in 0..ds.size() - 1) {
        if (ds[i].kind == ArgKind.Positional) {
            sb.append(" ")
            sb.append(helpPositional(ds[i]))
        }
    }
    val tr = cmd.trailingName
    if (tr != null) sb.append(" [-- <" + helpUpper(tr) + ">...]")
    if (helpVisibleChildren(cmd).size() > 0) {
        sb.append(if (cmd.action == null) " <COMMAND>" else " [COMMAND]")
    }
    return sb.toString()
}

/// The hint printed after a usage error, for example
/// `For more information, try 'kit check --help'.`
fun shortHint(cmd: Command): String = "For more information, try '" + cmd.path() + " --help'."

/// The complete help text of `cmd`, without a trailing newline and without printing it.
///
/// `long = false` is the `-h` form: one line per item. `long = true` is the `--help` form: it
/// shows `longAbout` instead of `about` when set, full descriptions, `[possible values: ...]`
/// and the `Examples:` section (examples never appear in the short form).
///
/// Layout: the description, a blank line, the usage line, then the sections `Commands:`
/// (visible subcommands with aliases, as `check (c)`), `Arguments:`, `Options:` and
/// `Examples:`; empty sections are skipped. `Options:` lists this command's visible options and
/// inherited globals, then the built-ins: `--color <WHEN>`, `-h, --help` and, only when `cmd` is
/// the root and has a version, `-V, --version`. Name columns are padded to the widest entry
/// (at most 28 columns) and descriptions are wrapped to `s.width`.
///
/// Colour is applied only through `s.paint`, so a stream whose `mode` is `ColorMode.Never`
/// gives plain deterministic text.
fun helpText(cmd: Command, long: Boolean, s: Stream): String = helpTextWidth(cmd, long, s, s.width)

/// Like `helpText`, but wraps to `width` columns instead of `s.width`.
fun helpTextWidth(cmd: Command, long: Boolean, s: Stream, width: Int): String {
    val blocks = ArrayList<String>()
    val head = if (long && cmd.longAbout.isNotEmpty()) cmd.longAbout else cmd.about
    if (head.isNotEmpty()) blocks.add(wrapText(head, width, 0))
    val usage = usageLine(cmd)
    blocks.add(s.paint(helpHeadingStyle, "Usage:") + usage.substring(6))

    val kids = helpVisibleChildren(cmd)
    if (kids.size() > 0) {
        val lefts = ArrayList<String>()
        val descs = ArrayList<String>()
        for (i in 0..kids.size() - 1) {
            val k = kids[i]
            val al = k.aliases()
            lefts.add(if (al.size() > 0) k.name + " (" + joinToString(al, ", ") + ")" else k.name)
            descs.add(if (long) k.about else helpFirstLine(k.about))
        }
        blocks.add(helpSection(s, "Commands:", lefts, descs, width))
    }

    val ds = helpVisibleDefs(cmd)
    val pl = ArrayList<String>()
    val pd = ArrayList<String>()
    val ol = ArrayList<String>()
    val od = ArrayList<String>()
    for (i in 0..ds.size() - 1) {
        val d = ds[i]
        if (d.kind == ArgKind.Positional) {
            pl.add(helpPositional(d))
            pd.add(helpDescription(d, long))
        } else {
            ol.add(helpOptionLeft(d))
            od.add(helpDescription(d, long))
        }
    }
    val tr = cmd.trailingName
    if (tr != null) {
        pl.add("[" + helpUpper(tr) + "]...")
        pd.add("Arguments after `--`")
    }
    if (pl.size() > 0) blocks.add(helpSection(s, "Arguments:", pl, pd, width))

    ol.add("    --color <WHEN>")
    od.add(
        if (long) "When to use colors [default: auto] [possible values: auto, always, never]"
        else "When to use colors (auto, always, never)"
    )
    ol.add("-h, --help")
    od.add(if (long) "Print help" else "Print help (see more with '--help')")
    if (cmd.parent == null && cmd.version != null) {
        ol.add("-V, --version")
        od.add("Print version")
    }
    blocks.add(helpSection(s, "Options:", ol, od, width))

    val ex = cmd.examples()
    if (long && ex.size() > 0) {
        val sb = StringBuilder.new()
        sb.append(s.paint(helpHeadingStyle, "Examples:"))
        for (i in 0..ex.size() - 1) {
            sb.append("\n  ")
            sb.append(s.paint(helpNameStyle, ex[i]))
        }
        blocks.add(sb.toString())
    }
    return joinToString(blocks, "\n\n")
}
