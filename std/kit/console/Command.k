package kit.console

import kit.collection.*
import kit.core.*

// The command model: a tree of commands with declared arguments. Pure data plus lookups;
// the parser and help renderer live in other files and read it through the accessors.

/// A command (the root or a subcommand) built with chained calls. Methods that configure
/// return `this`; `subcommand` returns the new child.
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

    /// Adds a subcommand and returns the new child (not `this`).
    fun subcommand(name: String, about: String): Command {
        val child = Command(name, about)
        child.parentCmd = this
        kids.add(child)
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

    /// Adds an alternative name for this command.
    fun alias(name: String): Command {
        names.add(name)
        return this
    }

    /// Leaves this command out of help and completion.
    fun hidden(): Command {
        isHidden = true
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

    private fun matchesName(n: String): Boolean {
        if (name == n) return true
        for (i in 0..names.size() - 1) {
            if (names[i] == n) return true
        }
        return false
    }
}
