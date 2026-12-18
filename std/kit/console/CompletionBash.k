package kit.console

import kit.collection.*
import kit.core.*

// The bash completion script (Completion.k's `completionScript`). One `_PROG` function walks the
// words of the line with a small state machine generated from the command tree (the current
// command `cmd`, the number of positionals seen `npos`, an option waiting for its value `pend`),
// then answers from `case` tables: option and value lists are static; only `Custom` hints call
// `PROG __complete`. Written for bash 3.2 (macOS): no associative arrays, no `mapfile`.

private fun bashPrelude(): String = """
_@P@_words() {
    local w
    for w in $1; do
        [[ $w == "$cur"* ]] && COMPREPLY+=( "$w" )
    done
    return 0
}

_@P@_files() {
    local IFS=$'\n' f
    if type compopt >/dev/null 2>&1; then
        compopt -o filenames 2>/dev/null
        COMPREPLY+=( $(compgen -f -- "$cur") )
    else
        for f in $(compgen -f -- "$cur"); do
            [[ -d $f ]] && f+=/
            COMPREPLY+=( "$f" )
        done
    fi
    return 0
}

_@P@_dirs() {
    local IFS=$'\n' f
    if type compopt >/dev/null 2>&1; then
        compopt -o filenames 2>/dev/null
        COMPREPLY+=( $(compgen -d -- "$cur") )
    else
        for f in $(compgen -d -- "$cur"); do
            COMPREPLY+=( "$f/" )
        done
    fi
    return 0
}

# Custom completers: ask the program, which prints `value<TAB>description` lines.
_@P@_dynamic() {
    # Build the words before changing IFS: bash 3.2 joins "${words[@]:0:n}" with the first IFS character.
    local -a args=( "${words[@]:0:cword}" "$cur0" )
    local IFS=$'\n' line v
    for line in $(@N@ __complete -- "${args[@]}" 2>/dev/null); do
        v=${line%%$'\t'*}
        v=${v#"$eqp"}
        COMPREPLY+=( "$v" )
    done
    return 0
}

"""

private fun bashMain(): String = """
_@P@() {
    local line cur cur0 eqp cmd w i npos dd pend cword
    local -a words
    COMPREPLY=()
    line=${COMP_LINE:0:COMP_POINT}
    set -f
    words=( $line )
    set +f
    if [[ -z $line || $line == *[[:space:]] ]]; then
        words+=( "" )
    fi
    cword=$(( ${#words[@]} - 1 ))
    cur0=${words[cword]}
    cur=$cur0
    eqp=
    cmd=@P@
    npos=0
    dd=0
    pend=
    for (( i = 1; i < cword; i++ )); do
        w=${words[i]}
        if [[ -n $pend ]]; then
            pend=
            continue
        fi
        if (( dd )); then
            npos=$(( npos + 1 ))
            continue
        fi
        case $w in
            --) dd=1 ;;
            --*=*) ;;
            -*)
                if _@P@_takes "$cmd" "$w"; then
                    pend=$w
                fi
                ;;
            *)
                if (( npos > 0 )); then
                    npos=$(( npos + 1 ))
                else
                    case "$cmd:$w" in
@SUBS@
                        *) npos=$(( npos + 1 )) ;;
                    esac
                fi
                ;;
        esac
    done

    if [[ -n $pend ]]; then
        _@P@_value "$cmd" "$pend"
        return 0
    fi
    if (( ! dd )) && [[ $cur0 == --*=* ]]; then
        pend=${cur0%%=*}
        eqp=$pend=
        cur=${cur0#*=}
        if _@P@_takes "$cmd" "$pend"; then
            _@P@_value "$cmd" "$pend"
        fi
        return 0
    fi
    if (( ! dd )) && [[ $cur == -* ]]; then
        case $cmd in
@OPTS@
        esac
        return 0
    fi
    case "$cmd:$npos" in
@POS@
    esac
    return 0
}

complete -F _@P@ @N@
"""

// The statement that completes the values of `d` in a case arm; empty when there is nothing to do.
private fun bashValueAction(d: ArgDef, p: String): String {
    if (d.hint == ValueHint.File) return "_" + p + "_files"
    if (d.hint == ValueHint.Dir) return "_" + p + "_dirs"
    if (d.hint == ValueHint.Custom) return "_" + p + "_dynamic"
    val cs = compStaticChoices(d)
    if (cs.size() > 0) return "_" + p + "_words " + compQuoteSh(compJoin(cs, " "))
    return ""
}

// "run|r" patterns: `ident:name` for the name and each alias.
private fun bashSubPatterns(c: Command, parentIdent: String): String {
    val parts = ArrayList<String>()
    parts.add(parentIdent + ":" + c.name)
    val al = c.aliases()
    for (i in 0..al.size() - 1) parts.add(parentIdent + ":" + al[i])
    return compJoin(parts, "|")
}

// The `--opt` and `-o` patterns (`ident:--opt|ident:-o`) of every option that takes a value.
private fun bashValueOptions(c: Command, ident: String): ArrayList<String> {
    val out = ArrayList<String>()
    val ds = compOptions(c)
    for (i in 0..ds.size() - 1) {
        if (ds[i].kind != ArgKind.Option) continue
        val forms = compForms(ds[i])
        for (k in 0..forms.size() - 1) {
            if (forms[k].startsWith("--no-")) continue
            out.add(ident + ":" + forms[k])
        }
    }
    return out
}

internal fun bashCompletionScript(root: Command): String {
    val prog = root.name
    val p = compIdentPart(prog)
    val cmds = compCommands(root)
    val takes = StringBuilder.new()
    val values = StringBuilder.new()
    val subs = StringBuilder.new()
    val opts = StringBuilder.new()
    val pos = StringBuilder.new()
    for (ci in 0..cmds.size() - 1) {
        val c = cmds[ci]
        val ident = compIdent(c, root)
        val vo = bashValueOptions(c, ident)
        if (vo.size() > 0) takes.append("        " + compJoin(vo, "|") + ") return 0 ;;\n")
        val ds = compOptions(c)
        val names = ArrayList<String>()
        for (i in 0..ds.size() - 1) {
            val d = ds[i]
            val forms = compForms(d)
            for (k in 0..forms.size() - 1) names.add(forms[k])
            if (d.kind != ArgKind.Option) continue
            val action = bashValueAction(d, p)
            if (action.isEmpty() || d.id < 0) continue
            val pats = ArrayList<String>()
            for (k in 0..forms.size() - 1) pats.add(ident + ":" + forms[k])
            values.append("        " + compJoin(pats, "|") + ") " + action + " ;;\n")
        }
        opts.append(
            "            " + ident + ") _" + p + "_words " + compQuoteSh(compJoin(names, " ")) +
                " ;;\n"
        )

        val kids = compVisibleKids(c)
        for (ki in 0..kids.size() - 1) {
            val kid = kids[ki]
            subs.append(
                "                        " + bashSubPatterns(kid, ident) + ") cmd=" +
                    compIdent(kid, root) + "; npos=0 ;;\n"
            )
        }
        val ps = compPositionals(c)
        val kidNames = ArrayList<String>()
        for (ki in 0..kids.size() - 1) {
            kidNames.add(kids[ki].name)
            val al = kids[ki].aliases()
            for (j in 0..al.size() - 1) kidNames.add(al[j])
        }
        val count = if (ps.size() > 0) ps.size() else 1
        for (idx in 0..count - 1) {
            val acts = ArrayList<String>()
            if (idx == 0 && kidNames.size() > 0) {
                acts.add("_" + p + "_words " + compQuoteSh(compJoin(kidNames, " ")))
            }
            var many = false
            if (idx < ps.size()) {
                if (!ps[idx].hidden) {
                    val a = bashValueAction(ps[idx], p)
                    if (a.isNotEmpty()) acts.add(a)
                }
                many = ps[idx].many
            }
            if (acts.size() == 0) continue
            val key = if (many) ident + ":*" else ident + ":" + stringOf(idx)
            pos.append("        " + key + ") " + compJoin(acts, "; ") + " ;;\n")
        }
    }
    val sb = StringBuilder.new()
    sb.append("# bash completion for " + prog + ", generated by `" + prog + " completions bash`.\n")
    sb.append("# Load it with: source <(" + prog + " completions bash)\n\n")
    sb.append(compReplace(compReplace(bashPrelude(), "@P@", p), "@N@", prog))
    sb.append("\n# Whether the option word \$2 of command \$1 takes a value.\n")
    sb.append("_" + p + "_takes() {\n    case \"\$1:\$2\" in\n")
    sb.append(takes.toString())
    sb.append("    esac\n    return 1\n}\n\n")
    sb.append("# Completes the value of option \$2 of command \$1.\n")
    sb.append("_" + p + "_value() {\n    case \"\$1:\$2\" in\n")
    sb.append(values.toString())
    sb.append("        *:--color) _" + p + "_words 'auto always never' ;;\n")
    sb.append("    esac\n    return 0\n}\n")
    var main = compReplace(compReplace(bashMain(), "@P@", p), "@N@", prog)
    main = compReplace(main, "@SUBS@\n", subs.toString())
    main = compReplace(main, "@OPTS@\n", opts.toString())
    main = compReplace(main, "@POS@\n", pos.toString())
    sb.append("\n")
    sb.append(main)
    sb.append("\n")
    return sb.toString()
}
