package kit.console

import kit.collection.*
import kit.core.*

// The command model: a tree of commands with declared arguments. Pure data plus lookups;
// the parser and help renderer live in other files and read it through the accessors.

/// A command (the root or a subcommand) built with chained calls. Methods that configure
/// return `this`; so do `subcommand(child)` and `subcommands(...)`, which attach commands built
/// on their own, while `subcommand(name, about)` returns the new child.
class Command(val name: String, val about: String) {
    private var longText: String = ""
    private var versionText: String? = null
    private var parentCmd: Command? = null
    private var trailingText: String? = null
    private var actionFn: ((Matches) -> Unit)? = null
    private var isHidden: Boolean = false
    /// The longer description shown by `--help`; empty when unset.
    val longAbout: String get() = longText
    /// The version text, or `null`. Only meaningful on the root command.
    val version: String? get() = versionText
    /// The parent command, or `null` for the root.
    val parent: Command? get() = parentCmd
    /// The name of the positional that collects everything after `--`, or `null`.
    val trailingName: String? get() = trailingText
    /// Run by the dispatcher when this command is selected; `null` when unset.
    val action: ((Matches) -> Unit)? get() = actionFn
    /// Left out of help and completion.
    val hidden: Boolean get() = isHidden
    private val kids: ArrayList<Command> = ArrayList<Command>()
    private val defs: ArrayList<ArgDef> = ArrayList<ArgDef>()
    private val usage: ArrayList<String> = ArrayList<String>()
    private val names: ArrayList<String> = ArrayList<String>()

    /// Sets the version text.
    fun version(v: String): Command {
        versionText = v
        return this
    }

    /// Sets the longer description.
    fun longAbout(text: String): Command {
        longText = text
        return this
    }

    /// Attaches an existing command as a subcommand and returns `this` (the parent), so calls
    /// chain: `Command("kit", "...").subcommand(a).subcommand(b)`. A command can be built on its
    /// own and attached later; its `global` arguments and its path then follow the new parent.
    /// Fails with `IllegalArgumentException` when `child` already has a parent, when `child` is
    /// this command or one of its ancestors (a cycle), or when its name or one of its aliases is
    /// already taken by a sibling.
    fun subcommand(child: Command): Command {
        val old = child.parentCmd
        if (old != null) {
            throw IllegalArgumentException("command '${child.name}' is already a subcommand of '${old.path()}'")
        }
        var up: Command? = this
        while (up != null) {
            require(up !== child, "command '${child.name}' cannot be attached to '${path()}': it would contain itself")
            up = up.parent
        }
        requireFreeName(child.name, null)
        for (i in 0..child.names.size() - 1) requireFreeName(child.names[i], null)
        child.parentCmd = this
        kids.add(child)
        return this
    }

    /// Attaches several existing commands in order and returns `this`; see `subcommand(child)`
    /// for the failures. Children before the failing one stay attached.
    fun subcommands(children: Array<Command>): Command {
        for (i in 0..children.size - 1) subcommand(children[i])
        return this
    }

    /// Creates a subcommand, attaches it and returns the new child (not `this`). Fails with
    /// `IllegalArgumentException` when a sibling already has that name or alias.
    fun subcommand(name: String, about: String): Command {
        val child = Command(name, about)
        subcommand(child)
        return child
    }

    /// Declares an argument.
    fun arg(a: ArgSpec): Command {
        defs.add(a.def)
        return this
    }

    /// Declares several arguments in order.
    fun args(a: Array<ArgSpec>): Command {
        for (i in 0..a.size - 1) defs.add(a[i].def)
        return this
    }

    /// Adds an example invocation shown in help.
    fun example(text: String): Command {
        usage.add(text)
        return this
    }

    /// Collects everything after `--` into `Matches.trailing()`; `name` is shown in help.
    fun trailing(name: String): Command {
        trailingText = name
        return this
    }

    /// Adds an alternative name for this command. Fails with `IllegalArgumentException` when a
    /// sibling (already attached) has that name or alias.
    fun alias(name: String): Command {
        val p = parentCmd
        if (p != null) p.requireFreeName(name, this)
        names.add(name)
        return this
    }

    /// Leaves this command out of help and completion.
    fun hidden(): Command {
        isHidden = true
        return this
    }

    /// Adds shell completion to this command, which must be the root, and returns `this`, so it
    /// chains: `Command("kit", "...").subcommands(...).completions()`. Attach it after the other
    /// subcommands (it adds two itself):
    ///
    /// - a visible `completions SHELL` subcommand (`bash`, `zsh` or `fish`) that prints the script
    ///   of `completionScript`, and whose `--help` explains how to install it;
    /// - a hidden `__complete` subcommand that takes the command line words after `--`, the program
    ///   name first, and prints one candidate per line as `value`, a tab and the description (see
    ///   `completeWords`). The scripts call it only for `Custom` hints; its output is empty when
    ///   there is nothing to offer. It is hidden from help and from the scripts.
    ///
    /// Fails with `IllegalArgumentException` when a subcommand called `completions` or
    /// `__complete` exists.
    fun completions(): Command {
        val root = this
        val prog = name
        val shell = positional(
            "SHELL", "The shell to generate for: bash, zsh or fish",
            choiceValue(arrayOf("bash", "zsh", "fish"), arrayOf(Shell.Bash, Shell.Zsh, Shell.Fish))
        ).required()
        val install = "Prints a completion script for SHELL (bash, zsh or fish) to standard output. " +
            "It is generated from the command definition: subcommands, options, value choices and " +
            "descriptions.\n\nTo install it:\n\n" +
            "bash: add `source <($prog completions bash)` to ~/.bashrc, or save the script where " +
            "bash-completion finds it:\n" +
            "$prog completions bash > ~/.local/share/bash-completion/completions/$prog\n\n" +
            "zsh: save the script in a directory on your fpath and run compinit after it:\n" +
            "$prog completions zsh > ~/.zfunc/_$prog\n" +
            "(and fpath=(~/.zfunc \$fpath) before compinit in ~/.zshrc)\n\n" +
            "fish: save the script in the completions directory:\n" +
            "$prog completions fish > ~/.config/fish/completions/$prog.fish"
        val script = Command("completions", "Print a shell completion script (bash, zsh or fish)")
            .longAbout(install)
            .arg(shell)
            .example("$prog completions bash")
            .example("$prog completions zsh > ~/.zfunc/_$prog")
            .action { m -> out.print(completionScript(root, m.get(shell))) }
        val dynamic = Command("__complete", "Print completion candidates for the words after --")
            .hidden()
            .trailing("words")
            .action { m ->
                val ws = m.trailing()
                val rest = ArrayList<String>()
                for (i in 1..ws.size() - 1) rest.add(ws[i])
                val cs = completeWordList(root, rest)
                for (i in 0..cs.size() - 1) {
                    val c = cs[i]
                    out.println(if (c.description.isEmpty()) c.value else c.value + "\t" + c.description)
                }
            }
        subcommand(script)
        subcommand(dynamic)
        return this
    }

    /// Sets the function run when this command is selected.
    fun action(f: (Matches) -> Unit): Command {
        actionFn = f
        return this
    }

    /// Parses `args` with this command as the root; see the top-level `parse`.
    fun parse(args: Array<String>): UsageError!ParseOutcome = try parseArgs(this, args)

    /// Parses `args`, prints help, version and usage errors, runs the selected action, and
    /// returns the exit status (0, or 2 for a usage error); see `runApp`.
    fun run(args: Array<String>): Int = runApp(this, args)

    /// The direct subcommands in declaration order.
    fun children(): List<Command> = kids

    /// The arguments declared on this command only (not inherited globals).
    fun argDefs(): List<ArgDef> = defs

    /// The example invocations.
    fun examples(): List<String> = usage

    /// The alternative names.
    fun aliases(): List<String> = names

    /// The full name from the root: `"kit check"`.
    fun path(): String {
        val p = parent
        if (p == null) return name
        return p.path() + " " + name
    }

    /// The subcommand called `n` (by name or alias), or `null`.
    fun findChild(n: String): Command? {
        for (i in 0..kids.size() - 1) {
            val k = kids[i]
            if (k.matchesName(n)) return k
        }
        return null
    }

    /// Every argument that applies here: this command's own, then the `global` ones of each
    /// ancestor from the nearest outwards.
    fun visibleDefs(): List<ArgDef> {
        val out = ArrayList<ArgDef>()
        for (i in 0..defs.size() - 1) out.add(defs[i])
        var c = parent
        while (c != null) {
            val ds = c.defs
            for (i in 0..ds.size() - 1) {
                if (ds[i].global) out.add(ds[i])
            }
            c = c.parent
        }
        return out
    }

    /// The option or flag with short form `c`, here or in an ancestor's globals; own
    /// arguments win.
    fun findShort(c: Char): ArgDef? {
        val ds = visibleDefs()
        for (i in 0..ds.size() - 1) {
            val d = ds[i]
            if (d.kind != ArgKind.Positional && d.short == c) return d
        }
        return null
    }

    /// The option or flag called `--n`, here or in an ancestor's globals; own arguments win.
    fun findLong(n: String): ArgDef? {
        val ds = visibleDefs()
        for (i in 0..ds.size() - 1) {
            val d = ds[i]
            if (d.kind != ArgKind.Positional && d.name == n) return d
        }
        return null
    }

    // Fails unless no child other than `except` is called `n` (by name or alias).
    private fun requireFreeName(n: String, except: Command?) {
        for (i in 0..kids.size() - 1) {
            val k = kids[i]
            require(k === except || !k.matchesName(n), "command '${path()}' already has a subcommand named '$n'")
        }
    }

    private fun matchesName(n: String): Boolean {
        if (name == n) return true
        for (i in 0..names.size() - 1) {
            if (names[i] == n) return true
        }
        return false
    }
}
