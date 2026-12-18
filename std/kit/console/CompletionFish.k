package kit.console

import kit.collection.*
import kit.core.*

// The fish completion script (Completion.k's `completionScript`): `complete -c PROG` entries with
// `-n` conditions and `-d` descriptions. The conditions call small helper functions that find the
// current command path (`query/refs`), the number of positionals seen and an option waiting for
// its value once per command line (cached in global `__PROG_*` variables). Commands are named by
// their path from the root joined with `/` (empty for the root). `Custom` hints call
// `PROG __complete`; fish reads its `value<TAB>description` lines as they are.

private fun fishPrelude(): String = """
# Walks the words before the cursor and caches the result for the other conditions:
# the command path, the positionals seen and an option that waits for its value.
function __@P@_ctx
    set -l toks (commandline -opc)
    set -l key (string join -- ' ' $toks)
    if test "$key" = "$__@P@_key"
        return
    end
    set -g __@P@_key "$key"
    set -g __@P@_path ""
    set -g __@P@_npos 0
    set -g __@P@_pend ""
    set -e toks[1]
    set -l dd 0
    for w in $toks
        if test -n "$__@P@_pend"
            set __@P@_pend ""
            continue
        end
        if test $dd -eq 1
            set __@P@_npos (math $__@P@_npos + 1)
            continue
        end
        if test "$w" = "--"
            set dd 1
            continue
        end
        if string match -q -- '-*' "$w"
            switch "$__@P@_path:$w"
@TAKES@
            end
            continue
        end
        if test $__@P@_npos -eq 0
            switch "$__@P@_path:$w"
@SUBS@
            end
        end
        set __@P@_npos (math $__@P@_npos + 1)
    end
end

# True when the current command is KEY.
function __@P@_cmd
    __@P@_ctx
    test "$__@P@_path" = "$argv[1]"
end

# True when the current command is KEY or below it (inherited global options).
function __@P@_under
    __@P@_ctx
    test "$__@P@_path" = "$argv[1]"; or string match -q -- "$argv[1]/*" "$__@P@_path"
end

# True when the option (given as `-s X -l NAME` like __fish_seen_argument) was not used yet, or is
# the option whose value is being completed.
function __@P@_fresh
    __@P@_ctx
    test -n "$__@P@_pend"; and return 0
    not __fish_seen_argument $argv
end

# True when the next word is positional number IDX (0-based) of command KEY; with a third
# argument also for every later one.
function __@P@_pos
    __@P@_ctx
    test "$__@P@_path" = "$argv[1]"; or return 1
    test -z "$__@P@_pend"; or return 1
    if test (count $argv) -ge 3
        test $__@P@_npos -ge $argv[2]
    else
        test $__@P@_npos -eq $argv[2]
    end
end

# Custom completers: ask the program, which prints `value<TAB>description` lines.
function __@P@_dynamic
    set -l tok (commandline -ct)
    set -l lines (@N@ __complete -- (commandline -opc) "$tok" 2>/dev/null)
    if string match -q -r -- '^--[^=]+=' "$tok"
        string replace -r -- '^--[^=]+=' '' $lines
    else
        printf '%s\n' $lines
    end
end

complete -c @N@ -f
"""

// The `complete` flags for the values of `d`: `-x` (a required value, no files) when it is an
// option's value and `-f` for a positional, then its hint.
private fun fishValueFlags(d: ArgDef, p: String, takesValue: Boolean): String {
    val no = if (takesValue) " -x" else " -f"
    if (d.hint == ValueHint.File) return if (takesValue) " -r -F" else " -F"
    if (d.hint == ValueHint.Dir) return no + " -a '(__fish_complete_directories)'"
    if (d.hint == ValueHint.Custom) return no + " -a '(__" + p + "_dynamic)'"
    val cs = compStaticChoices(d)
    if (cs.size() > 0) return no + " -a " + compQuoteFish(compJoin(cs, " "))
    return if (takesValue) " -x" else ""
}

// A command path as an argument of a condition function: bare when it only has name characters.
private fun fishKeyArg(key: String): String {
    if (key.isEmpty()) return "\"\""
    for (i in 0..key.length - 1) {
        val c = key.byteAt(i).toInt()
        val ok =
            c >= 48 && c <= 57 || c >= 65 && c <= 90 || c >= 97 && c <= 122 || c == 45 || c == 95 ||
                c == 47 || c == 46
        if (!ok) return compQuoteSh(key)
    }
    return key
}

// The `-s` and `-l` flags naming `d` (and `-l no-NAME` as a second entry is added by the caller).
private fun fishNameFlags(d: ArgDef): String {
    val sh = d.short
    var s = ""
    if (sh != null) s = " -s " + "${sh}"
    return s + " -l " + d.name
}

// The condition that `d` is still offered: unused, or the option whose value is being completed.
private fun fishFresh(d: ArgDef, p: String): String {
    val sh = d.short
    var s = "__" + p + "_fresh"
    if (sh != null) s = s + " -s " + "${sh}"
    return s + " -l " + d.name
}

private fun fishDescription(d: ArgDef): String = " -d " + compQuoteFish(compFirstLine(d.about))

// One `complete` line for option or flag `d` under the condition `cond` (empty: always).
private fun fishOptionLine(prog: String, p: String, d: ArgDef, cond: String): String {
    var c = cond
    if (!d.many || d.kind != ArgKind.Option) {
        val seen = fishFresh(d, p)
        c = if (c.isEmpty()) seen else c + "; and " + seen
    }
    val sb = StringBuilder.new()
    sb.append("complete -c " + prog)
    if (c.isNotEmpty()) sb.append(" -n " + compQuoteFish(c))
    sb.append(fishNameFlags(d))
    sb.append(fishValueFlags(d, p, d.kind == ArgKind.Option))
    sb.append(fishDescription(d))
    sb.append("\n")
    if (d.negatable) {
        sb.append("complete -c " + prog)
        if (cond.isNotEmpty()) sb.append(" -n " + compQuoteFish(cond))
        sb.append(" -l no-" + d.name + fishDescription(d) + "\n")
    }
    return sb.toString()
}

internal fun fishCompletionScript(root: Command): String {
    val prog = root.name
    val p = compIdentPart(prog)
    val cmds = compCommands(root)
    val takeLines = ArrayList<String>()
    val subs = StringBuilder.new()
    val entries = StringBuilder.new()
    for (ci in 0..cmds.size() - 1) {
        val c = cmds[ci]
        val key = compPathKey(c, root)
        val ds = compOptions(c)
        val pats = ArrayList<String>()
        for (i in 0..ds.size() - 1) {
            if (ds[i].kind != ArgKind.Option) continue
            val forms = compForms(ds[i])
            for (k in 0..forms.size() - 1) pats.add(compQuoteFish(key + ":" + forms[k]))
        }
        if (pats.size() > 0) takeLines.add("                    " + compJoin(pats, " "))
        val kids = compVisibleKids(c)
        for (ki in 0..kids.size() - 1) {
            val kid = kids[ki]
            val pats2 = ArrayList<String>()
            pats2.add(compQuoteFish(key + ":" + kid.name))
            val al = kid.aliases()
            for (j in 0..al.size() - 1) pats2.add(compQuoteFish(key + ":" + al[j]))
            subs.append("                case " + compJoin(pats2, " ") + "\n")
            subs.append(
                "                    set __" + p + "_path " +
                    compQuoteFish(compPathKey(kid, root)) + "; continue\n"
            )
        }
    }
    // Entries, grouped by command: subcommands, own options, positionals.
    for (ci in 0..cmds.size() - 1) {
        val c = cmds[ci]
        val key = compPathKey(c, root)
        val kids = compVisibleKids(c)
        entries.append("\n# " + c.path() + "\n")
        val posCond = "__" + p + "_pos " + fishKeyArg(key) + " 0"
        for (ki in 0..kids.size() - 1) {
            val kid = kids[ki]
            val names = ArrayList<String>()
            names.add(kid.name)
            val al = kid.aliases()
            for (j in 0..al.size() - 1) names.add(al[j])
            for (j in 0..names.size() - 1) {
                entries.append(
                    "complete -c " + prog + " -n " + compQuoteFish(posCond) + " -a " +
                        compQuoteFish(names[j]) + " -d " + compQuoteFish(compFirstLine(kid.about)) +
                        "\n"
                )
            }
        }
        val own = c.argDefs()
        val cmdCond = "__" + p + "_cmd " + fishKeyArg(key)
        val underCond = if (key.isEmpty()) "" else "__" + p + "_under " + fishKeyArg(key)
        for (i in 0..own.size() - 1) {
            val d = own[i]
            if (d.kind == ArgKind.Positional || d.hidden) continue
            entries.append(fishOptionLine(prog, p, d, if (d.global) underCond else cmdCond))
        }
        val ps = compPositionals(c)
        for (i in 0..ps.size() - 1) {
            val d = ps[i]
            if (d.hidden) continue
            val flags = fishValueFlags(d, p, false)
            if (flags.isNotEmpty()) {
                val cond =
                    "__" + p + "_pos " + fishKeyArg(key) + " " + stringOf(i) +
                        if (d.many) " rest" else ""
                entries.append("complete -c " + prog + " -n " + compQuoteFish(cond) + flags + "\n")
            }
            if (d.many) break
        }
    }
    val sb = StringBuilder.new()
    sb.append("# fish completion for " + prog + ", generated by `" + prog + " completions fish`.\n")
    sb.append("# Save it as ~/.config/fish/completions/" + prog + ".fish\n\n")
    var pre = compReplace(compReplace(fishPrelude(), "@P@", p), "@N@", prog)
    val takes =
        "                case \\\n" + compJoin(takeLines, " \\\n") +
            "\n                    set __" + p + "_pend \$w\n"
    pre = compReplace(pre, "@TAKES@\n", takes)
    pre = compReplace(pre, "@SUBS@\n", subs.toString())
    sb.append(pre)
    sb.append("\n# Built-in options\n")
    sb.append(
        "complete -c " + prog +
            " -l color -x -a 'auto always never' -d 'When to use colors (auto, always, never)'\n"
    )
    sb.append("complete -c " + prog + " -s h -l help -d 'Print help'\n")
    if (root.version != null)
        sb.append(
            "complete -c " + prog + " -n '__" + p +
                "_cmd \"\"' -s V -l version -d 'Print version'\n"
        )
    sb.append(entries.toString())
    return sb.toString()
}
