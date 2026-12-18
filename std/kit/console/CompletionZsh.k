package kit.console

import kit.collection.*
import kit.core.*

// The zsh completion script (Completion.k's `completionScript`): one `_arguments` function per
// command (`_PROG`, `_PROG__sub`, ...), a `_describe` list of subcommands where a command has
// any, and `Custom` hints answered by `PROG __complete`. The file works both as an autoloaded
// `_PROG` on the `fpath` and when sourced after `compinit`.

private fun zshPrelude(): String = """
# Custom completers: ask the program, which prints `value<TAB>description` lines.
_@P@_custom_values() {
    local -a reply
    local line v d cur=${@P@_all[-1]} eqp=
    [[ $cur == --*=* ]] && eqp=${cur%%=*}=
    for line in "${(@f)$(@N@ __complete -- "${@P@_all[@]}" 2>/dev/null)}"; do
        [[ -n $line ]] || continue
        v=${line%%$'\t'*}
        v=${v#$eqp}
        d=
        [[ $line == *$'\t'* ]] && d=${line#*$'\t'}
        v=${v//:/\\:}
        reply+=( "$v${d:+:$d}" )
    done
    _describe -t values 'value' reply
}

"""

private fun zshEpilogue(): String = """
if [ "$funcstack[1]" = "_@P@" ]; then
    _@P@ "$@"
else
    compdef _@P@ @N@
fi
"""

// `s` inside an `_arguments` spec: the characters that structure a spec are backslash-escaped.
private fun zshSpecText(s: String): String {
    var t = compReplace(s, "\\", "\\\\")
    t = compReplace(t, "[", "\\[")
    t = compReplace(t, "]", "\\]")
    t = compReplace(t, ":", "\\:")
    t = compReplace(t, "\$", "\\\$")
    t = compReplace(t, "`", "\\`")
    return t
}

// The `_arguments` action that completes the values of `d`.
private fun zshAction(d: ArgDef, p: String): String {
    if (d.hint == ValueHint.File) return "_files"
    if (d.hint == ValueHint.Dir) return "_files -/"
    if (d.hint == ValueHint.Custom) return "_" + p + "_custom_values"
    val cs = compStaticChoices(d)
    if (cs.size() > 0) return "(" + compJoin(cs, " ") + ")"
    return ""
}

// The `_arguments` specs of one option or flag: one per form.
private fun zshOptionSpecs(d: ArgDef, p: String, out: ArrayList<String>) {
    val forms = compForms(d)
    val sh = d.short
    val about = zshSpecText(compFirstLine(d.about))
    var excl = ""
    if (!(d.many && d.kind == ArgKind.Option)) excl = "(" + compJoin(forms, " ") + ")"
    val star = if (d.many && d.kind == ArgKind.Option) "*" else ""
    for (i in 0..forms.size() - 1) {
        val f = forms[i]
        var tail = ""
        if (d.kind == ArgKind.Option) {
            val marker = if (f.startsWith("--")) "=" else "+"
            tail = marker + "[" + about + "]:" + zshSpecText(d.valueName) + ":" + zshAction(d, p)
        } else {
            tail = "[" + about + "]"
        }
        out.add(excl + star + f + tail)
    }
}

// The `_arguments` specs of the positionals of a command without subcommands.
private fun zshPositionalSpecs(c: Command, p: String, out: ArrayList<String>) {
    val ps = compPositionals(c)
    for (i in 0..ps.size() - 1) {
        val d = ps[i]
        val name = zshSpecText(d.valueName)
        val action = if (d.hidden) "" else zshAction(d, p)
        if (d.many) {
            out.add("*:" + name + ":" + action)
            return
        }
        val n = stringOf(i + 1)
        if (d.required) out.add(n + ":" + name + ":" + action)
        else out.add(n + "::" + name + ":" + action)
    }
}

private fun zshArguments(specs: ArrayList<String>, state: Boolean): String {
    val sb = StringBuilder.new()
    sb.append(if (state) "    _arguments -C" else "    _arguments")
    for (i in 0..specs.size() - 1) {
        sb.append(" \\\n        ")
        sb.append(compQuoteSh(specs[i]))
    }
    return sb.toString()
}

// The line that records the whole command line for `Custom` completers (root function only).
private fun zshAllInit(): String = """
    local -a @P@_all
    @P@_all=( "${(@)words[1,CURRENT]}" )
"""

private fun zshKidsHead(): String = """
    local curcontext="$curcontext" state state_descr line ret=1
    typeset -A opt_args
"""

private fun zshKidsTailTemplate(): String = """
    case $state in
        command)
            local -a commands
            commands=(
@LIST@
            )
            _describe -t commands '@PATH@ command' commands && ret=0
            ;;
        args)
            case $line[1] in
@CASES@
            esac
            ;;
    esac
    return $ret
}

"""

// The `_describe` entries and `case` arms for the subcommands of `c`.
private fun zshKidsTail(c: Command, root: Command, p: String): String {
    val list = StringBuilder.new()
    val cases = StringBuilder.new()
    val kids = compVisibleKids(c)
    for (i in 0..kids.size() - 1) {
        val k = kids[i]
        val about = compFirstLine(k.about)
        val names = ArrayList<String>()
        names.add(k.name)
        val al = k.aliases()
        for (j in 0..al.size() - 1) names.add(al[j])
        for (j in 0..names.size() - 1) {
            val entry = compReplace(names[j], ":", "\\:") + ":" + about
            list.append("                " + compQuoteSh(entry) + "\n")
        }
        cases.append(
            "                " + compJoin(names, "|") + ") _" + compIdent(k, root) +
                " && ret=0 ;;\n"
        )
    }
    var t = compReplace(zshKidsTailTemplate(), "@LIST@\n", list.toString())
    t = compReplace(t, "@CASES@\n", cases.toString())
    return compReplace(t, "@PATH@", compReplace(c.path(), "'", ""))
}

internal fun zshCompletionScript(root: Command): String {
    val prog = root.name
    val p = compIdentPart(prog)
    val cmds = compCommands(root)
    val sb = StringBuilder.new()
    sb.append("#compdef " + prog + "\n")
    sb.append("# zsh completion for " + prog + ", generated by `" + prog + " completions zsh`.\n")
    sb.append(
        "# Save it as `_" + prog +
            "` in a directory on your fpath, or source it after compinit.\n\n"
    )
    sb.append(compReplace(compReplace(zshPrelude(), "@P@", p), "@N@", prog))
    sb.append("\n")
    for (ci in 0..cmds.size() - 1) {
        val c = cmds[ci]
        val ident = compIdent(c, root)
        val kids = compVisibleKids(c)
        val specs = ArrayList<String>()
        val ds = compOptions(c)
        for (i in 0..ds.size() - 1) zshOptionSpecs(ds[i], p, specs)
        sb.append("_" + ident + "() {\n")
        if (kids.size() == 0) {
            if (c === root) sb.append(compReplace(zshAllInit(), "@P@", p) + "\n")
            zshPositionalSpecs(c, p, specs)
            sb.append(zshArguments(specs, false))
            sb.append("\n}\n\n")
            continue
        }
        sb.append(zshKidsHead() + "\n")
        if (c === root) sb.append(compReplace(zshAllInit(), "@P@", p) + "\n")
        specs.add("1:command:->command")
        specs.add("*::arg:->args")
        sb.append(zshArguments(specs, true))
        sb.append(" && ret=0\n")
        sb.append(zshKidsTail(c, root, p) + "\n")
    }
    sb.append(compReplace(compReplace(zshEpilogue(), "@P@", p), "@N@", prog) + "\n")
    return sb.toString()
}
