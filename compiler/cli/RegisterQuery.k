// Declares the `kit` code-intelligence subcommands (query, todos, refactor) on the root command.

import kit.collection.*
import kit.console.*
import kit.core.*

private fun targetAbout(): String =
    "FILE:LINE:COL (1-based) or a symbol: Name, pkg.Name, Type.member or pkg.Type.member"

fun registerQueryCommands(root: Command) {
    val path =
        option(
            "path",
            "Project, .k file or directory to load (default: the target's file, or the working directory)",
            stringValue
        )
            .short('p')
            .value("PATH")
            .hint(ValueHint.File)
    val json = flag("json", "Print JSON instead of text")
    registerQuery(root, path, json)
    registerTodos(root, path, json)
    registerRefactor(root, path, json)
}

private fun queryOptions(path: String?, json: Boolean): QryOptions = QryOptions(path, json)

// `kit query SUB TARGET [--path P] [--json]` for the subcommands that take just a target.
private fun addTargetQuery(
    group: Command, sub: String, about: String, path: Opt<String>, json: Flag
) {
    val target = positional("TARGET", targetAbout(), stringValue).required()
    group
        .subcommand(sub, about)
        .args(arrayOf(target, path, json))
        .example("kit query $sub src/Main.k:12:5")
        .example("kit query $sub Type.member --json")
        .action { m -> runQuery(sub, m.get(target), queryOptions(m.get(path), m.get(json))) }
}

private fun registerQuery(root: Command, path: Opt<String>, json: Flag) {
    val group = root.subcommand(
        "query", "Semantic search of a project: symbols, definitions, references, diagnostics"
    )
    val all = flag("all", "Include std declarations and locals")
    val filter = positional("FILTER", "Only symbols whose name contains FILTER", stringValue)
    group
        .subcommand(
            "symbols",
            "Symbols of the workspace whose name contains FILTER (outline of a .k file given as --path)"
        )
        .args(arrayOf(filter, all, path, json))
        .example("kit query symbols Parser")
        .example("kit query symbols --path src/Main.k")
        .action { m ->
            val o = queryOptions(m.get(path), m.get(json))
            o.showAll = m.get(all)
            val f = m.get(filter)
            runQuery("symbols", if (f == null) "" else f, o)
        }
    group
        .subcommand(
            "diagnostics",
            "Errors and warnings of the workspace's own sources (redundant '!!', casts, safe calls, unused imports and variables)"
        )
        .args(arrayOf(path, json))
        .example("kit query diagnostics")
        .example("kit query diagnostics --path src --json")
        .action { m -> runQuery("diagnostics", "", queryOptions(m.get(path), m.get(json))) }
    addTargetQuery(
        group, "def", "Where a symbol is declared, its signature and documentation", path, json
    )
    val includeDecl = flag("include-decl", "Also list the declaration itself")
    val refsTarget = positional("TARGET", targetAbout(), stringValue).required()
    group
        .subcommand("refs", "Every reference to a symbol")
        .args(arrayOf(refsTarget, includeDecl, path, json))
        .example("kit query refs src/Main.k:12:5")
        .example("kit query refs Type.member --include-decl --json")
        .action { m ->
            val o = queryOptions(m.get(path), m.get(json))
            o.includeDecl = m.get(includeDecl)
            runQuery("refs", m.get(refsTarget), o)
        }
    addTargetQuery(group, "callers", "The declarations that use a symbol", path, json)
    addTargetQuery(group, "impls", "The implementations of a trait or trait member", path, json)
    addTargetQuery(
        group, "type", "The type, error set and type declaration at a target", path, json
    )
}

private fun registerTodos(root: Command, path: Opt<String>, json: Flag) {
    root.subcommand(
        "todos", "List every TODO(...) call and `TODO: text` comment in a project's own sources"
    )
        .longAbout(
            "Lists every call of the std `TODO(...)` function and every `TODO: text` comment (the same as `TODO(\"text\")`) in the workspace's own sources, sorted by location. With --json it prints {\"ok\", \"count\", \"todos\": [{\"file\", \"line\", \"col\", \"kind\", \"message\", \"text\", \"function\"}]}; kind is \"call\" or \"comment\", message the reason (\"\" for `TODO()`)."
        )
        .args(arrayOf(path, json))
        .example("kit todos")
        .example("kit todos --path src --json")
        .action { m -> runTodos(queryOptions(m.get(path), m.get(json))) }
}

private fun registerRefactor(root: Command, path: Opt<String>, json: Flag) {
    val group =
        root.subcommand(
            "refactor", "Safe semantic edits: rename, organize imports, stub trait members"
        )
            .longAbout(
                "Every edit is checked with the parser and the type checker before anything is written. --check lists the files that would change (exit 1 if any); --diff prints unified diffs; neither writes. With --json it prints {\"ok\", \"changed\", \"applied\", \"files\": [{\"file\", \"diff\", \"editCount\"}]}."
            )
    val checkOnly =
        flag("check", "List the files that would change and exit 1 if any, without writing")
    val showDiff = flag("diff", "Print unified diffs without writing")
    val target = positional("TARGET", targetAbout(), stringValue).required()
    val newName = positional("NEW_NAME", "The new name of the symbol", stringValue).required()
    group
        .subcommand("rename", "Rename a symbol everywhere")
        .args(arrayOf(target, newName, path, checkOnly, showDiff, json))
        .example("kit refactor rename Type.member newName --diff")
        .example("kit refactor rename src/Main.k:12:5 newName --check")
        .action { m ->
            val o = queryOptions(m.get(path), m.get(json))
            o.check = m.get(checkOnly)
            o.diff = m.get(showDiff)
            runRefactorRename(m.get(target), m.get(newName), o)
        }
    val paths =
        positional(
            "PATH",
            "Files, directories or kit.toml to organize (default: every source of the workspace)",
            stringValue
        )
            .hint(ValueHint.File)
            .many()
    group
        .subcommand("organize-imports", "Sort and prune imports")
        .args(arrayOf(paths, path, checkOnly, showDiff, json))
        .example("kit refactor organize-imports --check")
        .example("kit refactor organize-imports src/Main.k --diff")
        .action { m ->
            val o = queryOptions(m.get(path), m.get(json))
            o.check = m.get(checkOnly)
            o.diff = m.get(showDiff)
            runRefactorOrganizeImports(m.get(paths), o)
        }
    val stubTarget =
        positional(
            "TARGET", "FILE:LINE:COL (1-based) of a class, or the class name", stringValue
        ).required()
    group
        .subcommand("stub-trait", "Stub the missing trait members of a class")
        .args(arrayOf(stubTarget, path, checkOnly, showDiff, json))
        .example("kit refactor stub-trait src/Main.k:12:7 --diff")
        .action { m ->
            val o = queryOptions(m.get(path), m.get(json))
            o.check = m.get(checkOnly)
            o.diff = m.get(showDiff)
            runRefactorStubTrait(m.get(stubTarget), o)
        }
}
